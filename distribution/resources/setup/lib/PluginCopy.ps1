function Get-TwmnPluginCatalog([string]$Directory,[string]$Root) {
    $session=Get-TwmnTextOrEmpty (Join-Path $Directory 'Twinmeleon.ini')
    $workspace=Get-TwmnWorkspace $Root
    $runtime=Get-TwmnEffectiveRuntime $Directory $Root
    $helper=Join-Path $runtime 'ngx-probe\Twinmeleon.NgxHost.exe'
    if(![IO.File]::Exists($helper)){throw (Get-TwmnString 'plugin.noHelper' @($helper))}
    $process=[Diagnostics.Process]::new()
    try{
        $process.StartInfo.FileName=$helper
        $quoted=$workspace;if($quoted.EndsWith('\')){$quoted+='\'}
        $process.StartInfo.Arguments='--list-environments "'+$quoted+'"'
        $process.StartInfo.UseShellExecute=$false;$process.StartInfo.CreateNoWindow=$true
        $process.StartInfo.RedirectStandardOutput=$true;$process.StartInfo.RedirectStandardError=$true
        $process.StartInfo.StandardOutputEncoding=$script:TwmnUtf8;$process.StartInfo.StandardErrorEncoding=$script:TwmnUtf8
        Start-Sleep -Milliseconds 500;[void]$process.Start()
        $output=$process.StandardOutput.ReadToEndAsync();$errors=$process.StandardError.ReadToEndAsync()
        $process.WaitForExit();Start-Sleep -Milliseconds 500
        if($process.ExitCode){throw (Get-TwmnString 'plugin.inspect' @($process.ExitCode,$errors.Result))}
        $decoded=$output.Result | ConvertFrom-Json
        $entries=@($decoded | ForEach-Object {$_})
    }finally{$process.Dispose()}
    [pscustomobject]@{workspace=$workspace;runtime=$runtime;entries=$entries;laneA=(Get-TwmnIniValue $session 'Session' 'laneA');laneB=(Get-TwmnIniValue $session 'Session' 'laneB')}
}
function Test-TwmnPluginCopyFile([IO.FileInfo]$File,[string]$Relative) {
    if($Relative -in @('environment.ini','driver-info.bin') -or $File.Name -like 'Twinmeleon.*' -or $File.Name -like 'TwinmeleonResources.*'){return $false}
    if($File.Name -like '*.twinmeleon-entry' -or $File.Extension.ToLowerInvariant() -in @('.log','.jsonl','.dmp','.pdb','.obj','.iobj','.ipdb','.lib','.exp','.tmp','.bak','.zip','.7z')){return $false}
    if(!(Test-TwmnPluginRuntimePath $Relative)){return $false}
    if($File.Name -ieq 'nvngx_dlss.dll' -and $File.Length -eq 1024){
        $text=[Text.Encoding]::ASCII.GetString([IO.File]::ReadAllBytes($File.FullName))
        if($text.StartsWith("Twinmeleon installer compatibility placeholder`n")){return $false}
    }
    $true
}
function Test-TwmnPluginRuntimePath([string]$Relative) {
    $Relative -notmatch '(^|[\\/])(logs|ReShadeCache|_DLSS5_Backup)([\\/]|$)'
}
function ConvertTo-TmlnStandaloneReShade([string]$Text,[bool]$Required,[switch]$Preset) {
    if($Required -and $Text -notmatch '(?im)^\s*\[Twinmeleon(?:\.|\])'){return $Text}
    # ReShade's own namespaces/keys come from runtime::save_config(_gui).
    # Unknown plugin fields, including those in GENERAL, remain plugin data.
    $owned=@{
        ADDON=@('AddonPath','DisabledAddons','OverlayCollapsed')
        GENERAL=@('EffectSearchPaths','IntermediateCachePath','NoDebugInfo','NoEffectCache','NoReloadOnInit','PerformanceMode','PreprocessorDefinitions','PresetPath','PresetShortcutKeys','PresetShortcutPaths','PresetTransitionDuration','SkipLoadingDisabledEffects','StartupPresetPath','TextureSearchPaths')
        INPUT=@('ForceShortcutModifiers','InputProcessing','KeyEffects','KeyFPS','KeyFrametime','KeyNextPreset','KeyOverlay','KeyPreviousPreset','KeyReload','KeyScreenshot')
    }
    $uiSections=@('OVERLAY','STYLE','SCREENSHOT')
    if($Preset){$keys=@('Techniques','TechniqueSorting','PreprocessorDefinitions');$owned=@{''=$keys;GLOBAL=$keys};$uiSections=@()}
    $newline=if($Text.Contains("`r`n")){"`r`n"}else{"`n"}
    $blocks=[Collections.Generic.List[object]]::new()
    $block=[pscustomobject]@{name='';header='';lines=[Collections.Generic.List[string]]::new()}
    foreach($line in ($Text -split '\r?\n')){
        if($line -match '^\s*\[([^\]]+)\]\s*$'){
            $blocks.Add($block)
            $block=[pscustomobject]@{name=$Matches[1];header=$line;lines=[Collections.Generic.List[string]]::new()}
        }else{$block.lines.Add($line)}
    }
    $blocks.Add($block);$output=[Collections.Generic.List[string]]::new();$anyContent=$false
    foreach($block in $blocks){
        if($block.name -match '^Twinmeleon(?:\.|$)' -or (!$Required -and $block.name -in $uiSections)){continue}
        $kept=[Collections.Generic.List[string]]::new();$content=$false
        foreach($line in $block.lines){
            if(!$Required -and $owned.ContainsKey($block.name) -and $line -match '^\s*([^;#=]+?)\s*='){
                if($Matches[1].Trim() -in $owned[$block.name]){continue}
            }
            $kept.Add($line)
            if($line -match '^\s*[^;#\s]'){$content=$true}
        }
        if(!$content -and $block.header){continue}
        $anyContent=$anyContent -or $content
        if($block.header){$output.Add($block.header)}
        foreach($line in $kept){$output.Add($line)}
    }
    if($anyContent){($output -join $newline).TrimEnd("`r","`n")+$newline}else{''}
}
function New-TwmnPluginCopyPlan([string]$Directory,[string]$Root,$Environment) {
    $Directory=Get-TwmnDirectory $Directory
    if($Environment.uninitialized -or !$Environment.available){throw (Get-TwmnString 'plugin.unavailable' @($Environment.displayLabel,$Environment.reason))}
    $package=[IO.Path]::GetFullPath($Environment.packageDirectory)
    $state=[IO.Path]::GetFullPath($Environment.workingDirectory)
    $roots=@(@($package,$state) | Select-Object -Unique)
    foreach($source in $roots){
        Assert-TwmnPlainPath $source
        if((Test-TwmnWithin $source $Directory) -or (Test-TwmnWithin $Directory $source)){throw (Get-TwmnString 'plugin.overlap')}
    }
    $mappings=@($roots | ForEach-Object {[pscustomobject]@{source=$_;target=$Directory}})
    $files=[ordered]@{}
    $directories=[Collections.Generic.HashSet[string]]::new([StringComparer]::OrdinalIgnoreCase)
    foreach($source in $roots){
        foreach($item in @(Get-ChildItem -LiteralPath $source -Recurse -Force)){
            Assert-TwmnPlainPath $item.FullName
            $relative=$item.FullName.Substring($source.TrimEnd('\').Length+1)
            if($item.PSIsContainer){if(Test-TwmnPluginRuntimePath $relative){[void]$directories.Add((Join-Path $Directory $relative))};continue}
            if(!(Test-TwmnPluginCopyFile $item $relative)){continue}
            $target=[IO.Path]::GetFullPath((Join-Path $Directory $relative));Assert-TwmnPlainPath $target
            if(!(Test-TwmnWithin $Directory $target)){throw (Get-TwmnString 'plugin.path' @($relative))}
            $files[$relative]=[pscustomobject]@{relative=$relative;source=$item.FullName;target=$target;bytes=$null;replacements=0;warning='';encoding='';existed=[IO.File]::Exists($target);backup=''}
        }
    }
    # A virtual Windows entry is materialized as an ordinary independent copy.
    $entry=$Environment.bootstrapEntry
    # ReShade-effects environments intentionally have no native bootstrap entry;
    # their discovered device provider is the public game loader when exported.
    if(!$entry -and $Environment.apiInterface -ceq 'reshade-effects'){$entry=$Environment.deviceProxy}
    $entrySource=$entry
    if($entry -and (Test-TwmnWithin $package $entry)){
        $relative=$entry.Substring($package.TrimEnd('\').Length+1)
        if(!$files.Contains($relative)){
            $alias=$Environment.entryAliasSource
            if(!$alias -or ![IO.File]::Exists($alias)){throw (Get-TwmnString 'plugin.loader' @($entry))}
            $files[$relative]=[pscustomobject]@{relative=$relative;source=$alias;target=(Join-Path $Directory $relative);bytes=$null;replacements=0;warning='';encoding='';existed=[IO.File]::Exists((Join-Path $Directory $relative));backup=''}
        }
        $entrySource=$files[$relative].source
    }elseif($entry){
        # Add-on-only environments use the shipped ReShade through its public entry.
        $pe=Get-TwmnPe $entry
        if(!$pe.ReShade){throw (Get-TwmnString 'plugin.entry' @($entry))}
        if(!$files.Contains('dxgi.dll')){$files['dxgi.dll']=[pscustomobject]@{relative='dxgi.dll';source=$entry;target=(Join-Path $Directory 'dxgi.dll');bytes=$null;replacements=0;warning='';encoding='';existed=[IO.File]::Exists((Join-Path $Directory 'dxgi.dll'));backup=''}}
    }else{throw (Get-TwmnString 'plugin.noEntry')}
    # Export follows native dependencies plus the cleaned config, not host UI policy.
    $requiresReShade=(Get-TwmnPe $entrySource).ReShade -or @($files.Values | Where-Object {[IO.Path]::GetExtension($_.relative) -in @('.addon','.addon64')}).Count -gt 0
    $device=if($Environment.PSObject.Properties['deviceProxy']){$Environment.deviceProxy}else{''}
    if($device -and @($roots | Where-Object {Test-TwmnWithin $_ $device}).Count){$requiresReShade=$true}
    $sharedReShade=if($device -and !@($roots | Where-Object {Test-TwmnWithin $_ $device}).Count){$device}elseif(!(Test-TwmnWithin $package $entry)){$entry}else{''}
    # A DLL borrowed unchanged from this game is already installed in the game.
    $description=Get-TwmnTextOrEmpty (Join-Path $state 'environment.ini')
    $borrowed=Get-TwmnIniValue $description 'Environment' 'dlssSource'
    if($borrowed -and (Test-TwmnWithin $Directory $borrowed) -and [IO.File]::Exists($borrowed) -and $files.Contains('nvngx_dlss.dll')){
        if((Get-FileHash -LiteralPath $borrowed -Algorithm SHA256).Hash -eq (Get-FileHash -LiteralPath $files['nvngx_dlss.dll'].source -Algorithm SHA256).Hash){$files.Remove('nvngx_dlss.dll')}
    }
    foreach($file in $files.Values){
        $rewrite=Get-TwmnRewrittenPluginFile $file.source $mappings
        if($rewrite){$file.bytes=$rewrite.bytes;$file.replacements=$rewrite.count;$file.warning=$rewrite.warning;$file.encoding=$rewrite.encoding}
        if([IO.Path]::GetFileName($file.relative) -ieq 'ReShade.ini'){
            $raw=if($null -ne $file.bytes){$file.bytes}else{[IO.File]::ReadAllBytes($file.source)}
            $decoded=Get-TwmnPluginText $raw $file.source
            if($decoded){
                $text=$decoded.text
                $addon=Get-TwmnIniValue $text 'ADDON' 'AddonPath'
                if($addon -and (Test-TwmnWithin (Join-Path $Root 'Runtime') (Resolve-TwmnPath $Directory $addon.Replace(',,',',')))){$text=Set-TwmnIniValue $text 'ADDON' 'AddonPath' '.'}
                $effects=Get-TwmnIniValue $text 'GENERAL' 'EffectSearchPaths'
                if($effects){
                    $paths=@(Get-TwmnSearchPaths $effects)
                    $kept=@($paths | Where-Object {!(Test-TwmnWithin (Join-Path $Root 'Runtime') (Resolve-TmlnReShadeSearchPath $Directory $_))})
                    if($kept.Count -ne $paths.Count){$text=Set-TwmnIniValue $text 'GENERAL' 'EffectSearchPaths' (Join-TwmnSearchPaths $kept)}
                }
                $textures=Get-TwmnIniValue $text 'GENERAL' 'TextureSearchPaths'
                if($textures){
                    $paths=@(Get-TwmnSearchPaths $textures)
                    $kept=@($paths | Where-Object {!(Test-TwmnWithin (Join-Path $Root 'Runtime') (Resolve-TmlnReShadeSearchPath $Directory $_))})
                    if($kept.Count -ne $paths.Count){$text=Set-TwmnIniValue $text 'GENERAL' 'TextureSearchPaths' (Join-TwmnSearchPaths $kept)}
                }
                if($file.relative -ieq 'ReShade.ini' -and ![string]::IsNullOrWhiteSpace((Get-TwmnIniValue $text 'GENERAL' 'EffectSearchPaths'))){$requiresReShade=$true}
                if($text -cne $decoded.text){$file.bytes=[byte[]]($decoded.preamble+$decoded.encoding.GetBytes($text));$file.replacements++}
            }
        }
    }
    foreach($name in @('ReShade.ini','ReShadePreset.ini')){
        if(!$files.Contains($name)){continue}
        $file=$files[$name];$raw=if($null -ne $file.bytes){$file.bytes}else{[IO.File]::ReadAllBytes($file.source)}
        $decoded=Get-TwmnPluginText $raw $file.source
        if(!$decoded){continue}
        $text=ConvertTo-TmlnStandaloneReShade $decoded.text $requiresReShade -Preset:($name -eq 'ReShadePreset.ini')
        if(!$text){$files.Remove($name);continue}
        if($text -cne $decoded.text){$file.bytes=[byte[]]($decoded.preamble+$decoded.encoding.GetBytes($text));$file.replacements++;$file.encoding=$decoded.encoding.WebName}
    }
    if($requiresReShade -and $sharedReShade -and !$files.Contains('dxgi.dll')){
        if(!(Get-TwmnPe $sharedReShade).ReShade){throw (Get-TwmnString 'plugin.entry' @($sharedReShade))}
        $files['dxgi.dll']=[pscustomobject]@{relative='dxgi.dll';source=$sharedReShade;target=(Join-Path $Directory 'dxgi.dll');bytes=$null;replacements=0;warning='';encoding='';existed=[IO.File]::Exists((Join-Path $Directory 'dxgi.dll'));backup=''}
    }
    if($requiresReShade -and $sharedReShade -and !$files.Contains('ReShade.ini')){
        $config="[ADDON]`nAddonPath=.`n"
        $files['ReShade.ini']=[pscustomobject]@{relative='ReShade.ini';source='';target=(Join-Path $Directory 'ReShade.ini');bytes=$script:TwmnUtf8.GetBytes($config);replacements=0;warning='';encoding='utf-8';existed=[IO.File]::Exists((Join-Path $Directory 'ReShade.ini'));backup=''}
    }
    [pscustomobject]@{directory=$Directory;label=$Environment.displayLabel;environment=$Environment.id;sources=$roots;files=@($files.Values);directories=@($directories);mappings=$mappings}
}
function Get-TmlnPluginChanges($Plan,$RestorationRecord=$null) {
    $root=if($RestorationRecord){[IO.Path]::GetDirectoryName([IO.Path]::GetDirectoryName([IO.Path]::GetDirectoryName($RestorationRecord.record_path)))}else{''}
    $removal=if($RestorationRecord){Get-TmlnRemovalPlan $RestorationRecord $root}else{$null}
    foreach($file in $Plan.files){
        $expected=[IO.Path]::GetFullPath((Join-Path $Plan.directory $file.relative))
        if($expected -ine $file.target -or !(Test-TwmnWithin $Plan.directory $expected) -or $expected -ieq $Plan.directory){throw (Get-TwmnString 'plugin.path' @($file.relative))}
        Assert-TwmnPlainPath $file.target
        $hash=if($null -ne $file.bytes){
            $algorithm=[Security.Cryptography.SHA256]::Create()
            try{[BitConverter]::ToString($algorithm.ComputeHash($file.bytes)).Replace('-','')}finally{$algorithm.Dispose()}
        }else{(Get-FileHash -LiteralPath $file.source -Algorithm SHA256 -ErrorAction Stop).Hash}
        $target=$file.target
        $text=$null
        if($removal){
            $change=@($removal.changes | Where-Object {$_.path -ieq $file.target})
            if($change.Count){switch($change[0].operation){restore {$target=$change[0].source};delete {$target=''};write {$text=$change[0].text}}}
        }
        $file.existed=$target -and [IO.File]::Exists($target)
        if($null -ne $text){
            $algorithm=[Security.Cryptography.SHA256]::Create()
            try{$targetHash=[BitConverter]::ToString($algorithm.ComputeHash($script:TwmnUtf8.GetBytes($text))).Replace('-','')}finally{$algorithm.Dispose()}
        }elseif($file.existed){$targetHash=(Get-FileHash -LiteralPath $target -Algorithm SHA256 -ErrorAction Stop).Hash}else{$targetHash=''}
        if(!$file.existed -or $targetHash -ine $hash){$file}
    }
}
function Get-TmlnPluginCopyContext($Plan,[string]$Root) {
    $path=Get-TwmnRecordPath $Root $Plan.directory
    $active=$false;$dependencies=@();$record=$null
    if([IO.File]::Exists($path)){
        $record=New-TwmnRecord $Root $Plan.directory
        $active=$record.state -notin @('removed','removed-reshade-kept') -and (Test-TmlnGameConnection $record $Root)
        if($active){
            $dependencies=@($record.files | Where-Object {$_.kind -eq 'twmn' -or $_.installed_hash -or [IO.Path]::GetExtension($_.path) -ieq '.dll'} | ForEach-Object {Get-TwmnOwnedPath $record $_})+@(Join-Path $Plan.directory 'ReShade.ini')
            if($record.reshade_entry){$dependencies+=Join-Path $Plan.directory $record.reshade_entry}
            $config=Get-TwmnTextOrEmpty (Join-Path $Plan.directory 'ReShade.ini')
            $preset=Get-TwmnIniValue $config 'GENERAL' 'PresetPath'
            $dependencies+=if($preset){Resolve-TwmnPath $Plan.directory $preset.Replace(',,',',')}else{Join-Path $Plan.directory 'ReShadePreset.ini'}
            $addon=Get-TwmnIniValue $config 'ADDON' 'AddonPath'
            $addonDirectory=if($addon){Resolve-TwmnPath $Plan.directory $addon.Replace(',,',',')}else{$Plan.directory}
            $dependencies+=Join-Path $addonDirectory 'Twinmeleon.addon64'
        }
    }elseif([IO.File]::Exists((Join-Path $Plan.directory 'Twinmeleon.ini'))){
        throw (Get-TwmnString 'clean.noRecord' @($Plan.directory))
    }
    $changes=@(Get-TmlnPluginChanges $Plan)
    [pscustomobject]@{active=$active;record=$record;changes=$changes;conflicts=@($changes | Where-Object {$_.target -in $dependencies})}
}
function Copy-TwmnPluginToGame($Plan,[string]$Root,[switch]$AllowOverwrite,[switch]$RemoveTwmn) {
    Invoke-TwmnInstallLock { Copy-TmlnPluginOwned $Plan $Root -AllowOverwrite:$AllowOverwrite -RemoveTwmn:$RemoveTwmn }
}
function Copy-TmlnPluginOwned($Plan,[string]$Root,[switch]$AllowOverwrite,[switch]$RemoveTwmn) {
    Initialize-TwmnAudit $Root
    Assert-TwmnIdle $Plan.directory
    $context=Get-TmlnPluginCopyContext $Plan $Root
    if($context.conflicts.Count -and !$RemoveTwmn){throw (Get-TwmnString 'plugin.requiresRemoval' @(($context.conflicts.target -join '; ')))}
    $changes=@(if($RemoveTwmn -and $context.active){Get-TmlnPluginChanges $Plan $context.record}else{$context.changes})
    $overwrites=@($changes | Where-Object {$_.existed})
    if($overwrites.Count -and !$AllowOverwrite){throw (Get-TwmnString 'plugin.conflicts' @(($overwrites.target -join '; ')))}
    foreach($file in $changes){
        if([IO.Directory]::Exists($file.target)){throw (Get-TwmnString 'plugin.targetDirectory' @($file.target))}
        if([IO.File]::Exists($file.target)){$handle=[IO.File]::Open($file.target,[IO.FileMode]::Open,[IO.FileAccess]::ReadWrite,[IO.FileShare]::None);$handle.Dispose()}
    }
    $directories=@(if($Plan.PSObject.Properties['directories']){$Plan.directories})
    foreach($directory in $directories){
        if(!(Test-TwmnWithin $Plan.directory $directory)){throw (Get-TwmnString 'plugin.path' @($directory))}
        Assert-TwmnPlainPath $directory
        if([IO.File]::Exists($directory)){throw (Get-TwmnString 'plugin.targetFile' @($directory))}
    }
    # Verify write access before removal, without changing any game content.
    $parents=@(@($changes | ForEach-Object {[IO.Path]::GetDirectoryName($_.target)})+@($directories | Where-Object {![IO.Directory]::Exists($_)}) | Select-Object -Unique)
    foreach($parent in $parents){
        while(![IO.Directory]::Exists($parent)){if([IO.File]::Exists($parent)){throw (Get-TwmnString 'plugin.targetFile' @($parent))};$parent=[IO.Path]::GetDirectoryName($parent)}
        Assert-TwmnPlainPath $parent
        $probe=Join-Path $parent ([guid]::NewGuid().ToString('N')+'.tmp')
        Write-TwmnBytes $probe ([byte[]]@());Remove-TwmnFile $probe
    }
    $removed=$false
    if($RemoveTwmn -and $context.active){[void](Disconnect-TmlnOwned $Plan.directory $Root);$removed=$true}
    # Removal can delete a file that matched the source during preview.
    $files=@()
    $transaction=Join-Path $script:TwmnAudit.directory ('plugin-copy-'+[guid]::NewGuid().ToString('N'))
    $written=[Collections.Generic.List[object]]::new();$created=[Collections.Generic.List[string]]::new()
    try{
        $files=@(Get-TmlnPluginChanges $Plan)
        foreach($file in $files){
            $file.existed=[IO.File]::Exists($file.target)
            if($file.existed){$file.backup=Join-Path $transaction ('original\'+$file.relative);Copy-TwmnFile $file.target $file.backup}
        }
        foreach($directory in @($directories+@($files | ForEach-Object {[IO.Path]::GetDirectoryName($_.target)}) | Select-Object -Unique | Sort-Object Length)){
            if(!(Test-TwmnWithin $Plan.directory $directory)){throw (Get-TwmnString 'plugin.path' @($directory))}
            Assert-TwmnPlainPath $directory
            $missing=[Collections.Generic.List[string]]::new();$cursor=$directory
            while(![IO.Directory]::Exists($cursor)){$missing.Add($cursor);$cursor=[IO.Path]::GetDirectoryName($cursor)}
            for($index=$missing.Count-1;$index -ge 0;$index--){
                $newDirectory=$missing[$index];$created.Add($newDirectory)
                Invoke-TwmnMutation 'create-directory' $newDirectory {[void][IO.Directory]::CreateDirectory($newDirectory)}
            }
        }
        foreach($file in $files){
            $written.Add($file)
            if($null -ne $file.bytes){Write-TwmnBytes $file.target $file.bytes}else{Copy-TwmnFile $file.source $file.target}
            $expected=if($null -ne $file.bytes){$file.bytes.Length}else{([IO.FileInfo]$file.source).Length}
            if(([IO.FileInfo]$file.target).Length -ne $expected){throw (Get-TwmnString 'plugin.length' @($file.target))}
            if($file.replacements){Write-TwmnAudit 'rewrite-plugin-paths' 'completed' $file.target $file.source ([string]$file.replacements)}
            if($file.warning){Write-TwmnAudit 'configuration-unchanged' 'warning' $file.target $file.source '' $file.warning}
        }
        if($files.Count -or $created.Count){
            $receipt=[ordered]@{time=[DateTimeOffset]::Now.ToString('o');environment=$Plan.environment;label=$Plan.label;directory=$Plan.directory;sourcesPreserved=$true;removedTwinmeleon=$removed;ownedDirectories=@($created.ToArray());files=@($files | Select-Object relative,source,target,backup,replacements,encoding,warning)}
            Write-TwmnJson (Join-Path $transaction 'copy.json') $receipt
            Register-TmlnPluginCopy $Root $Plan.directory (Join-Path $transaction 'copy.json')
        }
    }catch{
        $original=$_.Exception;$failures=[Collections.Generic.List[Exception]]::new();$failures.Add($original)
        try{Remove-TwmnFile (Join-Path $transaction 'copy.json')}catch{$failures.Add($_.Exception)}
        for($index=$written.Count-1;$index -ge 0;$index--){
            $file=$written[$index]
            try{if($file.existed){Copy-TwmnFile $file.backup $file.target}else{Remove-TwmnFile $file.target}}catch{$failures.Add($_.Exception)}
        }
        for($index=$created.Count-1;$index -ge 0;$index--){try{Remove-TwmnDirectory $created[$index]}catch{$failures.Add($_.Exception)}}
        if($removed){$original.Data['TwinmeleonRemoved']=$true;Write-Host (Get-TwmnString 'plugin.failedAfterRemoval')}
        if($failures.Count -gt 1){throw [AggregateException]::new((Get-TwmnString 'plugin.rollback'),$failures.ToArray())}
        throw
    }
    [pscustomobject]@{result='copied';directory=$Plan.directory;files=$files.Count;removedTwinmeleon=$removed;configurationFiles=@($files | Where-Object {$_.replacements}).Count;warnings=@($files | Where-Object {$_.warning});log=$script:TwmnAudit.path;receipt=$(if($files.Count -or $created.Count){Join-Path $transaction 'copy.json'}else{''})}
}
