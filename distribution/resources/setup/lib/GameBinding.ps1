function Set-TwmnGameSelection($Record,[string]$Runtime,[string]$Workspace,[switch]$Development,[switch]$ResetRuntimeOverride) {
    $path=Join-Path $Record.directory 'Twinmeleon.ini'
    $text=Get-TwmnTextOrEmpty $path
    if(!$text){$text="[Session]`nformat=1`nlaneA=`nlaneB=`nngxReplayA=auto`nngxReplayB=auto`nstartupEntryA=`nstartupEntryB=`nsynchronousStartup=0`n"}
    $text=Set-TwmnIniValue $text 'Session' 'workspace' '' -Delete
    foreach($key in @('runtime','settings','version')){$text=Set-TwmnIniValue $text 'Installation' $key '' -Delete}
    $text=Set-TwmnIniValue $text 'Installation' 'format' '1'
    if($Development){$text=Set-TwmnIniValue $text 'Installation' 'runtimeOverride' $Runtime}
    elseif($ResetRuntimeOverride){$text=Set-TwmnIniValue $text 'Installation' 'runtimeOverride' '' -Delete}
    Install-TwmnText $Record $text 'Twinmeleon.ini' 'twmn'
    $Record.runtime=$Runtime;$Record.workspace=$Workspace
    $Record.version=(Read-TwmnJson (Join-Path $Runtime 'package.json')).version
    $Record.state='installed';$Record.updated_at=[DateTimeOffset]::Now.ToString('yyyy-MM-dd HH:mm zzz')
    Save-TwmnRecord $Record
}
function Update-TwmnRegisteredGames([string]$Root,[string]$SelectedGame,[string]$Runtime,[switch]$RuntimeChanged) {
    $workspace=Get-TwmnWorkspace $Root
    foreach($record in @(Get-TwmnRecords $Root | Where-Object {$_.state -eq 'installed' -and $_.directory -ine $SelectedGame})){
        if(!(Test-TmlnGameConnection $record $Root)){
            Write-TwmnAudit 'update-game' 'skipped' $record.directory '' '' 'The recorded connection is no longer present.'
            continue
        }
        $session=Get-TwmnTextOrEmpty (Join-Path $record.directory 'Twinmeleon.ini')
        if(Get-TwmnIniValue $session 'Installation' 'runtimeOverride'){continue}
        if(!$RuntimeChanged -and $record.runtime -ieq $Runtime -and !(Get-TwmnIniValue $session 'Session' 'workspace')){continue}
        try{$context=Get-TmlnReShadeInstallContext $record.directory $Root}
        catch [IO.InvalidDataException]{
            Write-TwmnAudit 'update-game' 'warning' $record.directory '' '' $_.Exception.ToString()
            Write-Warning (Get-TwmnString 'install.otherGame' @($record.directory))
            continue
        }
        $ini=Join-Path $record.directory 'ReShade.ini';$text=Get-TwmnTextOrEmpty $ini
        $addon=Get-TwmnIniValue $text 'ADDON' 'AddonPath'
        $addonDirectory=if($addon){Resolve-TwmnPath $record.directory $addon.Replace(',,',',')}else{$record.directory}
        if(!$session -or $context.entry -ine $record.reshade_entry -or $context.changedEntry -or
            (!(Test-TwmnWithin $record.directory $addonDirectory) -and $addonDirectory -ine (Join-Path $record.runtime 'addons'))){
            Write-TwmnAudit 'update-game' 'warning' $record.directory '' '' 'The connection was changed outside Setup; repair this game separately.'
            Write-Warning (Get-TwmnString 'install.otherGame' @($record.directory))
            continue
        }
        Assert-TwmnIdle $record.directory
        $oldRuntime=$record.runtime
        Install-TmlnReShade $record $Runtime
        if(Test-TwmnWithin $record.directory $addonDirectory){
            $relative=(Join-Path $addonDirectory 'Twinmeleon.addon64').Substring($record.directory.Length).TrimStart('\')
            Install-TwmnFile $record (Join-Path $Runtime 'addons\Twinmeleon.addon64') $relative 'twmn'
        }
        if($addon -and $oldRuntime -and (Resolve-TwmnPath $record.directory $addon.Replace(',,',',')) -ieq (Join-Path $oldRuntime 'addons')){
            Set-TwmnRecordedIni $record 'ADDON' 'AddonPath' (Join-Path $Runtime 'addons')
        }
        $paths=@(Get-TwmnSearchPaths (Get-TwmnIniValue (Get-TwmnTextOrEmpty $ini) 'GENERAL' 'EffectSearchPaths'))
        if($oldRuntime){$paths=@($paths | Where-Object {$_ -ine (Join-Path $oldRuntime 'ngx-probe')})}
        Set-TwmnRecordedIni $record 'GENERAL' 'EffectSearchPaths' (Add-TwmnSearchPath (Join-TwmnSearchPaths $paths) (Join-Path $Runtime 'ngx-probe')) 'append'
        Set-TwmnGameSelection $record $Runtime $workspace
        [void](Test-TwmnInstallation $record.directory $Root)
    }
}
