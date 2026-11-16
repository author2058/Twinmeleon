function Get-TwmnObsSpoutBundle([string]$Package) {
    $directory=Join-Path $Package 'resources\components\obs-spout2'
    $manifest=Read-TwmnJson (Join-Path $directory 'component.json')
    if($manifest.format -ne 1 -or $manifest.version -notmatch '^\d+\.\d+\.\d+$') {throw (Get-TwmnString 'obsSpout.invalid')}
    foreach($role in @('portable','source','license')) {
        $roleFiles=@($manifest.files | Where-Object {$_.role -ceq $role})
        if($roleFiles.Count -ne 1){throw (Get-TwmnString 'obsSpout.invalid')}
    }
    foreach($file in $manifest.files) {
        if($file.file -cnotmatch '^[a-zA-Z0-9][a-zA-Z0-9._-]*$' -or $file.sha256 -cnotmatch '^[a-f0-9]{64}$'){throw (Get-TwmnString 'obsSpout.invalid')}
        $path=Join-Path $directory $file.file
        if(![IO.File]::Exists($path)){throw (Get-TwmnString 'obsSpout.missing' @($path))}
        if((Get-FileHash -LiteralPath $path).Hash -ine $file.sha256){throw (Get-TwmnString 'package.changed' @($path))}
    }
    [pscustomobject]@{directory=$directory;manifest=$manifest}
}
function Get-TwmnRegisteredObsDirectory {
    $base=[Microsoft.Win32.RegistryKey]::OpenBaseKey([Microsoft.Win32.RegistryHive]::LocalMachine,[Microsoft.Win32.RegistryView]::Registry64)
    try {
        $key=$base.OpenSubKey('SOFTWARE\OBS Studio')
        if(!$key){return ''}
        try{[string]$key.GetValue('')}finally{$key.Dispose()}
    }finally{$base.Dispose()}
}
function Assert-TwmnObsVersion([version]$Version,[version]$Minimum) {
    if($Version -lt $Minimum){throw (Get-TwmnString 'obsSpout.version' @($Version,$Minimum))}
}
function Get-TwmnObsInstallation([string]$Directory,[version]$Minimum) {
    if(!$Directory){throw (Get-TwmnString 'obsSpout.notFound')}
    $directory=[IO.Path]::GetFullPath($Directory)
    $exe=Join-Path $directory 'bin\64bit\obs64.exe'
    if(![IO.File]::Exists($exe)){throw (Get-TwmnString 'obsSpout.exe' @($exe))}
    if((Get-TwmnPe $exe).Machine -ne 0x8664){throw (Get-TwmnString 'obsSpout.x64' @($exe))}
    $info=[Diagnostics.FileVersionInfo]::GetVersionInfo($exe)
    $version=[version]::new($info.FileMajorPart,$info.FileMinorPart,$info.FileBuildPart)
    Assert-TwmnObsVersion $version $Minimum
    [pscustomobject]@{directory=$directory;exe=$exe;version=$version}
}
function Assert-TwmnObsIdle([string]$Exe='') {
    Start-Sleep -Milliseconds 500
    $processes=@(Get-CimInstance Win32_Process -Filter "Name='obs64.exe'" | Where-Object {$_.ExecutablePath -and (!$Exe -or $_.ExecutablePath -ieq $Exe)})
    Start-Sleep -Milliseconds 500
    if($processes.Count){throw (Get-TwmnString 'obsSpout.running' @(($processes.ExecutablePath -join ', '),($processes.ProcessId -join ', ')))}
}
function Get-TwmnObsPluginDirectory([string]$Directory,[switch]$Portable) {
    if($Portable){return Join-Path $Directory 'plugins\win-spout'}
    Join-Path ([Environment]::GetFolderPath([Environment+SpecialFolder]::CommonApplicationData)) 'obs-studio\plugins\win-spout'
}
function Save-TwmnObsOriginal($Changes,[string]$Path,[string]$Relative,[string]$OriginalHash='') {
    $exists=[IO.File]::Exists($Path);$backup=''
    if($exists){
        if(!$OriginalHash){$OriginalHash=(Get-FileHash -LiteralPath $Path).Hash}
        $backup=Join-Path $script:TwmnAudit.directory ('original\'+$Relative);Copy-TwmnFile $Path $backup
    }
    $Changes.Add([pscustomobject]@{path=$Path;existed=$exists;backup=$backup;hash=$OriginalHash})
}
function Restore-TwmnObsFiles($Changes,$Failure) {
    for($index=$Changes.Count-1;$index -ge 0;--$index){
        $change=$Changes[$index]
        try{
            # A denied replacement/delete can leave the original intact.
            if($change.existed){
                if($change.hash -and [IO.File]::Exists($change.path) -and (Get-FileHash -LiteralPath $change.path).Hash -ieq $change.hash){continue}
                Copy-TwmnFile $change.backup $change.path
            }else{Remove-TwmnFile $change.path}
        }catch{$Failure.Exception.Data['obsRestoreFailure.'+$index]=$_.Exception.ToString()}
    }
}
function Get-TwmnObsLegacyFiles([string]$TargetRoot,[string]$ObsDirectory) {
    foreach($name in @('win-spout.dll','win-spout.pdb','Spout.dll','SpoutDX.dll','SpoutLibrary.dll')){
        [pscustomobject]@{path=(Join-Path $TargetRoot ('bin\64bit\'+$name));relative=('plugins\win-spout\bin\64bit\'+$name)}
    }
    if($ObsDirectory){[pscustomobject]@{path=(Join-Path $ObsDirectory 'obs-plugins\64bit\win-spout.dll');relative='obs-plugins\64bit\win-spout.dll'}}
}
function Install-TwmnObsFiles($Bundle,[string]$TargetRoot,[string]$ObsDirectory) {
    Assert-TwmnPlainPath $targetRoot
    $changes=[Collections.Generic.List[object]]::new()
    $asset=$Bundle.manifest.files | Where-Object role -eq 'portable'
    Add-Type -AssemblyName System.IO.Compression
    Add-Type -AssemblyName System.IO.Compression.FileSystem
    $archive=[IO.Compression.ZipFile]::OpenRead((Join-Path $Bundle.directory $asset.file))
    try {
        try {
            $seen=[Collections.Generic.HashSet[string]]::new([StringComparer]::OrdinalIgnoreCase)
            foreach($entry in $archive.Entries) {
                if(!$entry.Name -or !$entry.FullName.StartsWith('plugins/win-spout/',[StringComparison]::Ordinal) -or $entry.FullName.EndsWith('.pdb',[StringComparison]::OrdinalIgnoreCase)){continue}
                $relative=$entry.FullName.Substring('plugins/win-spout/'.Length)
                $path=[IO.Path]::GetFullPath((Join-Path $TargetRoot $relative))
                if(!(Test-TwmnWithin $targetRoot $path) -or !$seen.Add($path)){throw (Get-TwmnString 'obsSpout.archive' @($entry.FullName))}
                Assert-TwmnPlainPath $path
                $sourceStream=$entry.Open();$sha=[Security.Cryptography.SHA256]::Create()
                try{$hash=([BitConverter]::ToString($sha.ComputeHash($sourceStream))).Replace('-','')}finally{$sha.Dispose();$sourceStream.Dispose()}
                $originalHash=if([IO.File]::Exists($path)){(Get-FileHash -LiteralPath $path).Hash}else{''}
                if($originalHash -ieq $hash){continue}
                Save-TwmnObsOriginal $changes $path $entry.FullName $originalHash
                [void][IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($path))
                Publish-TwmnFile $path {
                    param($temporary)
                    $from=$entry.Open();$to=[IO.File]::Open($temporary,[IO.FileMode]::CreateNew,[IO.FileAccess]::Write,[IO.FileShare]::None)
                    try{$from.CopyTo($to)}finally{$to.Dispose();$from.Dispose()}
                } 'install-obs-plugin-file' (Join-Path $Bundle.directory $asset.file)
            }
            if(!$seen.Contains((Join-Path $targetRoot 'win-spout.dll'))){throw (Get-TwmnString 'obsSpout.invalid')}
            # Retire only this plugin's known old entry points. Shared DLLs next
            # to unrelated OBS plugins are not owned by this installation.
            foreach($entry in @(Get-TwmnObsLegacyFiles $TargetRoot $ObsDirectory)){
                if([IO.File]::Exists($entry.path)){Save-TwmnObsOriginal $changes $entry.path $entry.relative;Remove-TwmnFile $entry.path}
            }
        } catch {
            $original=$_
            Restore-TwmnObsFiles $changes $original
            throw $original
        }
    }finally{$archive.Dispose()}
    [pscustomobject]@{directory=$targetRoot;changedFiles=$changes.Count;cancelled=$false}
}
function Test-TwmnObsRegistrationPath([string]$Name,[string]$Value,[string]$TargetRoot) {
    if($Name -eq 'InstallDir'){return $Value.TrimEnd('\') -ieq $TargetRoot.TrimEnd('\')}
    $Name -eq 'UninstallString' -and $Value.Trim('"') -ieq (Join-Path $TargetRoot 'uninstall-spout2-plugin.exe')
}
function Get-TwmnObsLegacyRegistrations([string]$TargetRoot) {
    # These two keys and values come from the bundled official NSIS source.
    # A matching product name alone never grants ownership of a registration.
    foreach($view in @([Microsoft.Win32.RegistryView]::Registry64,[Microsoft.Win32.RegistryView]::Registry32)){
        $base=[Microsoft.Win32.RegistryKey]::OpenBaseKey([Microsoft.Win32.RegistryHive]::LocalMachine,$view)
        try{
            foreach($name in @('SOFTWARE\Spout 2 OBS Plugin','SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall\Spout 2 OBS Plugin')){
                $key=$base.OpenSubKey($name)
                if(!$key){continue}
                try{
                    $owned=$false;$values=@(foreach($valueName in $key.GetValueNames()){
                        $value=$key.GetValue($valueName,$null,[Microsoft.Win32.RegistryValueOptions]::DoNotExpandEnvironmentNames)
                        if(Test-TwmnObsRegistrationPath $valueName ([string]$value) $TargetRoot){$owned=$true}
                        [pscustomobject]@{name=$valueName;value=$value;kind=$key.GetValueKind($valueName)}
                    })
                    if($owned -and !$key.SubKeyCount){[pscustomobject]@{view=$view;name=$name;values=$values;removed=$false}}
                }finally{$key.Dispose()}
            }
        }finally{$base.Dispose()}
    }
}
function Remove-TwmnObsRegistration($Registration) {
    $base=[Microsoft.Win32.RegistryKey]::OpenBaseKey([Microsoft.Win32.RegistryHive]::LocalMachine,$Registration.view)
    try{Invoke-TwmnMutation 'delete-obs-registration' ('HKLM\'+$Registration.name) {$base.DeleteSubKey($Registration.name,$false);$Registration.removed=$true}}finally{$base.Dispose()}
}
function Restore-TwmnObsRegistrations($Registrations,$Failure) {
    foreach($registration in $Registrations){
        if(!$registration.removed){continue}
        try{
            $base=[Microsoft.Win32.RegistryKey]::OpenBaseKey([Microsoft.Win32.RegistryHive]::LocalMachine,$registration.view)
            try{
                Invoke-TwmnMutation 'restore-obs-registration' ('HKLM\'+$registration.name) {
                    $key=$base.CreateSubKey($registration.name)
                    try{foreach($value in $registration.values){$key.SetValue($value.name,$value.value,$value.kind)}}finally{$key.Dispose()}
                }
            }finally{$base.Dispose()}
        }catch{$Failure.Exception.Data['obsRestoreFailure.registry.'+$registration.view+'.'+$registration.name]=$_.Exception.ToString()}
    }
}
function Uninstall-TwmnObsFiles($Bundle,[string]$TargetRoot,[string]$ObsDirectory,[switch]$Portable) {
    Assert-TwmnPlainPath $TargetRoot
    $files=[Collections.Generic.Dictionary[string,string]]::new([StringComparer]::OrdinalIgnoreCase)
    $asset=$Bundle.manifest.files|Where-Object role -eq 'portable'
    Add-Type -AssemblyName System.IO.Compression
    Add-Type -AssemblyName System.IO.Compression.FileSystem
    $archive=[IO.Compression.ZipFile]::OpenRead((Join-Path $Bundle.directory $asset.file))
    try{
        foreach($entry in $archive.Entries){
            if(!$entry.Name -or !$entry.FullName.StartsWith('plugins/win-spout/',[StringComparison]::Ordinal)){continue}
            $path=[IO.Path]::GetFullPath((Join-Path $TargetRoot $entry.FullName.Substring('plugins/win-spout/'.Length)))
            if(!(Test-TwmnWithin $TargetRoot $path) -or $files.ContainsKey($path)){throw (Get-TwmnString 'obsSpout.archive' @($entry.FullName))}
            $files.Add($path,$entry.FullName)
        }
    }finally{$archive.Dispose()}
    foreach($entry in @(Get-TwmnObsLegacyFiles $TargetRoot $ObsDirectory)){$files[$entry.path]=$entry.relative}
    $files[(Join-Path $TargetRoot 'uninstall-spout2-plugin.exe')]='plugins\win-spout\uninstall-spout2-plugin.exe'
    if($ObsDirectory){$files[(Join-Path $ObsDirectory 'obs-plugins\uninstall-spout2-plugin.exe')]='obs-plugins\uninstall-spout2-plugin.exe'}
    $registrations=@(if(!$Portable){Get-TwmnObsLegacyRegistrations $TargetRoot})
    for($index=0;$index -lt $registrations.Count;$index++){Write-TwmnJson (Join-Path $script:TwmnAudit.directory ('original\registry-'+$index+'.json')) $registrations[$index]}
    $changes=[Collections.Generic.List[object]]::new()
    try{
        foreach($file in $files.GetEnumerator()){
            if([IO.File]::Exists($file.Key)){Save-TwmnObsOriginal $changes $file.Key $file.Value;Remove-TwmnFile $file.Key}
        }
        foreach($registration in $registrations){Remove-TwmnObsRegistration $registration}
        # Remove only emptied plugin directories; unknown files stay in place.
        $directories=[Collections.Generic.HashSet[string]]::new([StringComparer]::OrdinalIgnoreCase)
        foreach($file in $files.Keys){$parent=[IO.Path]::GetDirectoryName($file);while($parent -and (($parent -ieq $TargetRoot) -or (Test-TwmnWithin $TargetRoot $parent))){[void]$directories.Add($parent);$parent=[IO.Path]::GetDirectoryName($parent)}}
        foreach($directory in @($directories|Sort-Object Length -Descending)){
            if([IO.Directory]::Exists($directory) -and ![IO.Directory]::GetFileSystemEntries($directory).Count){Remove-TwmnDirectory $directory}
        }
    }catch{
        $original=$_;Restore-TwmnObsRegistrations $registrations $original;Restore-TwmnObsFiles $changes $original;throw $original
    }
    [pscustomobject]@{directory=$TargetRoot;changedFiles=($changes.Count+@($registrations|Where-Object removed).Count);cancelled=$false}
}
function Test-TwmnObsAdministrator {
    $identity=[Security.Principal.WindowsIdentity]::GetCurrent()
    try{([Security.Principal.WindowsPrincipal]::new($identity)).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)}finally{$identity.Dispose()}
}
function Get-TwmnObsOperationTarget($Bundle,[string]$Operation,[string]$ObsDirectory,[switch]$Portable) {
    if(!$Portable){$ObsDirectory=Get-TwmnRegisteredObsDirectory}
    if($Operation -eq 'install'){
        $obs=Get-TwmnObsInstallation $ObsDirectory ([version]$Bundle.manifest.minimumObsVersion)
    }else{
        # Removing leftovers must also work after OBS itself was uninstalled.
        if($Portable -and !$ObsDirectory){throw (Get-TwmnString 'obsSpout.notFound')}
        if($ObsDirectory){$ObsDirectory=[IO.Path]::GetFullPath($ObsDirectory);Assert-TwmnPlainPath $ObsDirectory}
        $obs=[pscustomobject]@{directory=$ObsDirectory;exe=$(if($ObsDirectory){Join-Path $ObsDirectory 'bin\64bit\obs64.exe'}else{''})}
    }
    Assert-TwmnObsIdle $(if($Portable){$obs.exe}else{''})
    $obs
}
function Invoke-TwmnObsFiles($Bundle,[string]$Operation,$Obs,[switch]$Portable) {
    $target=Get-TwmnObsPluginDirectory $Obs.directory -Portable:$Portable
    if($Operation -eq 'uninstall'){Uninstall-TwmnObsFiles $Bundle $target $Obs.directory -Portable:$Portable}
    else{Install-TwmnObsFiles $Bundle $target $Obs.directory}
}
function Get-TwmnObsElevationScript($Job) {
    $data=[Convert]::ToBase64String($script:TwmnUtf8.GetBytes(($Job|ConvertTo-Json -Compress)))
    @'
$ErrorActionPreference='Stop'
$utf8=[Text.UTF8Encoding]::new($false,$true)
$job=$utf8.GetString([Convert]::FromBase64String('__JOB__'))|ConvertFrom-Json
$exitCode=1
try {
    $source=[IO.File]::ReadAllText((Join-Path $job.scriptRoot 'resources/setup/Manage.ps1'),$utf8)
    . ([scriptblock]::Create($source)) -ScriptRoot $job.scriptRoot -LibraryOnly -Language $job.language
    if(!(Test-TwmnObsAdministrator)){throw 'OBS plugin worker requires administrator permission.'}
    $script:TwmnAudit=[pscustomobject]@{root=$job.auditRoot;directory=$job.auditDirectory;path=$job.auditPath}
    $bundle=Get-TwmnObsSpoutBundle $job.package
    $obs=Get-TwmnObsOperationTarget $bundle $job.operation $job.obsDirectory -Portable:$job.portable
    $result=Invoke-TwmnObsFiles $bundle $job.operation $obs -Portable:$job.portable
    $reply=[ordered]@{status='completed';pid=$PID;administrator=$true;result=$result}
    $exitCode=0
}catch {
    $reply=[ordered]@{status='failed';pid=$PID;message=$_.Exception.Message;exceptionType=$_.Exception.GetType().FullName;exception=$_.Exception.ToString();scriptStackTrace=$_.ScriptStackTrace;errorId=$_.FullyQualifiedErrorId}
}
[IO.File]::WriteAllText($job.resultPath,($reply|ConvertTo-Json -Depth 8),$utf8)
exit $exitCode
'@.Replace('__JOB__',$data)
}
function Start-TwmnObsElevation([string]$Script) {
    $encoded=[Convert]::ToBase64String([Text.Encoding]::Unicode.GetBytes($Script))
    $exe=Join-Path ([Environment]::GetFolderPath('System')) 'WindowsPowerShell\v1.0\powershell.exe'
    Start-Sleep -Milliseconds 500
    try{$process=Start-Process -FilePath $exe -ArgumentList ('-NoProfile -STA -ExecutionPolicy Bypass -EncodedCommand '+$encoded) -Verb RunAs -WindowStyle Hidden -Wait -PassThru}
    finally{Start-Sleep -Milliseconds 500}
    $process.ExitCode
}
function Invoke-TwmnObsElevation([string]$Package,$Obs,[switch]$Portable,[string]$Operation='install') {
    # Precreate IPC files as the ordinary user. The worker never runs the main
    # management action or acquires its parent's installation mutex.
    $resultPath=Join-Path $script:TwmnAudit.directory 'obs-elevation-result.json'
    $auditPath=Join-Path $script:TwmnAudit.directory 'obs-elevation.jsonl'
    Write-TwmnText $resultPath '{}';Write-TwmnText $auditPath ''
    $job=[ordered]@{package=$Package;scriptRoot=$script:SetupRoot;language=$script:TwmnSetupLanguage;operation=$Operation;obsDirectory=$Obs.directory;portable=[bool]$Portable;auditRoot=$script:TwmnAudit.root;auditDirectory=$script:TwmnAudit.directory;auditPath=$auditPath;resultPath=$resultPath}
    Write-Host (Get-TwmnString 'obsSpout.elevating')
    Write-TwmnAudit 'elevate-obs-plugin' 'started' $Obs.directory '' ''
    try{$code=Start-TwmnObsElevation (Get-TwmnObsElevationScript $job)}catch{
        $errorItem=$_.Exception
        while($errorItem -and !($errorItem -is [ComponentModel.Win32Exception])){$errorItem=$errorItem.InnerException}
        if(!$errorItem -or $errorItem.NativeErrorCode -ne 1223){throw}
        Write-TwmnAudit 'elevate-obs-plugin' 'cancelled' $Obs.directory '' ''
        return [pscustomobject]@{directory='';changedFiles=0;cancelled=$true}
    }
    # Preserve the worker's timestamps, PID and full original failure in the
    # operation log owned by the ordinary parent process.
    [IO.File]::AppendAllText($script:TwmnAudit.path,(Read-TwmnText $auditPath),$script:TwmnUtf8)
    $reply=Read-TwmnJson $resultPath
    if($reply.PSObject.Properties['status'] -and $reply.status -eq 'completed' -and $code -eq 0){
        Write-TwmnAudit 'elevate-obs-plugin' 'completed' $Obs.directory '' ''
        return $reply.result
    }
    $detail=Read-TwmnText $resultPath
    Write-TwmnAudit 'elevate-obs-plugin' 'failed' $Obs.directory '' '' $detail
    $failure=[InvalidOperationException]::new((Get-TwmnString 'obsSpout.elevationFailed' @($script:TwmnAudit.path)))
    $failure.Data['workerExitCode']=$code;$failure.Data['workerFailure']=$detail
    throw $failure
}
function Install-TwmnObsSpout([string]$Package,[string]$Root,[string]$ObsDirectory='',[switch]$Portable) {
    Invoke-TwmnInstallLock {Install-TwmnObsSpoutOwned $Package $Root $ObsDirectory -Portable:$Portable}
}
function Install-TwmnObsSpoutOwned([string]$Package,[string]$Root,[string]$ObsDirectory,[switch]$Portable) {
    Invoke-TwmnObsSpoutOwned $Package $Root 'install' $ObsDirectory -Portable:$Portable
}
function Uninstall-TwmnObsSpout([string]$Package,[string]$Root,[string]$ObsDirectory='',[switch]$Portable) {
    Invoke-TwmnInstallLock {Invoke-TwmnObsSpoutOwned $Package $Root 'uninstall' $ObsDirectory -Portable:$Portable}
}
function Invoke-TwmnObsSpoutOwned([string]$Package,[string]$Root,[string]$Operation,[string]$ObsDirectory,[switch]$Portable) {
    $bundle=Get-TwmnObsSpoutBundle $Package
    $obs=Get-TwmnObsOperationTarget $bundle $Operation $ObsDirectory -Portable:$Portable
    Initialize-TwmnAudit $Root
    try{Invoke-TwmnObsFiles $bundle $Operation $obs -Portable:$Portable}catch{
        $failure=$_;$cause=$failure.Exception
        while($cause -and !($cause -is [UnauthorizedAccessException])){$cause=$cause.InnerException}
        if(!$cause -or (Test-TwmnObsAdministrator) -or @($failure.Exception.Data.Keys|Where-Object {$_ -like 'obsRestoreFailure.*'}).Count){throw}
        Invoke-TwmnObsElevation $Package $obs -Portable:$Portable -Operation $Operation
    }
}
