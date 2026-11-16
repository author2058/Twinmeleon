<#
Local discovery adapted from WindowsGameExport 6cc630c96125e7a4b6d9273c2e85d5765c93ea10
and PlayniteExtensions 886468f65724e6fd104f3a09847a17ba57cfb430.
MIT License
Copyright (c) 2024 John Ray
Copyright (c) 2020 Josef Nemec

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:
The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.
THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
#>
$script:TmlnGameLibraryCache=$null
$script:TmlnLibraryUtf8=[Text.UTF8Encoding]::new($false,$true)
function Get-TmlnLibraryValue($Object,[string]$Name) {
    if($null -eq $Object){return $null}
    if($Object -is [Collections.IDictionary]){return $Object[$Name]}
    $property=$Object.PSObject.Properties[$Name]
    if($property){$property.Value}
}
function Read-TmlnLibraryText([string]$Path) {
    $file=[IO.File]::Open($Path,[IO.FileMode]::Open,[IO.FileAccess]::Read,([IO.FileShare]::ReadWrite -bor [IO.FileShare]::Delete))
    try{
        $reader=[IO.StreamReader]::new($file,$script:TmlnLibraryUtf8,$false)
        try{$text=$reader.ReadToEnd()}finally{$reader.Dispose()}
    }finally{$file.Dispose()}
    # Launcher metadata accepts UTF-8 with or without its UTF-8 BOM.
    if($text.Length -and $text[0] -eq [char]0xFEFF){$text=$text.Substring(1)}
    $text
}
function Read-TmlnLibraryBytes([string]$Path) {
    $file=[IO.File]::Open($Path,[IO.FileMode]::Open,[IO.FileAccess]::Read,([IO.FileShare]::ReadWrite -bor [IO.FileShare]::Delete))
    $buffer=[IO.MemoryStream]::new()
    try{$file.CopyTo($buffer);return ,$buffer.ToArray()}finally{$buffer.Dispose();$file.Dispose()}
}
function Read-TmlnLibraryJson([string]$Path) {
    $text=Read-TmlnLibraryText $Path
    try{$text|ConvertFrom-Json -ErrorAction Stop}
    catch [ArgumentException]{throw [IO.InvalidDataException]::new("Invalid JSON: $Path",$_.Exception)}
}
function ConvertFrom-TmlnLibraryVdf([string]$Text) {
    $root=@{};$current=$root;$stack=[Collections.Stack]::new();$key=$null;$offset=0
    $tokens=[regex]::new('\G(?:\s+|//[^\r\n]*|"(?:\\.|[^"\\])*"|[{}]|[^\s{}"]+)')
    while($offset -lt $Text.Length){
        $token=$tokens.Match($Text,$offset)
        if(!$token.Success){throw [IO.InvalidDataException]::new('Invalid VDF token.')}
        $value=$token.Value;$offset+=$token.Length
        if([char]::IsWhiteSpace($value[0]) -or $value.StartsWith('//')){continue}
        if($value -eq '{'){
            if($null -eq $key){throw [IO.InvalidDataException]::new('VDF object has no key.')}
            $child=@{};$current[$key]=$child;$stack.Push($current);$current=$child;$key=$null;continue
        }
        if($value -eq '}'){
            if($null -ne $key -or !$stack.Count){throw [IO.InvalidDataException]::new('Unexpected VDF closing brace.')}
            $current=$stack.Pop();continue
        }
        if($value[0] -eq '"'){
            $value=$value.Substring(1,$value.Length-2)
            $value=[regex]::Replace($value,'\\(["\\nrt])',{param($m)
                switch($m.Groups[1].Value){'n'{"`n"};'r'{"`r"};'t'{"`t"};default{$m.Groups[1].Value}}
            })
        }
        if($null -eq $key){$key=$value}else{$current[$key]=$value;$key=$null}
    }
    if($stack.Count -or $null -ne $key){throw [IO.InvalidDataException]::new('Incomplete VDF object.')}
    $root
}
function Read-TmlnLibraryXml([string]$Path) {
    $settings=[Xml.XmlReaderSettings]::new();$settings.DtdProcessing=[Xml.DtdProcessing]::Prohibit;$settings.XmlResolver=$null
    $reader=[Xml.XmlReader]::Create($Path,$settings)
    try{$xml=[Xml.XmlDocument]::new();$xml.XmlResolver=$null;$xml.Load($reader);return ,$xml}
    finally{$reader.Dispose()}
}
function Invoke-TmlnLibraryRead([string]$Platform,[string]$Path,$Issues,[scriptblock]$Read) {
    try{& $Read}
    catch [IO.InvalidDataException],[Text.DecoderFallbackException],[Xml.XmlException],[UnauthorizedAccessException],[IO.FileNotFoundException],[IO.DirectoryNotFoundException]{
        $Issues.Add([pscustomobject]@{platform=$Platform;path=$Path;message=$_.Exception.Message})
    }
}
function Add-TmlnLibraryGame($Games,[string]$Platform,[string]$Id,[string]$Name,[string]$Directory) {
    # Client identifiers are stable across localized registry names and manifests.
    if($Platform -eq 'Battle.net' -and $Id -in @('agent','bna','battle.net')){return}
    if(!$Directory -or ![IO.Path]::IsPathRooted($Directory) -or ![IO.Directory]::Exists($Directory)){return}
    $full=[IO.Path]::GetFullPath($Directory).TrimEnd('\','/')
    if(!$Name -or $Name.StartsWith('ms-resource:',[StringComparison]::OrdinalIgnoreCase)){$Name=[IO.Path]::GetFileName($full)}
    $Name=[regex]::Replace($Name,'[\x00-\x1f\x7f]',' ').Trim()
    if(!$Id){$Id=$full}
    if(!$Games.ContainsKey($full)){$Games.Add($full,[pscustomobject]@{name=$Name;platform=$Platform;id=$Id;directory=$full})}
}
function Get-TmlnLibraryRegistry([Microsoft.Win32.RegistryHive]$Hive,[string]$Path,[string[]]$Names,[switch]$Children,[switch]$Recurse) {
    foreach($view in @([Microsoft.Win32.RegistryView]::Registry64,[Microsoft.Win32.RegistryView]::Registry32)){
        $base=[Microsoft.Win32.RegistryKey]::OpenBaseKey($Hive,$view)
        try{
            $pending=[Collections.Generic.Queue[string]]::new();$pending.Enqueue($Path)
            while($pending.Count){
                $next=$pending.Dequeue();$key=$base.OpenSubKey($next)
                if(!$key){continue}
                try{
                    if(($Children -and $next -eq $Path) -or $Recurse){foreach($child in $key.GetSubKeyNames()){$pending.Enqueue($next+'\'+$child)}}
                    if($Children -and $next -eq $Path){continue}
                    $values=@{};foreach($name in $Names){$values[$name]=$key.GetValue($name)}
                    [pscustomobject]@{id=($next -split '\\')[-1];values=$values}
                }finally{$key.Dispose()}
            }
        }finally{$base.Dispose()}
    }
}
function Get-TmlnGameLibrarySources($Issues) {
    $sources=[pscustomobject]@{steamRoots=[Collections.Generic.List[string]]::new();epicDirectories=@((Join-Path $env:ProgramData 'Epic/EpicGamesLauncher/Data/Manifests'));registrations=[Collections.Generic.List[object]]::new();eaRoots=@((Join-Path $env:ProgramFiles 'EA Games'),(Join-Path ${env:ProgramFiles(x86)} 'Origin Games'));battleDatabases=@((Join-Path $env:ProgramData 'Battle.net/Agent/product.db'));battleConfigs=@((Join-Path $env:APPDATA 'Battle.net/Battle.net.config'));xboxRoots=[Collections.Generic.List[string]]::new();xboxPackages=@()}
    foreach($hive in @('CurrentUser','LocalMachine')){
        Invoke-TmlnLibraryRead 'Steam' ($hive+'\SOFTWARE\Valve\Steam') $Issues {
            foreach($record in @(Get-TmlnLibraryRegistry $hive 'SOFTWARE\Valve\Steam' -Names @('SteamPath','InstallPath'))){
                foreach($field in @('SteamPath','InstallPath')){if($record.values[$field]){$sources.steamRoots.Add([string]$record.values[$field])}}
            }
        }
    }
    $specs=@(
        @{platform='GOG';key='SOFTWARE\GOG.com\Games';paths=@('PATH');names=@('GAMENAME');recurse=$false},
        @{platform='EA App / Origin';key='SOFTWARE\Origin Games';paths=@('Install Dir','InstallDir');names=@('DisplayName');recurse=$false},
        @{platform='EA App / Origin';key='SOFTWARE\Electronic Arts';paths=@('Install Dir','InstallDir');names=@('DisplayName');recurse=$true},
        @{platform='Ubisoft Connect';key='SOFTWARE\Ubisoft\Launcher\Installs';paths=@('InstallDir');names=@('DisplayName');recurse=$false},
        @{platform='Battle.net';key='SOFTWARE\Blizzard Entertainment';paths=@('InstallPath','Install Path');names=@('DisplayName');recurse=$false}
    )
    foreach($spec in $specs){
        Invoke-TmlnLibraryRead $spec.platform $spec.key $Issues {
            foreach($record in @(Get-TmlnLibraryRegistry 'LocalMachine' $spec.key -Names ($spec.paths+$spec.names) -Children -Recurse:$spec.recurse)){
                $path=@($spec.paths|ForEach-Object {$record.values[$_]}|Where-Object {$_})|Select-Object -First 1
                if(!$path){continue}
                $name=@($spec.names|ForEach-Object {$record.values[$_]}|Where-Object {$_})|Select-Object -First 1
                if(!$name -and $spec.platform -in @('GOG','Battle.net')){$name=$record.id}
                $sources.registrations.Add([pscustomobject]@{platform=$spec.platform;id=$record.id;name=$name;directory=[string]$path})
            }
        }
    }
    # Uninstall records also cover recent Battle.net titles absent from Blizzard's keys.
    Invoke-TmlnLibraryRead 'Battle.net / EA App' 'SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall' $Issues {
        foreach($entry in @(Get-TmlnLibraryRegistry 'LocalMachine' 'SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall' -Names @('UninstallString','DisplayName','Publisher','InstallLocation') -Children)){
            $v=$entry.values;$command=[string]$v['UninstallString'];$platform=''
            if($command -match 'Battle\.net.*--?uid=' -and [string]$v['DisplayName'] -notmatch '^Battle\.net'){$platform='Battle.net'}
            elseif([string]$v['Publisher'] -match '^Electronic Arts' -and [string]$v['DisplayName'] -notmatch '^(EA app|Origin)$'){$platform='EA App / Origin'}
            if($platform -and $v['InstallLocation']){$sources.registrations.Add([pscustomobject]@{platform=$platform;id=$entry.id;name=$v['DisplayName'];directory=$v['InstallLocation']})}
        }
    }
    foreach($drive in @([IO.DriveInfo]::GetDrives()|Where-Object {$_.DriveType -eq [IO.DriveType]::Fixed -and $_.IsReady})){
        $path=Join-Path $drive.RootDirectory.FullName '.GamingRoot'
        if(![IO.File]::Exists($path)){continue}
        Invoke-TmlnLibraryRead 'Xbox / Microsoft Store' $path $Issues {
            $bytes=Read-TmlnLibraryBytes $path
            if($bytes.Length -lt 10 -or ($bytes.Length % 2) -or [Text.Encoding]::ASCII.GetString($bytes,0,4) -cne 'RGBX' -or [BitConverter]::ToUInt32($bytes,4) -ne 1){throw [IO.InvalidDataException]::new("Invalid Xbox library record: $path")}
            $relative=[Text.UnicodeEncoding]::new($false,$false,$true).GetString($bytes,8,$bytes.Length-8).TrimEnd([char]0)
            $sources.xboxRoots.Add((Join-Path $drive.RootDirectory.FullName $relative))
        }
    }
    if(Get-Command Get-AppxPackage -ErrorAction SilentlyContinue){
        $sources.xboxPackages=@(Get-AppxPackage -ErrorAction Stop | Where-Object {$_.InstallLocation} | Select-Object -ExpandProperty InstallLocation)
    }
    $sources
}
function Read-TmlnSteamLibrary($Sources,$Games,$Issues) {
    $roots=[Collections.Generic.HashSet[string]]::new([StringComparer]::OrdinalIgnoreCase)
    foreach($root in $Sources.steamRoots){
        if(![IO.Directory]::Exists($root)){continue}
        [void]$roots.Add($root)
        foreach($relative in @('steamapps/libraryfolders.vdf','config/libraryfolders.vdf')){
            $path=Join-Path $root $relative;if(![IO.File]::Exists($path)){continue}
            Invoke-TmlnLibraryRead 'Steam' $path $Issues {
                $vdf=ConvertFrom-TmlnLibraryVdf (Read-TmlnLibraryText $path);$folders=Get-TmlnLibraryValue $vdf 'libraryfolders'
                if(!$folders){throw [IO.InvalidDataException]::new("Missing libraryfolders: $path")}
                foreach($id in $folders.Keys){
                    if($id -notmatch '^\d+$'){continue}
                    $folder=$folders[$id];if($folder -is [Collections.IDictionary]){$folder=Get-TmlnLibraryValue $folder 'path'}
                    if($folder -and [IO.Directory]::Exists($folder)){[void]$roots.Add([string]$folder)}
                }
            }
        }
    }
    foreach($root in $roots){
        $apps=Join-Path $root 'steamapps';if(![IO.Directory]::Exists($apps)){continue}
        foreach($file in @(Get-ChildItem -LiteralPath $apps -Filter 'appmanifest_*.acf' -File)){
            Invoke-TmlnLibraryRead 'Steam' $file.FullName $Issues {
                $kv=Get-TmlnLibraryValue (ConvertFrom-TmlnLibraryVdf (Read-TmlnLibraryText $file.FullName)) 'AppState'
                $id=[string](Get-TmlnLibraryValue $kv 'appid');$folder=[string](Get-TmlnLibraryValue $kv 'installdir');$flags=Get-TmlnLibraryValue $kv 'StateFlags'
                if(!$id -or !$folder){throw [IO.InvalidDataException]::new("Missing Steam game fields: $($file.FullName)")}
                [uint64]$state=0
                if($null -ne $flags -and ![uint64]::TryParse([string]$flags,[ref]$state)){throw [IO.InvalidDataException]::new("Invalid Steam install state: $($file.FullName)")}
                if($id -eq '228980' -or ($null -ne $flags -and (($state -band 4) -eq 0))){return}
                Add-TmlnLibraryGame $Games 'Steam' $id (Get-TmlnLibraryValue $kv 'name') (Join-Path (Join-Path $apps 'common') $folder)
            }
        }
    }
}
function Read-TmlnEpicLibrary($Sources,$Games,$Issues) {
    foreach($root in $Sources.epicDirectories){
        if(![IO.Directory]::Exists($root)){continue}
        foreach($file in @(Get-ChildItem -LiteralPath $root -Filter '*.item' -File)){
            Invoke-TmlnLibraryRead 'Epic Games Store' $file.FullName $Issues {
                $v=Read-TmlnLibraryJson $file.FullName
                $incomplete=Get-TmlnLibraryValue $v 'bIsIncompleteInstall';$category=[string](Get-TmlnLibraryValue $v 'MainGameAppName');$id=[string](Get-TmlnLibraryValue $v 'AppName')
                if($incomplete -eq $true -or ($category -and $category -ne $id)){return}
                Add-TmlnLibraryGame $Games 'Epic Games Store' $id (Get-TmlnLibraryValue $v 'DisplayName') (Get-TmlnLibraryValue $v 'InstallLocation')
            }
        }
    }
}
function Read-TmlnEaManifest([string]$Directory,$Games) {
    $path=Join-Path $Directory '__Installer/installerdata.xml';if(![IO.File]::Exists($path)){return}
    $xml=Read-TmlnLibraryXml $path;$title=$xml.SelectSingleNode('//*[local-name()="gameTitle" and @locale="en_US"]')
    if(!$title){$title=$xml.SelectSingleNode('//*[local-name()="gameTitle"]')}
    $id=$xml.SelectSingleNode('//*[local-name()="contentID"]')
    Add-TmlnLibraryGame $Games 'EA App / Origin' $(if($id){$id.InnerText}else{''}) $(if($title){$title.InnerText}else{''}) $Directory
}
function Read-TmlnProtoFields([byte[]]$Data) {
    $offset=0
    while($offset -lt $Data.Length){
        $tag=Read-TmlnProtoVarint $Data ([ref]$offset);$field=[uint64]($tag -shr 3);$wire=$tag -band 7
        if(!$field){throw [IO.InvalidDataException]::new('Invalid protobuf field.')}
        switch($wire){
            0 {[void](Read-TmlnProtoVarint $Data ([ref]$offset))}
            1 {$offset+=8}
            2 {
                $size=Read-TmlnProtoVarint $Data ([ref]$offset)
                if($size -gt $Data.Length-$offset){throw [IO.InvalidDataException]::new('Truncated protobuf record.')}
                $value=[byte[]]::new([int]$size);[Array]::Copy($Data,$offset,$value,0,[int]$size);$offset+=[int]$size
                [pscustomobject]@{field=$field;data=$value}
            }
            5 {$offset+=4}
            default {throw [IO.InvalidDataException]::new('Unsupported protobuf wire type.')}
        }
        if($offset -gt $Data.Length){throw [IO.InvalidDataException]::new('Truncated protobuf value.')}
    }
}
function Read-TmlnProtoVarint([byte[]]$Data,[ref]$Offset) {
    [uint64]$value=0
    for($shift=0;$shift -le 63;$shift+=7){
        if($Offset.Value -ge $Data.Length){throw [IO.InvalidDataException]::new('Truncated protobuf integer.')}
        $part=$Data[$Offset.Value];$Offset.Value++
        if($shift -eq 63 -and ($part -band 254)){throw [IO.InvalidDataException]::new('Protobuf integer overflow.')}
        $value=$value -bor ([uint64]($part -band 127) -shl $shift)
        if(($part -band 128) -eq 0){return $value}
    }
    throw [IO.InvalidDataException]::new('Invalid protobuf integer.')
}
function Read-TmlnBattleNetLibrary($Sources,$Games,$Issues) {
    foreach($path in $Sources.battleDatabases){
        if(![IO.File]::Exists($path)){continue}
        Invoke-TmlnLibraryRead 'Battle.net' $path $Issues {
            foreach($entry in @(Read-TmlnProtoFields (Read-TmlnLibraryBytes $path)|Where-Object {$_.field -eq 1})){
                $fields=@(Read-TmlnProtoFields $entry.data);$idField=@($fields|Where-Object {$_.field -eq 2})|Select-Object -First 1
                if(!$idField){continue};$id=$script:TmlnLibraryUtf8.GetString($idField.data)
                foreach($settings in @($fields|Where-Object {$_.field -eq 3})){
                    $dir=@(Read-TmlnProtoFields $settings.data|Where-Object {$_.field -eq 1})|Select-Object -First 1
                    if($dir){Add-TmlnLibraryGame $Games 'Battle.net' $id '' ($script:TmlnLibraryUtf8.GetString($dir.data))}
                }
            }
        }
    }
    foreach($path in $Sources.battleConfigs){
        if(![IO.File]::Exists($path)){continue}
        Invoke-TmlnLibraryRead 'Battle.net' $path $Issues {
            $v=Get-TmlnLibraryValue (Read-TmlnLibraryJson $path) 'Games'
            if($v){foreach($p in $v.PSObject.Properties){Add-TmlnLibraryGame $Games 'Battle.net' $p.Name '' (Get-TmlnLibraryValue $p.Value 'InstallPath')}}
        }
    }
}
function Read-TmlnXboxGame([string]$Directory,$Games,$KnownPackages) {
    $paths=@((Join-Path $Directory 'MicrosoftGame.config'),(Join-Path $Directory 'Content/MicrosoftGame.config'))
    foreach($path in $paths){
        if(![IO.File]::Exists($path)){continue}
        $xml=Read-TmlnLibraryXml $path;$identity=$xml.SelectSingleNode('//*[local-name()="Identity"]');$visuals=$xml.SelectSingleNode('//*[local-name()="ShellVisuals"]')
        $name=if($visuals){$visuals.GetAttribute('DefaultDisplayName')}else{''}
        $id=if($identity){$identity.GetAttribute('Name')}else{''}
        $packageKey=if($identity){$id+'|'+$identity.GetAttribute('Publisher')+'|'+$identity.GetAttribute('Version')}else{''}
        # XboxGames and WindowsApps expose the same registered package twice.
        if($id -and !$KnownPackages.Add($packageKey)){return}
        if(!$name -or $name.StartsWith('ms-resource:',[StringComparison]::OrdinalIgnoreCase)){
            $fallback=$Directory.TrimEnd('\','/');if([IO.Path]::GetFileName($fallback) -ieq 'Content'){$fallback=[IO.Path]::GetDirectoryName($fallback)}
            $name=[IO.Path]::GetFileName($fallback)
        }
        Add-TmlnLibraryGame $Games 'Xbox / Microsoft Store' $id $name ([IO.Path]::GetDirectoryName($path))
        return
    }
}
function Get-TmlnInstalledGameCatalog($Sources=$null) {
    $games=[Collections.Generic.Dictionary[string,object]]::new([StringComparer]::OrdinalIgnoreCase);$issues=[Collections.Generic.List[object]]::new()
    if($null -eq $Sources){$Sources=Get-TmlnGameLibrarySources $issues}
    Read-TmlnSteamLibrary $Sources $games $issues
    Read-TmlnEpicLibrary $Sources $games $issues
    foreach($record in $Sources.registrations){
        if($record.platform -eq 'EA App / Origin'){Invoke-TmlnLibraryRead $record.platform $record.directory $issues {Read-TmlnEaManifest $record.directory $games}}
        Add-TmlnLibraryGame $games $record.platform $record.id $record.name $record.directory
    }
    foreach($root in $Sources.eaRoots){
        if(![IO.Directory]::Exists($root)){continue}
        foreach($dir in @(Get-ChildItem -LiteralPath $root -Directory)){
            if($games.ContainsKey($dir.FullName)){continue}
            Invoke-TmlnLibraryRead 'EA App / Origin' $dir.FullName $issues {Read-TmlnEaManifest $dir.FullName $games}
        }
    }
    Read-TmlnBattleNetLibrary $Sources $games $issues
    $knownXboxPackages=[Collections.Generic.HashSet[string]]::new([StringComparer]::OrdinalIgnoreCase)
    foreach($root in $Sources.xboxRoots){
        if(![IO.Directory]::Exists($root)){continue}
        foreach($dir in @(Get-ChildItem -LiteralPath $root -Directory)){Invoke-TmlnLibraryRead 'Xbox / Microsoft Store' $dir.FullName $issues {Read-TmlnXboxGame $dir.FullName $games $knownXboxPackages}}
    }
    foreach($dir in $Sources.xboxPackages){Invoke-TmlnLibraryRead 'Xbox / Microsoft Store' $dir $issues {Read-TmlnXboxGame $dir $games $knownXboxPackages}}
    [pscustomobject]@{games=@($games.Values|Sort-Object name,platform,directory);issues=$issues.ToArray()}
}
function Get-TmlnGameLibrary([switch]$Refresh) {
    if($Refresh -or $null -eq $script:TmlnGameLibraryCache){$script:TmlnGameLibraryCache=Get-TmlnInstalledGameCatalog}
    $script:TmlnGameLibraryCache
}
