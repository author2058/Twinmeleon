# Third-party text keeps its encoding/BOM/newlines; our own INIs remain UTF-8.
function Get-TwmnPluginText([byte[]]$Bytes,[string]$Path) {
    $offset=0;$encoding=$null
    if($Bytes.Length -ge 3 -and $Bytes[0] -eq 239 -and $Bytes[1] -eq 187 -and $Bytes[2] -eq 191){$offset=3;$encoding=[Text.UTF8Encoding]::new($true,$true)}
    elseif($Bytes.Length -ge 2 -and $Bytes[0] -eq 255 -and $Bytes[1] -eq 254){$offset=2;$encoding=[Text.UnicodeEncoding]::new($false,$true,$true)}
    elseif($Bytes.Length -ge 2 -and $Bytes[0] -eq 254 -and $Bytes[1] -eq 255){$offset=2;$encoding=[Text.UnicodeEncoding]::new($true,$true,$true)}
    if(!$encoding){
        if($Bytes -contains 0){return $null}
        $encoding=[Text.UTF8Encoding]::new($false,$true)
        try{$text=$encoding.GetString($Bytes)}catch [Text.DecoderFallbackException]{
            $page=[Globalization.CultureInfo]::CurrentCulture.TextInfo.ANSICodePage
            $encoding=[Text.Encoding]::GetEncoding($page,[Text.EncoderFallback]::ExceptionFallback,[Text.DecoderFallback]::ExceptionFallback)
            try{$text=$encoding.GetString($Bytes)}catch [Text.DecoderFallbackException]{return $null}
        }
    }else{
        try{$text=$encoding.GetString($Bytes,$offset,$Bytes.Length-$offset)}catch [Text.DecoderFallbackException]{return $null}
    }
    # A valid encoding alone does not make a model/archive a text configuration.
    if($text -match '[\x00-\x08\x0B\x0C\x0E-\x1F]'){return $null}
    $body=$encoding.GetBytes($text)
    if($body.Length -ne $Bytes.Length-$offset){return $null}
    for($i=0;$i -lt $body.Length;$i++){if($body[$i] -ne $Bytes[$i+$offset]){return $null}}
    $preamble=[byte[]]@();if($offset){$preamble=[byte[]]$Bytes[0..($offset-1)]}
    [pscustomobject]@{text=$text;encoding=$encoding;preamble=$preamble}
}
function Convert-TwmnPluginPaths([string]$Text,[object[]]$Mappings) {
    $rules=[Collections.Generic.List[object]]::new()
    foreach($mapping in @($Mappings | Sort-Object {$_.source.Length} -Descending)){
        $from=[IO.Path]::GetFullPath($mapping.source).TrimEnd('\','/')
        $to=[IO.Path]::GetFullPath($mapping.target).TrimEnd('\','/')
        $rules.Add([pscustomobject]@{from=$from;to=$to})
        $rules.Add([pscustomobject]@{from=$from.Replace('\','/');to=$to.Replace('\','/')})
        $rules.Add([pscustomobject]@{from=$from.Replace('\','\\');to=$to.Replace('\','\\')})
        $rules.Add([pscustomobject]@{from=([uri]($from+'\')).AbsoluteUri.TrimEnd('/');to=([uri]($to+'\')).AbsoluteUri.TrimEnd('/')})
    }
    $replacements=@{};$patterns=[Collections.Generic.List[string]]::new()
    foreach($rule in $rules){if(!$replacements.ContainsKey($rule.from)){$replacements[$rule.from]=$rule.to;$patterns.Add([regex]::Escape($rule.from))}}
    if(!$patterns.Count){return [pscustomobject]@{text=$Text;count=0}}
    $pattern='(?<![\p{L}\p{N}_./\\%:-])(?:'+($patterns -join '|')+')(?=$|[\\/\s"'';,<>\]\)}])'
    $matchesFound=[regex]::Matches($Text,$pattern,[Text.RegularExpressions.RegexOptions]::IgnoreCase)
    $changed=[regex]::Replace($Text,$pattern,[Text.RegularExpressions.MatchEvaluator]{param($match) $replacements[$match.Value]},[Text.RegularExpressions.RegexOptions]::IgnoreCase)
    [pscustomobject]@{text=$changed;count=$matchesFound.Count}
}
function Get-TwmnRewrittenPluginFile([string]$Path,[object[]]$Mappings) {
    # Probe before reading the complete file, without imposing a config-size cap.
    $stream=[IO.File]::OpenRead($Path)
    try{$probe=[byte[]]::new(4096);$length=$stream.Read($probe,0,$probe.Length)}finally{$stream.Dispose()}
    $unicode=$length -ge 2 -and (($probe[0] -eq 255 -and $probe[1] -eq 254) -or ($probe[0] -eq 254 -and $probe[1] -eq 255))
    if(!$unicode){for($i=0;$i -lt $length;$i++){if($probe[$i] -lt 9 -or $probe[$i] -in @(11,12) -or ($probe[$i] -gt 13 -and $probe[$i] -lt 32)){return $null}}}
    $decoded=Get-TwmnPluginText ([IO.File]::ReadAllBytes($Path)) $Path
    if(!$decoded){return [pscustomobject]@{bytes=$null;count=0;warning=(Get-TwmnString 'plugin.unknownEncoding');encoding='unknown'}}
    $converted=Convert-TwmnPluginPaths $decoded.text $Mappings
    if(!$converted.count){return $null}
    try{$bytes=[byte[]]($decoded.preamble+$decoded.encoding.GetBytes($converted.text))}
    catch [Text.EncoderFallbackException]{return [pscustomobject]@{bytes=$null;count=0;warning=(Get-TwmnString 'plugin.pathEncoding');encoding=$decoded.encoding.WebName}}
    [pscustomobject]@{bytes=$bytes;count=$converted.count;warning='';encoding=$decoded.encoding.WebName}
}
