# Operation records survive game cleanup, log cleanup and public uninstall.
$script:TwmnAudit=$null
function Initialize-TwmnAudit([string]$Root) {
    if(!(Get-Variable -Name TwmnAudit -Scope Script -ErrorAction SilentlyContinue)){$script:TwmnAudit=$null}
    $full=[IO.Path]::GetFullPath($Root)
    if($script:TwmnAudit -and $script:TwmnAudit.root -ieq $full){return}
    $directory=Join-Path $full ('Operations\'+(Get-Date -Format 'yyyyMMdd-HHmmss')+'-'+[guid]::NewGuid().ToString('N'))
    Assert-TwmnPlainPath $directory
    [void][IO.Directory]::CreateDirectory($directory)
    $script:TwmnAudit=[pscustomobject]@{root=$full;directory=$directory;path=(Join-Path $directory 'operations.jsonl')}
    Write-TwmnAudit 'session' 'started' $full '' ''
}
function Write-TwmnAudit([string]$Action,[string]$Status,[string]$Path,[string]$Source,[string]$Id,[string]$ErrorText='') {
    if(!(Get-Variable -Name TwmnAudit -Scope Script -ErrorAction SilentlyContinue)){$script:TwmnAudit=$null}
    if(!$script:TwmnAudit){return} # Build tools also use the file helpers outside an installation.
    $row=[ordered]@{time=[DateTimeOffset]::Now.ToString('yyyy-MM-dd HH:mm:ss.fff zzz');pid=$PID;id=$Id;action=$Action;status=$Status;path=$Path;source=$Source}
    $row.fileExists=[IO.File]::Exists($Path);$row.directoryExists=[IO.Directory]::Exists($Path)
    if($row.fileExists){$row.bytes=([IO.FileInfo]$Path).Length}
    if($ErrorText){$row.error=$ErrorText}
    $encoding=[Text.UTF8Encoding]::new($false,$true)
    $bytes=$encoding.GetBytes(($row | ConvertTo-Json -Compress)+"`n")
    $stream=[IO.FileStream]::new($script:TwmnAudit.path,[IO.FileMode]::Append,[IO.FileAccess]::Write,[IO.FileShare]::Read)
    try{$stream.Write($bytes,0,$bytes.Length);$stream.Flush($true)}finally{$stream.Dispose()}
}
function Invoke-TwmnMutation([string]$Action,[string]$Path,[scriptblock]$Work,[string]$Source='') {
    $id=[guid]::NewGuid().ToString('N')
    Write-TwmnAudit $Action 'started' $Path $Source $id
    try{& $Work;Write-TwmnAudit $Action 'completed' $Path $Source $id}
    catch{
        $original=$_
        try{Write-TwmnAudit $Action 'failed' $Path $Source $id $original.Exception.ToString()}
        catch{$original.Exception.Data['operationLogFailure']=$_.Exception.ToString()}
        throw $original
    }
}
function Remove-TwmnDirectory([string]$Path) {
    Assert-TwmnPlainPath $Path
    if(![IO.Directory]::Exists($Path)){return}
    Invoke-TwmnMutation 'delete-directory' $Path {Remove-Item -LiteralPath $Path -ErrorAction Stop}
}
function Remove-TwmnFile([string]$Path) {
    Assert-TwmnPlainPath $Path
    if(![IO.File]::Exists($Path)){return}
    $lock=[IO.File]::Open($Path,[IO.FileMode]::Open,[IO.FileAccess]::ReadWrite,[IO.FileShare]::None);$lock.Dispose()
    Invoke-TwmnMutation 'delete-file' $Path {Remove-Item -LiteralPath $Path -ErrorAction Stop}
    if(Test-Path -LiteralPath $Path){throw (Get-TwmnString 'file.remaining' @($Path))}
}
function Remove-TwmnTree([string]$Path) {
    $full=[IO.Path]::GetFullPath($Path);Assert-TwmnPlainPath $full
    if(![IO.Directory]::Exists($full)){return}
    $items=@(Get-ChildItem -LiteralPath $full -Recurse -Force)
    foreach($item in $items){Assert-TwmnPlainPath $item.FullName}
    foreach($item in @($items | Where-Object {!$_.PSIsContainer})){Remove-TwmnFile $item.FullName}
    foreach($item in @($items | Where-Object {$_.PSIsContainer} | Sort-Object {$_.FullName.Length} -Descending)){Remove-TwmnDirectory $item.FullName}
    Remove-TwmnDirectory $full
}
function Get-TwmnSetupFiles {
    @('Setup.bat','README.zh-CN.md','README.en.md','THIRD_PARTY_NOTICES.txt','resources\setup\Manage.ps1',
      'resources\setup\lib\Audit.ps1','resources\setup\lib\Files.ps1','resources\setup\lib\Ini.ps1',
      'resources\setup\lib\Install.ps1','resources\setup\lib\Clean.ps1','resources\setup\lib\Interaction.ps1',
      'resources\setup\lib\PluginText.ps1','resources\setup\lib\PluginCopy.ps1','resources\setup\lib\PluginCleanup.ps1','resources\setup\lib\Localization.ps1',
      'resources\setup\lib\Paths.ps1','resources\setup\lib\Runtime.ps1','resources\setup\lib\GameBinding.ps1',
      'resources\setup\lib\ObsSpout.ps1','resources\setup\lib\BuildIdentity.ps1',
      'resources\setup\lib\TargetDiscovery.ps1','resources\setup\lib\TargetRanking.ps1',
      'resources\setup\lib\GameLibraries.ps1','resources\setup\lib\GameLibraryPicker.ps1',
      'resources\locales\en.json','resources\locales\zh-Hans.json',
      'resources\branding\twinmeleon-tui-title.ansi','resources\branding\twinmeleon.ico','resources\rules\game-entries.json',
      'resources\components\obs-spout2\component.json',
      'resources\components\obs-spout2\portable.zip','resources\components\obs-spout2\source.zip',
      'resources\components\obs-spout2\LICENSE.txt','resources\components\obs-spout2\README.zh-CN.md',
      'resources\components\obs-spout2\README.en.md')
}
function Get-TwmnObsoleteSetupFiles {
    @('Install.bat','Clean.bat','InstalledRuntime.txt','Manage.ps1','resources\components\obs-spout2\installer.exe',
      'lib\Audit.ps1','lib\Files.ps1','lib\Ini.ps1','lib\Install.ps1','lib\Clean.ps1','lib\Interaction.ps1',
      'lib\PluginText.ps1','lib\PluginCopy.ps1','lib\Localization.ps1','lib\Paths.ps1','lib\Runtime.ps1',
      'lib\GameBinding.ps1','lib\ObsSpout.ps1','lib\BuildIdentity.ps1','lib\TargetDiscovery.ps1','lib\TargetRanking.ps1',
      'locales\en.json','locales\zh-Hans.json','branding\twinmeleon-tui-title.ansi','rules\game-entries.json',
      'components\obs-spout2\component.json','components\obs-spout2\installer.exe','components\obs-spout2\portable.zip',
      'components\obs-spout2\source.zip','components\obs-spout2\LICENSE.txt',
      'components\obs-spout2\README.zh-CN.md','components\obs-spout2\README.en.md')
}
