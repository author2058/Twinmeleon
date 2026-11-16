function Save-TwmnRecord($Record) { Write-TwmnJson $Record.record_path $Record }
function Get-TmlnOriginalPath($Record,$File,[switch]$IfAvailable) {
    if(!$File.existed -or $File.kind -eq 'twmn'){return ''}
    $original=Join-Path ([IO.Path]::GetDirectoryName($Record.record_path)) 'original'
    if(!$File.backup -or ![IO.File]::Exists($File.backup)){
        if($IfAvailable){return ''}
        throw (Get-TwmnString 'clean.original' @($File.backup))
    }
    if(!(Test-TwmnWithin $original $File.backup)){throw (Get-TwmnString 'clean.original' @($File.backup))}
    Assert-TwmnPlainPath $File.backup
    $File.backup
}
function Initialize-TwmnReShadeBase($Record) {
    $path=Join-Path $Record.directory 'ReShade.ini'
    # ReShade canonicalizes an explicit base before creating global/runtime INI caches.
    # This keeps WindowsApps and junction aliases from writing stale copies of one file.
    if(!(Get-TwmnIniValue (Get-TwmnTextOrEmpty $path) 'INSTALL' 'BasePath')) {
        Set-TwmnRecordedIni $Record 'INSTALL' 'BasePath' '.'
    }
}
function Get-TwmnOwnedPath($Record, $File) {
    $path = [IO.Path]::GetFullPath((Join-Path $Record.directory $File.path))
    if (!(Test-TwmnWithin $Record.directory $path) -or $path -eq $Record.directory) { throw (Get-TwmnString 'record.path' @($path)) }
    Assert-TwmnPlainPath $path
    $path
}
function Add-TwmnOwnedFile($Record, [string]$Relative, [string]$Kind) {
    $items = @($Record.files | Where-Object { $_.path -ieq $Relative })
    if ($items.Count) { return $items[0] }
    $entry = [pscustomobject]@{ path = $Relative; kind = $Kind; existed = $false; backup = ''; installed_hash = '' }
    $destination = Get-TwmnOwnedPath $Record $entry
    $entry.existed = [IO.File]::Exists($destination)
    if ($entry.existed -and $Kind -ne 'twmn') {
        $entry.backup = Join-Path ([IO.Path]::GetDirectoryName($Record.record_path)) ('original\' + $Relative)
        Copy-TwmnFile $destination $entry.backup
    }
    $Record.files = @($Record.files) + $entry
    Save-TwmnRecord $Record
    $entry
}
function Initialize-TmlnRestoration($Record,[string]$Root) {
    # Capture once, before the first game write. Updates keep this same baseline.
    foreach($name in @('Twinmeleon.addon64','Twinmeleon.Installation.ini')){
        if([IO.File]::Exists((Join-Path $Record.directory $name))){[void](Add-TwmnOwnedFile $Record $name 'twmn')}
    }
    $names=@('ReShade.ini','ReShadePreset.ini')
    foreach($name in @('dxgi.dll','d3d11.dll','d3d12.dll','ReShade64.dll')){
        $path=Join-Path $Record.directory $name
        if([IO.File]::Exists($path) -and (Get-TwmnPe $path).ReShade){$names+=$name}
    }
    $preset=Get-TwmnIniValue (Get-TwmnTextOrEmpty (Join-Path $Record.directory 'ReShade.ini')) 'GENERAL' 'PresetPath'
    if($preset){
        $path=Resolve-TwmnPath $Record.directory $preset.Replace(',,',',')
        if((Test-TwmnWithin $Record.directory $path) -and $path -ine $Record.directory){$names+=$path.Substring($Record.directory.Length).TrimStart('\')}
    }
    foreach($name in @($names | Select-Object -Unique)){
        $file=Add-TwmnOwnedFile $Record $name 'reshade'
        if($file.existed -and $name -ieq 'ReShade.ini'){
            $before=Read-TwmnText $file.backup
            $original=Remove-TmlnConnectionReferences $before $Record.directory $Root (Get-TwmnEffectiveRuntime $Record.directory $Root)
            if($original -cne $before){Write-TwmnText $file.backup $original}
        }
    }
    $Record.cache_existed=[IO.Directory]::Exists((Join-Path $Record.directory 'ReShadeCache'))
    $Record.log_existed=@(Get-ChildItem -LiteralPath $Record.directory -File | Where-Object {$_.Name -match '^ReShade\.log(?:\d+|\.\d+)?$'}).Count -gt 0
    $Record.restoration_version=1
    Save-TwmnRecord $Record
}
function Install-TwmnFile($Record, [string]$Source, [string]$Relative, [string]$Kind) {
    $entry = Add-TwmnOwnedFile $Record $Relative $Kind
    $destination = Get-TwmnOwnedPath $Record $entry
    $hash = (Get-FileHash -LiteralPath $Source -Algorithm SHA256).Hash
    if (![IO.File]::Exists($destination) -or (Get-FileHash -LiteralPath $destination -Algorithm SHA256).Hash -ine $hash) { Copy-TwmnFile $Source $destination }
    $entry.installed_hash = $hash
    Save-TwmnRecord $Record
}
function Install-TwmnText($Record, [string]$Text, [string]$Relative, [string]$Kind) {
    $entry = Add-TwmnOwnedFile $Record $Relative $Kind
    $destination = Get-TwmnOwnedPath $Record $entry
    if (![IO.File]::Exists($destination) -or (Read-TwmnText $destination) -cne $Text) { Write-TwmnText $destination $Text }
    $entry.installed_hash = (Get-FileHash -LiteralPath $destination -Algorithm SHA256).Hash
    Save-TwmnRecord $Record
}
function Initialize-Twmn([string]$Root, [string]$Workspace, [switch]$NonInteractive) {
    $Root = [IO.Path]::GetFullPath($Root)
    Initialize-TwmnAudit $Root
    Assert-TwmnPlainPath $Root
    Invoke-TwmnSettingsLock {
        $settings = Join-Path $Root 'Settings.ini'
        $text = Get-TwmnTextOrEmpty $settings
        $exists = [IO.File]::Exists($settings)
        if ($exists -and (Get-TwmnIniValue $text 'General' 'format') -ne '1') { throw (Get-TwmnString 'settings.format' @($settings)) }
        $saved = Get-TwmnIniValue $text 'General' 'workspace'
        if (!$Workspace) { $Workspace = $saved }
        if (!$Workspace) {
            $Workspace = Join-Path $Root 'Workspace'
        }
        $Workspace = [IO.Path]::GetFullPath($Workspace)
        Assert-TwmnPlainPath $Workspace
        [void][IO.Directory]::CreateDirectory($Root)
        [void][IO.Directory]::CreateDirectory($Workspace)
        foreach ($child in @('environments', 'logs', 'sessions')) { [void][IO.Directory]::CreateDirectory((Join-Path $Workspace $child)) }
        # Installation owns only workspace metadata. Runtime defaults and explicit
        # panel edits own appearance/input preferences; no game INI is migrated.
        if (!$exists -or $Workspace -cne $saved) {
            $text = Set-TwmnIniValue $text 'General' 'format' '1'
            $text = Set-TwmnIniValue $text 'General' 'workspace' $Workspace
            Write-TwmnText $settings $text
        }
        [pscustomobject]@{ root = $Root; settings = $settings; workspace = $Workspace }
    }
}
function Get-TwmnDefaultOverlayKey([string]$SettingsPath) {
    $text=Invoke-TwmnSettingsLock { Read-TwmnText $SettingsPath }
    [uint32]$key=118;[uint32]$modifiers=1
    $keyText=Get-TwmnIniValue $text 'UI' 'ReShadePanelKey'
    $modifiersText=Get-TwmnIniValue $text 'UI' 'ReShadePanelModifiers'
    if(($null -ne $keyText -and ![uint32]::TryParse($keyText,[ref]$key)) -or
        ($null -ne $modifiersText -and ![uint32]::TryParse($modifiersText,[ref]$modifiers)) -or $key -gt 255 -or $modifiers -gt 7) {
        throw (Get-TwmnString 'settings.shortcut' @($SettingsPath))
    }
    # The public ReShade setting orders its modifiers as Ctrl/Shift/Alt.
    "$key,$($modifiers -band 1),$(($modifiers -shr 2) -band 1),$(($modifiers -shr 1) -band 1)"
}
function New-TwmnRecord([string]$Root, [string]$Directory,[switch]$Fresh) {
    $path = Get-TwmnRecordPath $Root $Directory
    if (!$Fresh -and [IO.File]::Exists($path)) {
        $record = Read-TmlnInstallationRecord $Root $path
        return $record
    }
    [pscustomobject]@{ format = 1; restoration_version = 0; directory = $Directory; record_path = $path; runtime = ''; workspace = ''; version = ''; state = 'preparing'; files = @(); edits = @(); reshade_entry = ''; reshade_reused = $false; cache_existed = $false; log_existed = $false; started_at = [DateTimeOffset]::Now.ToString('yyyy-MM-dd HH:mm zzz'); updated_at = '' }
}
function Get-TmlnReShadeInstallContext([string]$Directory,[string]$Root,[switch]$ForInstallation) {
    $entry=''
    foreach($name in @('dxgi.dll','d3d11.dll','d3d12.dll')) {
        $file=Join-Path $Directory $name
        if(![IO.File]::Exists($file)){continue}
        $pe=Get-TwmnPe $file
        if($pe.ReShade) {
            if($pe.Machine -ne 0x8664){throw (Get-TwmnString 'install.x64' @($file))}
            if(!$entry){$entry=$name}
        } elseif($name -eq 'dxgi.dll'){throw (Get-TwmnString 'install.occupied' @($file))}
    }
    $failure=$null
    try{$record=New-TwmnRecord $Root $Directory}
    catch [IO.InvalidDataException]{
        if(!$ForInstallation){throw}
        $failure=$_;$record=New-TwmnRecord $Root $Directory -Fresh
    }
    $present=$entry -or [IO.File]::Exists((Join-Path $Directory 'Twinmeleon.ini')) -or [IO.File]::Exists((Join-Path $Directory 'ReShade.ini'))
    $active=$record.state -notin @('removed','removed-reshade-kept') -and [bool]$record.reshade_entry -and $present
    $owned=@($record.files | Where-Object {$_.path -ieq $entry -and $_.installed_hash})
    $managed=$entry -and !$record.reshade_reused -and $owned.Count -and (Get-FileHash -LiteralPath (Join-Path $Directory $entry) -ErrorAction Stop).Hash -ieq $owned[0].installed_hash
    $original=@($record.files | Where-Object {$_.path -ieq $record.reshade_entry -and $_.existed -and $_.kind -eq 'reshade'})
    $canReuse=[bool]$entry -and (!$active -or !$managed -or $original.Count -gt 0)
    $mode=if($active -and $record.reshade_reused -and $entry){'reuse'}else{'replace'}
    [pscustomobject]@{entry=$entry;record=$record;active=$active;canReuse=$canReuse;mode=$mode;changedEntry=($active -and [bool]$entry -and !$record.reshade_reused -and !$managed);recordFailure=$failure}
}
function Install-TmlnReShade($Record,[string]$Runtime,[switch]$AllowChanged) {
    if($Record.reshade_reused){return}
    $source=Join-Path $Runtime 'runtimes\reshade-6.8.0\Twinmeleon.ReShade.dll'
    $path=Join-Path $Record.directory $Record.reshade_entry
    $owned=@($Record.files | Where-Object {$_.path -ieq $Record.reshade_entry})
    if(!$AllowChanged -and $owned.Count -and $owned[0].installed_hash -and [IO.File]::Exists($path)) {
        $hash=(Get-FileHash -LiteralPath $path -Algorithm SHA256).Hash
        if($hash -ine $owned[0].installed_hash -and $hash -ine (Get-FileHash -LiteralPath $source -Algorithm SHA256).Hash){throw (Get-TwmnString 'install.changedReShade' @($path))}
    }
    Install-TwmnFile $Record $source $Record.reshade_entry 'reshade'
}
function Connect-Twmn([string]$Directory,[string]$Package,[string]$Root,[string]$Workspace,[switch]$NonInteractive,[switch]$Development,[ValidateSet('auto','reuse','replace')][string]$ReShadeMode='auto',[switch]$UsePackageRuntime) {
    Invoke-TwmnInstallLock { Connect-TwmnOwned $Directory $Package $Root $Workspace -NonInteractive:$NonInteractive -Development:$Development -ReShadeMode $ReShadeMode -UsePackageRuntime:$UsePackageRuntime }
}
function Connect-TwmnOwned([string]$Directory,[string]$Package,[string]$Root,[string]$Workspace,[switch]$NonInteractive,[switch]$Development,[ValidateSet('auto','reuse','replace')][string]$ReShadeMode='auto',[switch]$UsePackageRuntime) {
    $Directory = Get-TwmnDirectory $Directory
    Assert-TwmnPlainPath $Directory
    Assert-TwmnIdle $Directory
    $manifest = Get-TwmnPackage $Package
    $iniPath = Join-Path $Directory 'ReShade.ini'
    $iniBefore = Get-TwmnTextOrEmpty $iniPath
    $redirectPath=''
    $redirect = Get-TwmnIniValue $iniBefore 'INSTALL' 'BasePath'
    if ($redirect) { $redirect = $redirect.Replace(',,',',') }
    if ($redirect -and (Resolve-TwmnPath $Directory $redirect) -ine $Directory) {
        $redirectPath=Resolve-TwmnPath $Directory $redirect
        if([IO.Directory]::Exists($redirectPath)){throw (Get-TwmnString 'install.redirect' @($redirect))}
        $iniBefore=Set-TwmnIniValue $iniBefore 'INSTALL' 'BasePath' '.'
    }
    $effectiveRuntime=if($UsePackageRuntime){Join-Path $Root 'Runtime\current'}else{Get-TwmnEffectiveRuntime $Directory $Root}
    $repairOverride=$effectiveRuntime -ine (Join-Path $Root 'Runtime\current') -and [IO.Path]::GetFullPath($Package) -ieq $effectiveRuntime
    $packageRuntime = if($repairOverride){$effectiveRuntime}else{Get-TwmnRuntimePath $Root $manifest -Development:$Development}
    $runtime = if($Development){$packageRuntime}else{$effectiveRuntime}
    # Validate a preserved developer binding before either restoring or updating the game.
    if(!$Development -and !$repairOverride -and $runtime -ine (Join-Path $Root 'Runtime\current')){[void](Get-TwmnPackage $runtime)}
    $context=Get-TmlnReShadeInstallContext $Directory $Root -ForInstallation
    $mode=$ReShadeMode
    if($mode -eq 'auto') {
        if(!$context.active -and $context.canReuse){throw (Get-TwmnString 'install.chooseReShade')}
        $mode=$context.mode
    }
    if($mode -eq 'reuse' -and !$context.canReuse){throw (Get-TwmnString 'install.noOriginalReShade')}
    if($context.active -and $mode -ne $context.mode) {
        # Switching is a restore/reconnect, while the game's user settings stay in place.
        $disconnected=Disconnect-TmlnOwned $Directory $Root -PreserveSettings -PreserveEntry:$(if($mode -eq 'reuse' -and $context.changedEntry){$context.entry}else{''})
        try{return Connect-TwmnOwned $Directory $Package $Root $Workspace -NonInteractive:$NonInteractive -Development:$Development -ReShadeMode $mode -UsePackageRuntime:$UsePackageRuntime}
        catch{$_.Exception.Data['TwinmeleonPreviousReShadeRestored']=$disconnected.result -eq 'removed';$_.Exception.Data['TwinmeleonRemoved']=$true;throw}
    }
    $entry=$context.entry
    $previousAddonPath = Get-TwmnIniValue $iniBefore 'ADDON' 'AddonPath'
    if ($previousAddonPath) { $previousAddonPath = $previousAddonPath.Replace(',,',',') }
    $record = $context.record
    if(!$context.active -and $record.reshade_entry -and $record.state -notin @('removed','removed-reshade-kept')){
        Initialize-TwmnAudit $Root
        $record.state='removed'
        Save-TwmnRecord $record
        Write-TwmnAudit 'retire-installation' 'completed' $Directory '' '' 'No current connection files remain; a new installation captures the current state.'
    }
    if ($record.state -in @('removed','removed-reshade-kept')) {
        $original=Join-Path ([IO.Path]::GetDirectoryName($record.record_path)) 'original'
        if([IO.Directory]::Exists($original) -and @(Get-ChildItem -LiteralPath $original -File -Recurse).Count){
            Initialize-TwmnAudit $Root
            $archive=Join-Path $script:TwmnAudit.directory ('retained-originals-'+[guid]::NewGuid().ToString('N'))
            Assert-TwmnPlainPath $original;Assert-TwmnPlainPath $archive
            Copy-TwmnFile $record.record_path ($archive+'.json')
            Invoke-TwmnMutation 'move-directory' $archive {[IO.Directory]::Move($original,$archive)} $original
        }
        # A new connection takes a fresh pre-install snapshot; the completed
        # record is attribution history, not ownership of files created later.
        $record.files=@();$record.edits=@();$record.reshade_entry='';$record.runtime=''
        $record.PSObject.Properties.Remove('restoration_issues')
        $record | Add-Member -NotePropertyName started_at -NotePropertyValue ([DateTimeOffset]::Now.ToString('yyyy-MM-dd HH:mm zzz')) -Force
        $record.state='preparing'
        $record | Add-Member -NotePropertyName restoration_version -NotePropertyValue 0 -Force
    }
    $captureOriginal=$record.state -eq 'preparing' -and $record.PSObject.Properties['restoration_version'] -and $record.restoration_version -eq 0
    $addonDirectory = if ($previousAddonPath) { Resolve-TwmnPath $Directory $previousAddonPath } else { $Directory }
    $otherAddons = @(Get-ChildItem -LiteralPath $addonDirectory -File -ErrorAction SilentlyContinue | Where-Object { $_.Extension -in @('.addon', '.addon64') -and $_.Name -ine 'Twinmeleon.addon64' })
    $oldRuntime = $record.runtime
    # An explicit developer binding can outlive its receipt and package format.
    # Only recognize this application's runtime directory, with no other add-ons
    # to detach. Old payload is never used as the new installation source.
    if ($Development -and !$oldRuntime -and $effectiveRuntime -ine (Join-Path $Root 'Runtime\current') -and
        (Test-TwmnWithin (Join-Path $Root 'Runtime') $effectiveRuntime) -and
        $addonDirectory -ieq (Join-Path $effectiveRuntime 'addons') -and !$otherAddons.Count) {
        $oldRuntime = $effectiveRuntime
    }
    $oldAddonPath = if ($oldRuntime) { Join-Path $oldRuntime 'addons' } else { '' }
    # The current package's destination is known without a historical receipt.
    # A valid receipt additionally identifies a previous build during updates.
    $managedAddonPath = $previousAddonPath -and (($addonDirectory -ieq (Join-Path $runtime 'addons')) -or ($oldAddonPath -and $addonDirectory -ieq $oldAddonPath))
    if (!$managedAddonPath -and $previousAddonPath -and !(Test-TwmnWithin $Directory $addonDirectory)) {
        if([IO.Directory]::Exists($addonDirectory)){throw (Get-TwmnString 'install.addonPath' @($addonDirectory))}
        $previousAddonPath='';$addonDirectory=$Directory
    }
    # Validate the target before creating preferences or copying public files.
    Initialize-TwmnAudit $Root
    if($context.recordFailure){
        $source=[IO.Path]::GetDirectoryName($record.record_path)
        $archive=Join-Path $script:TwmnAudit.directory ('unreadable-installation-'+[guid]::NewGuid().ToString('N'))
        Assert-TwmnPlainPath $source;Assert-TwmnPlainPath $archive
        if(!(Test-TwmnWithin $Root $source) -or !(Test-TwmnWithin $Root $archive)){throw (Get-TwmnString 'record.path' @($source))}
        Write-TwmnAudit 'read-installation' 'warning' $record.record_path '' '' $context.recordFailure.Exception.ToString()
        Invoke-TwmnMutation 'move-directory' $archive {[IO.Directory]::Move($source,$archive)} $source
        Write-Warning (Get-TwmnString 'record.replaced' @($archive))
    }
    $settings = Initialize-Twmn $Root $Workspace -NonInteractive:$NonInteractive
    $runtimeUpdate=if($repairOverride){[pscustomobject]@{path=$effectiveRuntime;changed=$false}}else{Install-TwmnRuntime $Package $manifest $Root -Development:$Development}
    $record.reshade_reused = $mode -eq 'reuse'
    $record.reshade_entry = if ($entry) { $entry } else { 'dxgi.dll' }
    if ($captureOriginal) {
        $record.cache_existed = Test-Path -LiteralPath (Join-Path $Directory 'ReShadeCache')
        $record.log_existed = Test-Path -LiteralPath (Join-Path $Directory 'ReShade.log')
    }
    if($captureOriginal){Initialize-TmlnRestoration $record $Root}
    # A deleted external base is no longer a live installation; the fresh local
    # setting is recorded only after the original configuration was captured.
    if($redirect -and $redirectPath -and ![IO.Directory]::Exists($redirectPath)){Set-TwmnRecordedIni $record 'INSTALL' 'BasePath' '.'}
    if(!$previousAddonPath -and (Get-TwmnIniValue (Get-TwmnTextOrEmpty $iniPath) 'ADDON' 'AddonPath')){Set-TwmnRecordedIni $record 'ADDON' 'AddonPath' (Join-Path $runtime 'addons')}
    $record.runtime = $runtime; $record.version = $manifest.version; $record.state = 'installing'
    Save-TwmnRecord $record
    Install-TmlnReShade $record $runtime -AllowChanged:($ReShadeMode -ne 'auto')
    # Keep existing add-ons in place. ReShade 6.8 has one AddonPath, not a list.
    if ((!$managedAddonPath -and $otherAddons.Count) -or ($previousAddonPath -and !$managedAddonPath)) {
        $relativeDirectory = $addonDirectory.Substring($Directory.Length).TrimStart('\')
        $relative = if ($relativeDirectory) { Join-Path $relativeDirectory 'Twinmeleon.addon64' } else { 'Twinmeleon.addon64' }
        Install-TwmnFile $record (Join-Path $runtime 'addons\Twinmeleon.addon64') $relative 'twmn'
    } else { Set-TwmnRecordedIni $record 'ADDON' 'AddonPath' (Join-Path $runtime 'addons') }
    Initialize-TwmnReShadeBase $record
    $effectBefore = Get-TwmnIniValue (Get-TwmnTextOrEmpty $iniPath) 'GENERAL' 'EffectSearchPaths'
    if ($oldRuntime) { $effectBefore = Join-TwmnSearchPaths @(Get-TwmnSearchPaths $effectBefore | Where-Object { $_ -ine (Join-Path $oldRuntime 'ngx-probe') }) }
    $effectPaths = Add-TwmnSearchPath $effectBefore (Join-Path $runtime 'ngx-probe')
    Set-TwmnRecordedIni $record 'GENERAL' 'EffectSearchPaths' $effectPaths 'append'
    if (!$record.reshade_reused) {
        Set-TwmnRecordedIni $record 'GENERAL' 'IntermediateCachePath' (Join-Path $Directory 'ReShadeCache')
        # TutorialProgress=4 is ReShade's own "Skip Tutorial" state.
        if ($null -eq (Get-TwmnIniValue (Get-TwmnTextOrEmpty $iniPath) 'OVERLAY' 'TutorialProgress')) {
            Set-TwmnRecordedIni $record 'OVERLAY' 'TutorialProgress' '4'
        }
    }
    if (!$record.reshade_reused -and $null -eq (Get-TwmnIniValue (Get-TwmnTextOrEmpty $iniPath) 'INPUT' 'KeyOverlay')) { Write-TwmnText $iniPath (Set-TwmnIniValue (Read-TwmnText $iniPath) 'INPUT' 'KeyOverlay' (Get-TwmnDefaultOverlayKey $settings.settings)) }
    Set-TwmnGameSelection $record $runtime $settings.workspace -Development:$Development -ResetRuntimeOverride:$UsePackageRuntime
    if(!$Development -and !$repairOverride){Update-TwmnRegisteredGames $Root $Directory $packageRuntime -RuntimeChanged:$runtimeUpdate.changed}
    $result=Test-TwmnInstallation $Directory $Root
    if(!$repairOverride){Complete-TwmnRuntimeUpdate $Root $packageRuntime}
    $result
}
function Test-TwmnInstallation([string]$Directory, [string]$Root) {
    $Directory = Get-TwmnDirectory $Directory
    $record = New-TwmnRecord $Root $Directory
    if ($record.state -ne 'installed') { throw (Get-TwmnString 'check.incomplete' @($record.record_path)) }
    foreach ($name in @('ReShade.ini','Twinmeleon.ini')) {
        $path = Join-Path $Directory $name
        if (![IO.File]::Exists($path)) { throw (Get-TwmnString 'check.configuration' @($path)) }
    }
    $marker = Read-TwmnText (Join-Path $Directory 'Twinmeleon.ini')
    if ((Get-TwmnEffectiveRuntime $Directory $Root) -ine $record.runtime) { throw (Get-TwmnString 'check.runtimePath') }
    $settingsPath = Join-Path $Root 'Settings.ini'
    if (!$settingsPath -or ![IO.File]::Exists($settingsPath)) { throw (Get-TwmnString 'check.settings' @($settingsPath)) }
    if ((Get-TwmnIniValue (Read-TwmnText $settingsPath) 'General' 'format') -ne '1') { throw (Get-TwmnString 'settings.format' @($settingsPath)) }
    $actualWorkspace = Get-TwmnWorkspace $Root
    if (!$actualWorkspace -or ![IO.Directory]::Exists((Resolve-TwmnPath $Directory $actualWorkspace))) { throw (Get-TwmnString 'check.workspace' @($actualWorkspace)) }
    $manifest = Read-TwmnJson (Join-Path $record.runtime 'package.json')
    foreach ($file in $manifest.files) {
        $path = Join-Path $record.runtime $file.path
        if (![IO.File]::Exists($path)) { throw (Get-TwmnString 'check.runtimeFile' @($path)) }
        if ((Get-FileHash -LiteralPath $path -Algorithm SHA256).Hash -ine $file.sha256) { throw (Get-TwmnString 'check.runtimeChanged' @($path)) }
    }
    $entry=(Get-TmlnReShadeInstallContext $Directory $Root).entry
    if(!$entry){throw (Get-TwmnString 'check.gameFile' @((Join-Path $Directory $record.reshade_entry)))}
    $addonPath = Get-TwmnIniValue (Read-TwmnText (Join-Path $Directory 'ReShade.ini')) 'ADDON' 'AddonPath'
    $addonDirectory = if ($addonPath) { Resolve-TwmnPath $Directory $addonPath.Replace(',,',',') } else { $Directory }
    $addon = Join-Path $addonDirectory 'Twinmeleon.addon64'
    $expected = @($manifest.files | Where-Object { $_.path -eq 'addons/Twinmeleon.addon64' })[0].sha256
    if (![IO.File]::Exists($addon) -or (Get-FileHash -LiteralPath $addon).Hash -ine $expected) { throw (Get-TwmnString 'check.addon' @($addon)) }
    [pscustomobject]@{ result = 'installed-files-verified'; directory = $Directory; runtime = $record.runtime; workspace = $actualWorkspace; version = $record.version; renderingVerified = $false }
}
