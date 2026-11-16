function Read-TmlnInstallationRecord([string]$Root,[string]$Path) {
    try{$record=Read-TwmnJson $Path}
    catch [ArgumentException],[IO.InvalidDataException]{throw [IO.InvalidDataException]::new((Get-TwmnString 'record.invalid' @($Path)),$_.Exception)}
    foreach($name in @('format','directory','record_path','state','files','edits','runtime','workspace','reshade_entry','reshade_reused','cache_existed','log_existed')){
        if(!$record -or !$record.PSObject.Properties[$name]){throw [IO.InvalidDataException]::new((Get-TwmnString 'record.invalid' @($Path)))}
    }
    if($record.format -ne 1 -or $record.record_path -ine $Path -or (Get-TwmnRecordPath $Root $record.directory) -ine $Path){throw [IO.InvalidDataException]::new((Get-TwmnString 'record.invalid' @($Path)))}
    $record
}
function Get-TwmnRecords([string]$Root,$Issues=$null) {
    $directory = Join-Path $Root 'Installations'
    if (![IO.Directory]::Exists($directory)) { return }
    foreach($file in Get-ChildItem -LiteralPath $directory -Filter 'installation.json' -File -Recurse){
        try{Read-TmlnInstallationRecord $Root $file.FullName}
        catch [IO.InvalidDataException]{
            # A corrupt receipt is unusable attribution, not a veto on another game.
            if($null -ne $Issues){$Issues.Add($file.FullName)}
            Write-TwmnAudit 'read-installation' 'warning' $file.FullName '' '' $_.Exception.ToString()
            Write-Warning (Get-TwmnString 'record.skipped' @($file.FullName))
        }
    }
}
function Test-TmlnGameConnection($Record,[string]$Root) {
    if(![IO.Directory]::Exists($Record.directory)){return $false}
    $entry=@('dxgi.dll','d3d11.dll','d3d12.dll') | Where-Object {[IO.File]::Exists((Join-Path $Record.directory $_))}
    if(!$entry){return $false}
    $text=Get-TwmnTextOrEmpty (Join-Path $Record.directory 'ReShade.ini')
    $addon=Get-TwmnIniValue $text 'ADDON' 'AddonPath'
    $directory=if($addon){Resolve-TwmnPath $Record.directory $addon.Replace(',,',',')}else{$Record.directory}
    if([IO.File]::Exists((Join-Path $directory 'Twinmeleon.addon64'))){return $true}
    # A missing runtime can be repaired while the game's explicit binding stays live.
    $addon -and ((Test-TwmnWithin (Join-Path $Root 'Runtime') $directory) -or ($Record.runtime -and $directory -ieq (Join-Path $Record.runtime 'addons')))
}
function Get-TmlnGeneratedReShadeFiles($Record) {
    $paths=[Collections.Generic.List[string]]::new()
    if(!$Record.log_existed){
        Get-ChildItem -LiteralPath $Record.directory -File | Where-Object {$_.Name -match '^ReShade\.log(?:\d+|\.\d+)?$'} | ForEach-Object {$paths.Add($_.FullName)}
    }
    $directories=@();$cache=Join-Path $Record.directory 'ReShadeCache'
    if(!$Record.cache_existed -and [IO.Directory]::Exists($cache)){
        Assert-TwmnPlainPath $cache
        $items=@(Get-ChildItem -LiteralPath $cache -Recurse -Force)
        foreach($item in $items){Assert-TwmnPlainPath $item.FullName}
        $unknown=@($items | Where-Object {!$_.PSIsContainer -and ($_.Name -notlike 'reshade-*' -or $_.Extension -notin @('.cso','.i','.asm'))})
        if($unknown.Count){Write-TwmnAudit 'preserve-cache' 'warning' $cache '' '' ($unknown.FullName -join '; ')}
        $items | Where-Object {!$_.PSIsContainer -and $_ -notin $unknown} | ForEach-Object {$paths.Add($_.FullName)}
        $directories=@($items | Where-Object {$_.PSIsContainer} | Sort-Object {$_.FullName.Length} -Descending | Select-Object -ExpandProperty FullName)+@($cache)
    }
    [pscustomobject]@{files=@($paths);directories=$directories}
}
function Get-TmlnRemovalPlan($Record,[string]$Root,[switch]$PreserveSettings,[string]$PreserveEntry='') {
    $changes=[Collections.Generic.List[object]]::new();$issues=[Collections.Generic.List[string]]::new()
    if(![IO.Directory]::Exists($Record.directory)){return [pscustomobject]@{changes=@();issues=@($Record.directory);directories=@()}}
    $complete=$Record.PSObject.Properties['restoration_version'] -and $Record.restoration_version -eq 1
    if(!$complete){$issues.Add($Record.record_path)}
    $generated=Get-TmlnGeneratedReShadeFiles $Record
    $files=@($Record.files)
    $entries=@(@('dxgi.dll','d3d11.dll','d3d12.dll') | Where-Object {$_ -notin @($files.path) -and [IO.File]::Exists((Join-Path $Record.directory $_))})
    $hashes=@($files | Where-Object {$_.kind -eq 'reshade' -and $_.installed_hash} | Select-Object -ExpandProperty installed_hash)
    if($entries.Count -and $Record.runtime){
        $source=Join-Path $Record.runtime 'runtimes\reshade-6.8.0\Twinmeleon.ReShade.dll'
        if([IO.File]::Exists($source)){$hashes+=@(Get-FileHash -LiteralPath $source -ErrorAction Stop | Select-Object -ExpandProperty Hash)}
    }
    foreach($entry in $entries){
        $path=Join-Path $Record.directory $entry
        if($entry -notin @($files.path) -and [IO.File]::Exists($path) -and (Get-FileHash -LiteralPath $path -ErrorAction Stop).Hash -in $hashes){
            $files+=[pscustomobject]@{path=$entry;kind='reshade';existed=$false;backup='';installed_hash=(Get-FileHash -LiteralPath $path -ErrorAction Stop).Hash}
        }
    }
    $ini=Join-Path $Record.directory 'ReShade.ini'
    $addon=Get-TwmnIniValue (Get-TwmnTextOrEmpty $ini) 'ADDON' 'AddonPath'
    $addonDirectory=if($addon){Resolve-TwmnPath $Record.directory $addon.Replace(',,',',')}else{$Record.directory}
    $addonPath=Join-Path $addonDirectory 'Twinmeleon.addon64'
    if((Test-TwmnWithin $Record.directory $addonPath) -and [IO.File]::Exists($addonPath)){
        $relative=$addonPath.Substring($Record.directory.Length).TrimStart('\')
        if($relative -notin @($files.path)){$files+=[pscustomobject]@{path=$relative;kind='twmn';existed=$false;backup='';installed_hash=''}}
    }
    foreach($path in $generated.files){
        $relative=$path.Substring($Record.directory.Length).TrimStart('\')
        if($relative -notin @($files.path)){$files+=[pscustomobject]@{path=$relative;kind='reshade-generated';existed=$false;backup='';installed_hash=''}}
    }
    foreach($file in $files){
        if(($PreserveSettings -and $file.path -ieq 'Twinmeleon.ini') -or ($PreserveEntry -and $file.path -ieq $PreserveEntry)){continue}
        $path=Get-TwmnOwnedPath $Record $file
        $exists=[IO.File]::Exists($path);$source=Get-TmlnOriginalPath $Record $file -IfAvailable
        $operation='';$text=$null
        if($source){
            if(!$exists -or (Get-FileHash -LiteralPath $path -ErrorAction Stop).Hash -ine (Get-FileHash -LiteralPath $source -ErrorAction Stop).Hash){$operation='restore'}
        }elseif($file.kind -eq 'twmn'){
            if($exists){$operation='delete'}
        }elseif($file.existed){$issues.Add($path)}
        elseif($exists){
            if($file.kind -eq 'reshade-generated' -or ($file.installed_hash -and (Get-FileHash -LiteralPath $path -ErrorAction Stop).Hash -ieq $file.installed_hash)){$operation='delete'}
            elseif($complete -and $file.kind -eq 'reshade' -and [IO.Path]::GetExtension($file.path) -ine '.dll'){$operation='delete'}
            else{$issues.Add($path)}
        }
        if($operation){$changes.Add([pscustomobject]@{path=$path;operation=$operation;source=$source;text=$text})}
    }
    # Without an original INI, detach only recorded product references; keep the
    # unrelated ReShade settings instead of guessing the complete previous file.
    $ini=Join-Path $Record.directory 'ReShade.ini'
    if([IO.File]::Exists($ini) -and $ini -notin @($changes.path)){
        $before=Read-TwmnText $ini
        $after=$before
        foreach($edit in $Record.edits){
            if((Get-TwmnIniValue $after $edit.section $edit.key) -ceq $edit.installed){$after=Set-TwmnIniValue $after $edit.section $edit.key $edit.before -Delete:($null -eq $edit.before)}
        }
        $after=Remove-TmlnConnectionReferences $after $Record.directory $Root $Record.runtime
        if($after -cne $before){$changes.Add([pscustomobject]@{path=$ini;operation='write';source='';text=$after})}
    }
    [pscustomobject]@{changes=@($changes);issues=@($issues | Select-Object -Unique);directories=$generated.directories}
}
function Disconnect-Twmn([string]$Directory, [string]$Root) {
    Invoke-TwmnInstallLock { Disconnect-TmlnGameOwned $Directory $Root }
}
function Disconnect-TmlnOwned([string]$Directory,[string]$Root,[switch]$PreserveSettings,[string]$PreserveEntry='') {
    Initialize-TwmnAudit $Root
    $Directory = Get-TwmnDirectory $Directory -AllowMissing
    $recordPath = Get-TwmnRecordPath $Root $Directory
    if (![IO.File]::Exists($recordPath)) { throw (Get-TwmnString 'clean.noRecord' @($Directory)) }
    $record = New-TwmnRecord $Root $Directory
    if ($record.state -in @('removed','removed-reshade-kept')) {
        return [pscustomobject]@{ result = 'already-removed'; directory = $Directory }
    }
    Assert-TwmnIdle $Directory
    $plan=Get-TmlnRemovalPlan $record $Root -PreserveSettings:$PreserveSettings -PreserveEntry $PreserveEntry
    # Only actual writes need exclusive access; equal originals remain untouched.
    foreach ($change in $plan.changes) {
        $path=$change.path
        if ([IO.File]::Exists($path)) { $lock = [IO.File]::Open($path, [IO.FileMode]::Open, [IO.FileAccess]::ReadWrite, [IO.FileShare]::None); $lock.Dispose() }
        if ($change.source) {$handle=[IO.File]::OpenRead($change.source);$handle.Dispose()}
    }
    $record.state = 'removing'; Save-TwmnRecord $record
    foreach ($change in $plan.changes) {
        switch($change.operation){
            restore {Copy-TwmnFile $change.source $change.path;if((Get-FileHash -LiteralPath $change.path -ErrorAction Stop).Hash -ine (Get-FileHash -LiteralPath $change.source -ErrorAction Stop).Hash){throw (Get-TwmnString 'clean.changed' @($change.path))}}
            write {Write-TwmnText $change.path $change.text}
            delete {Remove-TwmnFile $change.path}
        }
    }
    foreach($directory in $plan.directories){if([IO.Directory]::Exists($directory) -and !@(Get-ChildItem -LiteralPath $directory -Force).Count){Remove-TwmnDirectory $directory}}
    $remaining = @($plan.changes | Where-Object operation -eq 'delete' | Where-Object {Test-Path -LiteralPath $_.path} | Select-Object -ExpandProperty path)
    if ($remaining.Count) { throw (Get-TwmnString 'clean.remaining' @(($remaining -join '; '))) }
    $record.state = 'removed'
    $record | Add-Member -NotePropertyName restoration_issues -NotePropertyValue @($plan.issues) -Force
    $record.updated_at = [DateTimeOffset]::Now.ToString('yyyy-MM-dd HH:mm zzz'); Save-TwmnRecord $record
    # Small completed records are retained for attribution. Remove original
    # binary backups only after restoration was verified, not on a failed run.
    foreach ($file in $record.files) {
        if($file.path -ieq $PreserveEntry){continue}
        if ($file.backup -and (Test-TwmnWithin (Join-Path ([IO.Path]::GetDirectoryName($recordPath)) 'original') $file.backup)) { Remove-TwmnFile $file.backup }
    }
    $hadReShade=@($record.files | Where-Object {$_.kind -eq 'reshade' -and $_.existed -and $_.path -ieq $record.reshade_entry}).Count -gt 0
    if($plan.issues.Count){Write-Warning (Get-TwmnString 'clean.partial' @(($plan.issues -join '; ')))}
    [pscustomobject]@{ result = $(if($plan.issues.Count){'removed-incomplete'}else{$record.state}); directory = $Directory; retainedPreexistingReShade = $hadReShade; workspacePreserved = $record.workspace; unrestored=@($plan.issues) }
}
function Clear-TwmnLogs([string]$Root) {
    Initialize-TwmnAudit $Root
    foreach ($logs in Get-TmlnLogDirectories $Root) {
        if (![IO.Directory]::Exists($logs)) { continue }
        Assert-TwmnPlainPath $logs
        foreach ($file in @(Get-ChildItem -LiteralPath $logs -File -Recurse | Where-Object { $_.Name -like 'twmn-*' -and $_.Extension -in @('.jsonl', '.log', '.txt') })) {
            Remove-TwmnFile $file.FullName
        }
    }
    'Only Twmn logs were removed; plugin environments, settings and TWABs were retained.'
}
function Get-TmlnUninstallSettings([string]$Root,[switch]$DeleteWorkspace) {
    $path=Join-Path $Root 'Settings.ini';$text=''
    if([IO.File]::Exists($path)){
        try{$text=Read-TwmnText $path}
        catch [Text.DecoderFallbackException],[IO.InvalidDataException]{
            if($DeleteWorkspace){throw}
            Write-TwmnAudit 'read-settings' 'warning' $path '' '' $_.Exception.ToString()
            Write-Warning (Get-TwmnString 'clean.unreadableSettings' @($path))
        }
    }
    $valid=(Get-TwmnIniValue $text 'General' 'format') -eq '1'
    if($DeleteWorkspace -and !$valid){throw (Get-TwmnString 'clean.noSettings' @($Root))}
    $workspace=if($valid){Get-TwmnIniValue $text 'General' 'workspace'}else{''}
    if($DeleteWorkspace -and (!$workspace -or ![IO.Path]::IsPathRooted($workspace))){throw (Get-TwmnString 'install.workspace' @($path))}
    [pscustomobject]@{path=$path;valid=$valid;workspace=$workspace}
}
function Uninstall-Twmn([string]$Root, [switch]$DeleteWorkspace) {
    Initialize-TwmnAudit $Root
    $Root = [IO.Path]::GetFullPath($Root); Assert-TwmnPlainPath $Root
    $configuration=Get-TmlnUninstallSettings $Root -DeleteWorkspace:$DeleteWorkspace
    $settings=$configuration.path
    $issues=[Collections.Generic.List[string]]::new()
    $records=@(Get-TwmnRecords $Root $issues)
    $validSettings=$configuration.valid
    $identified=$records.Count -gt 0 -or $issues.Count -gt 0
    $manifestPath=Join-Path $Root 'Runtime\current\package.json'
    if(!$validSettings -and !$identified -and [IO.File]::Exists($manifestPath)){
        $manifest=Read-TwmnJson $manifestPath
        $identified=$manifest.PSObject.Properties['format'] -and $manifest.format -eq 2 -and $manifest.PSObject.Properties['files'] -and
            'addons/Twinmeleon.addon64' -in @($manifest.files.path) -and 'ngx-probe/Twinmeleon.NgxHost.exe' -in @($manifest.files.path)
    }
    if(!$validSettings -and ($DeleteWorkspace -or !$identified)){throw (Get-TwmnString 'clean.noSettings' @($Root))}
    $active = @($records | Where-Object { $_.state -notin @('removed', 'removed-reshade-kept') -and (Test-TmlnGameConnection $_ $Root) })
    if ($active.Count) { throw (Get-TwmnString 'clean.active' @(($active.directory -join '; '))) }
    $workspace = $configuration.workspace
    if ($DeleteWorkspace -and $workspace) {
        $resolved = [IO.Path]::GetFullPath($workspace)
        if ($resolved -ieq [IO.Path]::GetPathRoot($resolved) -or $resolved -ieq $Root -or (Test-TwmnWithin $resolved $Root)) { throw (Get-TwmnString 'clean.unsafe' @($resolved)) }
        foreach ($name in @('UserProfile','DesktopDirectory','MyDocuments','LocalApplicationData','ApplicationData','CommonApplicationData','Windows','ProgramFiles','ProgramFilesX86')) {
            $protected = [Environment]::GetFolderPath($name)
            if ($protected -and $resolved.TrimEnd('\') -ieq $protected.TrimEnd('\')) { throw (Get-TwmnString 'clean.protected' @($resolved)) }
        }
        if (Test-Path -LiteralPath (Join-Path $resolved '.git')) { throw (Get-TwmnString 'clean.repository' @($resolved)) }
        Assert-TwmnPlainPath $resolved
        # Explicit user selection is required; default uninstall never deletes
        # plugin/model/TWAB content. Every descendant is checked before recursion.
        if ([IO.Directory]::Exists($resolved)) {
            foreach ($item in @(Get-ChildItem -LiteralPath $resolved -Force -Recurse)) { Assert-TwmnPlainPath $item.FullName }
            Remove-TwmnTree $resolved
            if (Test-Path -LiteralPath $resolved) { throw (Get-TwmnString 'clean.workspace' @($resolved)) }
        }
    }
    # Delete only known shared product directories. Unknown root contents and a
    # retained default Workspace remain, rather than removing the whole root.
    foreach ($name in @('Runtime', 'Installations')) {
        if($issues.Count){continue}
        $directory = Join-Path $Root $name
        if ([IO.Directory]::Exists($directory)) {
            foreach ($item in @(Get-ChildItem -LiteralPath $directory -Force -Recurse)) { Assert-TwmnPlainPath $item.FullName }
            Assert-TwmnPlainPath $directory
            Remove-TwmnTree $directory
            if (Test-Path -LiteralPath $directory) { throw (Get-TwmnString 'clean.shared' @($directory)) }
        }
    }
    $setup = Join-Path $Root 'Setup'
    if ([IO.Directory]::Exists($setup)) {
        $owned = @(Get-TwmnSetupFiles) + @(Get-TwmnObsoleteSetupFiles)
        foreach ($file in @(Get-ChildItem -LiteralPath $setup -File -Recurse)) {
            $relative = $file.FullName.Substring($setup.Length).TrimStart('\')
            if ($relative -notin $owned) {Write-TwmnAudit 'preserve-setup-file' 'warning' $file.FullName '' '';continue}
            Remove-TwmnFile $file.FullName
        }
        Assert-TwmnPlainPath $setup
        # Manage/modules were read completely before execution. The BAT entry
        # uses a parsed command block so its final pause/exit survives deletion.
        foreach($directory in @(Get-ChildItem -LiteralPath $setup -Directory -Recurse | Where-Object {!($_.Attributes -band [IO.FileAttributes]::ReparsePoint)} | Sort-Object {$_.FullName.Length} -Descending)+@(Get-Item -LiteralPath $setup)){
            if(!@(Get-ChildItem -LiteralPath $directory.FullName -Force).Count){Remove-TwmnDirectory $directory.FullName}
        }
    }
    if ($DeleteWorkspace) { Remove-TwmnFile $settings }
    if($issues.Count){Write-Warning (Get-TwmnString 'uninstall.retainedRuntime' @(($issues -join '; ')))}
    [pscustomobject]@{ result = 'uninstalled'; workspace = $workspace; workspaceDeleted = [bool]$DeleteWorkspace; sharedSettingsPreserved = !$DeleteWorkspace; cleanupToolsRemoved = ![IO.File]::Exists((Join-Path $setup 'Setup.bat')); sharedRuntimePreserved = $issues.Count -gt 0 }
}
