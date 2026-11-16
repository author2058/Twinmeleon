param([Parameter(Mandatory)][ValidateSet('Snapshot','Complete')][string]$Action,
      [Parameter(Mandatory)][string]$Root,[Parameter(Mandatory)][string]$Directory,
      [string]$Target='', [string]$ContextFile='')
Set-StrictMode -Version Latest
$ErrorActionPreference='Stop'
. (Join-Path $PSScriptRoot 'build-identity.ps1')
$Directory=[IO.Path]::GetFullPath($Directory)
if($Action -eq 'Snapshot'){
    $context=if($ContextFile){Read-TwmnJson $ContextFile}else{Get-TwmnBuildContext $Root}
    $ticks=if([IO.File]::Exists($Target)){[IO.File]::GetLastWriteTimeUtc($Target).Ticks}else{0}
    Write-TwmnBuildJson (Join-Path $Directory 'build-context.json') ([ordered]@{context=$context;targetTicks=$ticks})
    return
}
$snapshot=Read-TwmnJson (Join-Path $Directory 'build-context.json')
if(![IO.File]::Exists($Target)){throw 'The product linker did not produce its target.'}
$context=$snapshot.context
$current=Read-TwmnArtifactIdentity $Target -AllowMissing
if($current -and [IO.File]::GetLastWriteTimeUtc($Target).Ticks -eq $snapshot.targetTicks -and
   $current.version -ceq $context.version -and $current.commit -ceq $context.commit -and $current.dirty -eq $context.dirty){return}
$identity=if($context.PSObject.Properties['build']){$context}else{New-TwmnBuildIdentity $Root $context}
Write-TwmnArtifactIdentity $identity $Target
Write-TwmnBuildJson (Join-Path $Directory 'twmn-build.json') $identity
