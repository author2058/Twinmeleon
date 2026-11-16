param(
    [ValidateSet('Setup','Install','Update','Check','Clean','CopyPlugin','Logs','Uninstall','ManageObs','InstallObs','UninstallObs')][string]$Action='Setup',
    [string]$Target='', [string]$Workspace='', [string]$Root='', [string]$ScriptRoot=(Join-Path $PSScriptRoot '..\..'),
    [string]$Environment='', [switch]$AllowOverwrite, [switch]$RemoveTwmn,
    [switch]$DeleteWorkspace, [switch]$NonInteractive, [switch]$LibraryOnly,
    [string]$Language='auto', [switch]$ShowExitPrompt, [switch]$Development, [switch]$UsePackageRuntime, [switch]$AcknowledgeAntiCheatRisk,
    [string]$ObsDirectory='', [switch]$PortableObs,
    [ValidateSet('auto','reuse','replace')][string]$ReShadeMode='auto'
)
Set-StrictMode -Version Latest
$ErrorActionPreference='Stop'
if($PSVersionTable.PSEdition -eq 'Desktop'){
    # A BAT/COM launch from PS7 can inherit its module path even after package
    # identity is removed. Use this interpreter's standard modules explicitly;
    # no profile, global environment or machine execution policy is changed.
    foreach($module in @('Microsoft.PowerShell.Utility','Microsoft.PowerShell.Management','CimCmdlets')){
        Import-Module ([IO.Path]::Combine($PSHOME,'Modules',$module,($module+'.psd1'))) -ErrorAction Stop
    }
}
$script:SetupRoot=[IO.Path]::GetFullPath($ScriptRoot)
$encoding=[Text.UTF8Encoding]::new($false,$true)
[Console]::OutputEncoding=$encoding; $OutputEncoding=$encoding
foreach($module in @('Localization.ps1','Audit.ps1','BuildIdentity.ps1','Files.ps1','Ini.ps1','Paths.ps1','Runtime.ps1','Install.ps1','GameBinding.ps1','Clean.ps1','PluginText.ps1','PluginCopy.ps1','PluginCleanup.ps1','TargetRanking.ps1','TargetDiscovery.ps1','GameLibraries.ps1','Interaction.ps1','GameLibraryPicker.ps1','ObsSpout.ps1')) {
    # Windows PowerShell 5.1 treats BOM-less source as ANSI. Decode every module
    # explicitly, so the shipped UTF-8 scripts work without changing the system.
    . ([scriptblock]::Create([IO.File]::ReadAllText((Join-Path $script:SetupRoot ('resources\setup\lib\'+$module)),$encoding)))
}
Initialize-TwmnLanguage (Join-Path $script:SetupRoot 'resources\locales') $Language
function Get-TwmnInstallSource([string]$Directory,[string]$PublicRoot,[switch]$UsePackageRuntime) {
    if(Test-Path -LiteralPath (Join-Path $script:SetupRoot 'package.json')){return $script:SetupRoot}
    $runtime=if($UsePackageRuntime){Join-Path $PublicRoot 'Runtime\current'}else{Get-TwmnEffectiveRuntime $Directory $PublicRoot}
    if(![IO.File]::Exists((Join-Path $runtime 'package.json'))){throw (Get-TwmnString 'source.missing')}
    $runtime
}
function Read-TwmnManagementRequest([hashtable]$Initial) {
$request=$Initial.Clone()
$interactive=!$request.NonInteractive
if($request.Action -eq 'Setup'){
    if(!$interactive){throw (Get-TwmnString 'operation.required')}
    if($request.Target){Set-TwmnNavigationDetails @((Get-TwmnString 'target.label'),(Get-TwmnDirectory $request.Target -AllowMissing))}
    $choice=Select-TwmnChoice @((Get-TwmnString 'menu.install'),(Get-TwmnString 'menu.fullClean'),(Get-TwmnString 'menu.copyPlugin'),(Get-TwmnString 'menu.logs'),(Get-TwmnString 'menu.uninstall'),(Get-TwmnString 'menu.obsSpout')) -Descriptions @(
        (Get-TwmnString 'choice.install'),(Get-TwmnString 'clean.describeFull'),(Get-TwmnString 'choice.copyPlugin'),(Get-TwmnString 'choice.logs'),(Get-TwmnString 'choice.uninstall'),(Get-TwmnString 'choice.obsSpout'))
    if($choice -lt 0){return $null}
    $request.Action=@('Install','Clean','CopyPlugin','Logs','Uninstall','ManageObs')[$choice]
}
if($request.Action -eq 'ManageObs'){
    if(!$interactive){throw (Get-TwmnString 'operation.required')}
    Set-TwmnNavigationDetails @()
    $choice=Select-TwmnChoice @((Get-TwmnString 'obsSpout.install'),(Get-TwmnString 'obsSpout.uninstall'),(Get-TwmnString 'target.back')) -Descriptions @((Get-TwmnString 'choice.obsInstall'),(Get-TwmnString 'choice.obsRemove'),(Get-TwmnString 'choice.back'))
    if($choice -lt 0 -or $choice -eq 2){return $null}
    $request.Action=@('InstallObs','UninstallObs')[$choice]
}
if($request.Action -in @('Install','Check','Clean','CopyPlugin')){
    if(!$request.Target){
        if(!$interactive){throw (Get-TwmnString 'target.required')}
        Set-TwmnNavigationDetails @((Get-TwmnString 'target.label'))
        $updateOnly=$false
        $targetOptions=@{AllowRunning=($request.Action -eq 'Install')}
        if($request.Action -eq 'Install'){$targetOptions.UpdateOnly=[ref]$updateOnly}
        $request.Target=Select-TwmnTarget @targetOptions
        if($updateOnly){$request.Action='Update';Set-TwmnNavigationDetails @();return $request}
        if(!$request.Target){return $null}
    }else{Add-TwmnNavigationLabel (Get-TwmnDirectory $request.Target -AllowMissing:($request.Action -eq 'Clean'))}
    $original=Get-TwmnDirectory $request.Target -AllowMissing:($request.Action -eq 'Clean')
    if($request.Action -eq 'Install'){
        $request.Target=Select-TwmnInstallDirectory $request.Target $request.Root -NonInteractive:$request.NonInteractive
        if(!$request.Target){return $null}
        if($interactive -and !(Confirm-TwmnGameClosed $request.Target)){return $null}
    }else{
        $request.Target=Select-TwmnRegisteredDirectory $original $request.Root -NonInteractive:$request.NonInteractive
        if(!$request.Target){return $null}
    }
    if($request.Target -ine $original){Add-TwmnNavigationLabel $request.Target}
    Set-TwmnNavigationDetails @((Get-TwmnString 'target.label'),$request.Target)
}
switch($request.Action){
    {$_ -in @('InstallObs','UninstallObs')} {
        $bundle=Get-TwmnObsSpoutBundle $script:SetupRoot
        $description=if($request.Action -eq 'InstallObs'){Get-TwmnString 'obsSpout.requirements' @($bundle.manifest.version,$bundle.manifest.minimumObsVersion)}else{Get-TwmnString 'obsSpout.removeDescription'}
        if($interactive){
            Set-TwmnNavigationDetails @($description)
            $mode=Select-TwmnChoice @((Get-TwmnString 'obsSpout.installed'),(Get-TwmnString 'obsSpout.portable')) -Descriptions @((Get-TwmnString 'choice.obsInstalled'),(Get-TwmnString 'choice.obsPortable'))
            if($mode -lt 0){return $null}
            $request.PortableObs=$mode -eq 1
            if($request.PortableObs -and !$request.ObsDirectory){
                $request.ObsDirectory=Select-TwmnFolder (Get-TwmnString 'obsSpout.folder')
                if(!$request.ObsDirectory){return $null}
            }
        }
        if($request.Action -eq 'UninstallObs' -and $interactive){
            $target=Get-TwmnObsPluginDirectory $request.ObsDirectory -Portable:$request.PortableObs
            Set-TwmnNavigationDetails @($description,$target)
            if((Select-TwmnChoice @((Get-TwmnString 'obsSpout.confirmRemove'),(Get-TwmnString 'common.cancel')) -Descriptions @((Get-TwmnString 'choice.obsRemove'),(Get-TwmnString 'choice.cancel'))) -ne 0){return $null}
        }
    }
    Install {
        if(!$request.ContainsKey('UsePackageRuntime')){$request.UsePackageRuntime=$false}
        $override=Get-TwmnIniValue (Get-TwmnTextOrEmpty (Join-Path $request.Target 'Twinmeleon.ini')) 'Installation' 'runtimeOverride'
        if($interactive -and $override -and !$request.Development -and !$request.UsePackageRuntime){
            Set-TwmnNavigationDetails @((Get-TwmnString 'target.label'),$request.Target,$override)
            $choice=Select-TwmnChoice @((Get-TwmnString 'install.keepRuntime'),(Get-TwmnString 'install.usePackageRuntime')) -Descriptions @((Get-TwmnString 'choice.keepRuntime'),(Get-TwmnString 'choice.usePackageRuntime'))
            if($choice -lt 0){return $null}
            $request.UsePackageRuntime=$choice -eq 1
        }
        $context=Get-TmlnReShadeInstallContext $request.Target $request.Root -ForInstallation
        if(!$request.ContainsKey('ReShadeMode')){$request.ReShadeMode='auto'}
        if($interactive -and $request.ReShadeMode -eq 'auto' -and $context.canReuse) {
            $entry=$context.entry
            Set-TwmnNavigationDetails @((Get-TwmnString 'target.label'),$request.Target,(Get-TwmnString 'install.existingReShade' @((Join-Path $request.Target $entry))))
            $descriptions=@((Get-TwmnString 'choice.reuseReShade'),(Get-TwmnString 'choice.replaceReShade'))
            if($context.active){$other=if($context.mode -eq 'reuse'){1}else{0};$descriptions[$other]+=' '+(Get-TwmnString 'install.switchReShade')}
            $choice=Select-TwmnChoice @((Get-TwmnString 'install.reuseReShade'),(Get-TwmnString 'install.replaceReShade')) -Selected $(if($context.mode -eq 'reuse' -or !$context.active){0}else{1}) -Descriptions $descriptions
            if($choice -lt 0){return $null}
            $request.ReShadeMode=@('reuse','replace')[$choice]
        }
        $needsWorkspaceConfiguration=!(Get-TwmnIniValue (Get-TwmnTextOrEmpty (Join-Path $request.Root 'Settings.ini')) 'General' 'workspace')
        if($interactive){$request.Workspace=Select-TwmnInstallWorkspace $request.Root $request.Workspace;if(!$request.Workspace){return $null}}
        if($needsWorkspaceConfiguration){
            if($interactive){
                Set-TwmnNavigationDetails @((Get-TwmnString 'install.antiCheatRisk'))
                if((Select-TwmnChoice @((Get-TwmnString 'install.rereadRisk'),(Get-TwmnString 'install.acknowledgeRisk'),(Get-TwmnString 'common.cancel')) -StayOn 0 -Descriptions @((Get-TwmnString 'choice.rereadRisk'),(Get-TwmnString 'choice.acknowledgeRisk'),(Get-TwmnString 'choice.cancel'))) -ne 1){return $null}
            }elseif(!$request.ContainsKey('AcknowledgeAntiCheatRisk') -or !$request.AcknowledgeAntiCheatRisk){throw (Get-TwmnString 'install.riskAcknowledgementRequired')}
        }
    }
    Clean {
        if($interactive){
            Set-TwmnNavigationDetails @($request.Target,(Get-TwmnString 'clean.describeFull'))
            if((Select-TwmnChoice @((Get-TwmnString 'clean.confirm'),(Get-TwmnString 'common.cancel')) -Descriptions @((Get-TwmnString 'clean.describeFull'),(Get-TwmnString 'choice.cancel'))) -ne 0){return $null}
        }
    }
    CopyPlugin {
        Show-TmlnProcessing 'operation.readPlugins'
        $catalog=Get-TwmnPluginCatalog $request.Target $request.Root
        if(!$request.Environment){
            if(!$interactive){throw (Get-TwmnString 'plugin.required')}
            $request.Environment=Select-TwmnPluginEnvironment $catalog
            if(!$request.Environment){return $null}
        }
        $selected=@($catalog.entries | Where-Object {$_.id -ceq $request.Environment})
        if($selected.Count -ne 1){throw (Get-TwmnString 'plugin.notFound' @($request.Environment))}
        $request.CopyPlan=New-TwmnPluginCopyPlan $request.Target $request.Root $selected[0]
        $context=Get-TmlnPluginCopyContext $request.CopyPlan $request.Root
        if($interactive -and $context.active){
            $required=$context.conflicts.Count -gt 0
            $options=if($required){@((Get-TwmnString 'plugin.removeTwmn'),(Get-TwmnString 'common.cancel'))}else{@((Get-TwmnString 'plugin.removeRecommended'),(Get-TwmnString 'plugin.keepTwmn'))}
            $descriptions=if($required){@((Get-TwmnString 'choice.copyRequired'),(Get-TwmnString 'choice.cancel'))}else{@((Get-TwmnString 'choice.copyRemove'),(Get-TwmnString 'choice.copyKeep'))}
            $choice=Select-TwmnChoice $options -Descriptions $descriptions
            if($choice -lt 0){return $null}
            if($required -and $choice -eq 1){return $null}
            $request.RemoveTwmn=$choice -eq 0
        }
        if(!$context.active){$request.RemoveTwmn=$false}
        if($interactive){
            $plan=$request.CopyPlan
            $changes=@(if($request.RemoveTwmn){Get-TmlnPluginChanges $plan $context.record}else{$context.changes})
            $lines=@((Get-TwmnString 'plugin.selected' @($plan.label)),(Get-TwmnString 'plugin.copyCount' @($changes.Count)))
            $conflicts=@($changes | Where-Object {$_.existed})
            if($conflicts.Count){$lines+=Get-TwmnString 'plugin.overwriteList';$lines+=@($conflicts|ForEach-Object {'  '+$_.target})}
            $lines+=@($plan.files|Where-Object {$_.warning}|ForEach-Object {Get-TwmnString 'plugin.warning' @($_.relative,$_.warning)})
            Set-TwmnNavigationDetails $lines
            $confirm=Get-TwmnString $(if($conflicts.Count){'plugin.confirmOverwrite'}else{'plugin.confirm'})
            if((Select-TwmnChoice @($confirm,(Get-TwmnString 'common.cancel')) -Descriptions @((Get-TwmnString 'choice.copyConfirm'),(Get-TwmnString 'choice.cancel'))) -ne 0){return $null}
            $request.AllowOverwrite=$true
        }
    }
    Uninstall {
        if($interactive){
            Set-TwmnNavigationDetails @((Get-TwmnString 'uninstall.describe'))
            $choice=Select-TwmnChoice @((Get-TwmnString 'uninstall.keep'),(Get-TwmnString 'uninstall.delete')) -Descriptions @((Get-TwmnString 'choice.uninstallKeep'),(Get-TwmnString 'choice.uninstallDelete'))
            if($choice -lt 0){return $null}
            $request.DeleteWorkspace=$choice -eq 1
            $workspace=(Get-TmlnUninstallSettings $request.Root -DeleteWorkspace:$request.DeleteWorkspace).workspace
            Set-TwmnNavigationDetails @($(if($request.DeleteWorkspace){Get-TwmnString 'uninstall.warning'}else{Get-TwmnString 'uninstall.describe'}),(Get-TwmnString 'workspace.label'),$workspace)
            if((Select-TwmnChoice @((Get-TwmnString 'uninstall.confirm'),(Get-TwmnString 'common.cancel')) -Descriptions @((Get-TwmnString $(if($request.DeleteWorkspace){'choice.uninstallDelete'}else{'choice.uninstallKeep'})),(Get-TwmnString 'choice.cancel'))) -ne 0){return $null}
        }
    }
}
$request
}
function Invoke-TwmnManagementOperation([hashtable]$Request) {
Show-TmlnProcessing
switch($Request.Action){
    {$_ -in @('InstallObs','UninstallObs')} {
        $result=if($Request.Action -eq 'InstallObs'){Install-TwmnObsSpout $script:SetupRoot $Request.Root $Request.ObsDirectory -Portable:$Request.PortableObs}else{Uninstall-TwmnObsSpout $script:SetupRoot $Request.Root $Request.ObsDirectory -Portable:$Request.PortableObs}
        if($result.PSObject.Properties['cancelled'] -and $result.cancelled){Write-Host (Get-TwmnString 'obsSpout.cancelled');return}
        $key=if($Request.Action -eq 'InstallObs'){if($result.changedFiles){'obsSpout.complete'}else{'obsSpout.current'}}else{if($result.changedFiles){'obsSpout.removed'}else{'obsSpout.absent'}}
        Write-Host (Get-TwmnString $key @($result.directory))
    }
    Install {
        $source=Get-TwmnInstallSource $Request.Target $Request.Root -UsePackageRuntime:$Request.UsePackageRuntime
        $result=Connect-Twmn $Request.Target $source $Request.Root $Request.Workspace -NonInteractive:$Request.NonInteractive -Development:$Request.Development -ReShadeMode $Request.ReShadeMode -UsePackageRuntime:$Request.UsePackageRuntime
        $shortcut=Get-TwmnPanelShortcut (Join-Path $Request.Root 'Settings.ini') $result.runtime $result.directory
        if($shortcut){Write-Host (Get-TwmnString 'install.complete' @($shortcut))}
        else{Write-Host (Get-TwmnString 'install.completeNoKey')}
    }
    Update {
        $source=Get-TwmnInstallSource '' $Request.Root -UsePackageRuntime
        [void](Update-TmlnInstallation $source $Request.Root)
        Write-Host (Get-TwmnString 'update.complete')
    }
    Check {[void](Test-TwmnInstallation $Request.Target $Request.Root);Write-Host (Get-TwmnString 'check.complete')}
    CopyPlugin {
        $result=Copy-TwmnPluginToGame $Request.CopyPlan $Request.Root -AllowOverwrite:$Request.AllowOverwrite -RemoveTwmn:$Request.RemoveTwmn
        Write-Host (Get-TwmnString 'plugin.copied' @($result.configurationFiles))
        if($result.removedTwinmeleon){Write-Host (Get-TwmnString 'plugin.removedTwmn')}
        Write-Host (Get-TwmnString 'plugin.start')
    }
    Clean {
        $result=Disconnect-Twmn $Request.Target $Request.Root
        if($result.result -eq 'already-removed'){Write-Host (Get-TwmnString 'clean.already')}
        elseif($result.result -ne 'removed-incomplete'){Write-Host (Get-TwmnString 'clean.complete')}
    }
    Logs {[void](Clear-TwmnLogs $Request.Root);Write-Host (Get-TwmnString 'logs.complete')}
    Uninstall {
        $result=Uninstall-Twmn $Request.Root -DeleteWorkspace:$Request.DeleteWorkspace
        if($result.sharedRuntimePreserved){Write-Host (Get-TwmnString 'uninstall.partial')}
        else{Write-Host (Get-TwmnString $(if($Request.DeleteWorkspace){'uninstall.deleted'}else{'uninstall.kept'}))}
    }
}
}
function Invoke-TwmnManagement {
    if(!$Root){$Root=Join-Path ([Environment]::GetFolderPath('LocalApplicationData')) 'Twinmeleon'}
    $initial=@{Action=$Action;Target=$Target;Root=[IO.Path]::GetFullPath($Root);Workspace=$Workspace;Environment=$Environment;AllowOverwrite=[bool]$AllowOverwrite;RemoveTwmn=[bool]$RemoveTwmn;DeleteWorkspace=[bool]$DeleteWorkspace;NonInteractive=[bool]$NonInteractive;Development=[bool]$Development;ObsDirectory=$ObsDirectory;PortableObs=[bool]$PortableObs;ReShadeMode=$ReShadeMode;UsePackageRuntime=[bool]$UsePackageRuntime;AcknowledgeAntiCheatRisk=[bool]$AcknowledgeAntiCheatRisk}
    if($NonInteractive -or $Action -ne 'Setup'){
        if(!$NonInteractive){Write-TwmnHeader}
        $request=Read-TwmnManagementRequest $initial
        if($request){Invoke-TwmnManagementOperation $request}else{Write-Host (Get-TwmnString 'common.cancelled')}
        return
    }
    Start-TwmnNavigation
    try{
        while($true){
            Reset-TwmnNavigationPass
            $script:TwmnAudit=$null
            try{
                # Only selections and read-only plans replay on Back. Mutation
                # functions run once, after the final confirmed request.
                $request=Read-TwmnManagementRequest $initial
                if(!$request){
                    if(Move-TwmnNavigationBack ($script:TwmnNavigation.position-1)){continue}
                    return
                }
                Set-TwmnNavigationDetails @()
                Invoke-TwmnManagementOperation $request
            }catch{
                $failure=$_
                if($failure.Exception.Data.Contains('TwinmeleonNavigationBack')){
                    if(Move-TwmnNavigationBack ([int]$failure.Exception.Data['TwinmeleonNavigationBack'])){continue}
                    return
                }
                # This is the interactive presentation boundary, not a retry.
                # Preserve the complete failure in the operation log.
                Set-TwmnNavigationDetails @();Show-TwmnNavigationPage
                try{
                    Initialize-TwmnAudit $initial.Root
                    $detail=[ordered]@{exception=$failure.Exception.ToString();type=$failure.Exception.GetType().FullName;stack=$failure.ScriptStackTrace;errorId=$failure.FullyQualifiedErrorId}|ConvertTo-Json -Compress
                    Write-TwmnAudit 'operation' 'failed' $initial.Root '' '' $detail
                }catch{$failure.Exception.Data['operationLogFailure']=$_.Exception.ToString()}
                Write-Host (Get-TwmnString 'operation.failed' @($failure.Exception.Message))
                if($failure.Exception.Data.Contains('TwinmeleonPreviousReShadeRestored')){Write-Host (Get-TwmnString 'install.switchFailed')}
                if($failure.Exception.Data.Contains('operationLogFailure')){Write-Host $failure.Exception.Data['operationLogFailure']}
            }
            if($script:TwmnAudit){Write-Host (Get-TwmnString 'audit.path' @($script:TwmnAudit.path))}
            if(!(Wait-TwmnNavigationResult)){return}
            $script:TwmnNavigation.records.Clear();$script:TwmnNavigation.defaults.Clear()
        }
    }finally{Stop-TwmnNavigation}
}
if($LibraryOnly){return}
try { Invoke-TwmnManagement } finally {
    if($Action -ne 'Setup'){
        if($script:TwmnAudit){Write-Host (Get-TwmnString 'audit.path' @($script:TwmnAudit.path))}
        if($ShowExitPrompt){Write-Host (Get-TwmnString 'common.exit')}
    }
}
