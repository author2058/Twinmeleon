# Shared by direct MSBuild, the product host and package assembly.
$script:TwmnBuildUtf8=[Text.UTF8Encoding]::new($false,$true)
[Console]::OutputEncoding=$script:TwmnBuildUtf8
$OutputEncoding=$script:TwmnBuildUtf8
. (Join-Path $PSScriptRoot '..\distribution\resources\setup\lib\BuildIdentity.ps1')
. (Join-Path $PSScriptRoot '..\distribution\resources\setup\lib\Files.ps1')
function Write-TwmnBuildJson([string]$Path,$Value) {
    Write-TwmnJson $Path $Value
}
function Invoke-TwmnBuildGit([string]$Root,[string[]]$Arguments) {
    Start-Sleep -Milliseconds 500
    $answer=& git -C $Root @Arguments
    if($LASTEXITCODE -ne 0){throw ('Git build identity query failed: '+($Arguments -join ' '))}
    Start-Sleep -Milliseconds 500
    $answer
}
function Get-TwmnBuildContext([string]$Root) {
    $version=(Read-TwmnJson (Join-Path $Root 'version.json')).version
    if($version -cnotmatch '^\d+\.\d+\.\d+$'){throw 'Invalid base version in version.json.'}
    $commit=[string](Invoke-TwmnBuildGit $Root @('rev-parse','HEAD'))
    # Documentation, ignored outputs and other worktrees do not dirty source.
    $changes=@(Invoke-TwmnBuildGit $Root @('status','--porcelain=v1','--untracked-files=all','--','src','tools','distribution','third_party','version.json'))
    [pscustomobject]@{format=1;version=$version;commit=$commit.Trim();dirty=($changes.Count -gt 0);createdAt=[DateTimeOffset]::Now.ToString('yyyy-MM-dd HH:mm zzz')}
}
function Get-TwmnBuildStore([string]$Root) {
    $common=[string](Invoke-TwmnBuildGit $Root @('rev-parse','--path-format=absolute','--git-common-dir'))
    Join-Path $common.Trim() 'twinmeleon-builds'
}
function New-TwmnBuildIdentity([string]$Root,$Context) {
    $store=Get-TwmnBuildStore $Root
    [void][IO.Directory]::CreateDirectory($store)
    $mutex=[Threading.Mutex]::new($false,'Local\Twinmeleon.BuildSequence');$owned=$false
    try {
        try{$owned=$mutex.WaitOne()}catch [Threading.AbandonedMutexException]{$owned=$true}
        $path=Join-Path $store 'sequence.json'
        $number=1001L
        if([IO.File]::Exists($path)){
            $number=[long](Read-TwmnJson $path).next
            if($number -lt 1001 -or $number -eq [long]::MaxValue){throw 'Invalid build sequence.'}
        }
        Write-TwmnBuildJson $path ([ordered]@{next=($number+1)})
    }finally{if($owned){$mutex.ReleaseMutex()};$mutex.Dispose()}
    $identity=[pscustomobject]@{format=1;version=$Context.version;build=$number;commit=$Context.commit;dirty=$Context.dirty;createdAt=$Context.createdAt}
    Assert-TwmnBuildIdentity $identity
    $identity
}
function Write-TwmnArtifactIdentity($Identity,[string]$Path) {
    Assert-TwmnBuildIdentity $Identity
    [void](Read-TwmnArtifactIdentity $Path -AllowMissing) # Initializes the shared resource API.
    $bytes=$script:TwmnBuildUtf8.GetBytes(($Identity|ConvertTo-Json -Depth 8)+"`n")
    [TwmnBuildResource]::Write([IO.Path]::GetFullPath($Path),$bytes,65001)
    $read=Read-TwmnArtifactIdentity $Path
    if($read.build -ne $Identity.build -or $read.commit -cne $Identity.commit -or $read.dirty -ne $Identity.dirty){throw 'Embedded build identity differs after publication.'}
}
function Get-TwmnPackageBuild([string]$Root,[string]$Fingerprint,$AddonIdentity,$HostIdentity) {
    $store=Join-Path (Get-TwmnBuildStore $Root) 'packages'
    [void][IO.Directory]::CreateDirectory($store)
    $context=Get-TwmnBuildContext $Root
    $context.dirty=$context.dirty -or $AddonIdentity.dirty -or $HostIdentity.dirty
    $mutex=[Threading.Mutex]::new($false,'Local\Twinmeleon.BuildSequence');$owned=$false
    try {
        try{$owned=$mutex.WaitOne()}catch [Threading.AbandonedMutexException]{$owned=$true}
        $record=Join-Path $store ($Fingerprint+'.json')
        if([IO.File]::Exists($record)){
            $identity=Read-TwmnJson $record
            Assert-TwmnBuildIdentity $identity
            if($identity.dirty -eq $context.dirty){return $identity}
            # Identical bytes can be frozen before or after committing. Keep
            # both identities; neither state may relabel the other's build.
            $record=Join-Path $store ($Fingerprint+$(if($context.dirty){'-dirty'}else{'-clean'})+'.json')
            if([IO.File]::Exists($record)){$identity=Read-TwmnJson $record;Assert-TwmnBuildIdentity $identity;return $identity}
        }
        $latest=if($AddonIdentity.build -ge $HostIdentity.build){$AddonIdentity}else{$HostIdentity}
        $claimed=Join-Path $store ('build'+$latest.build+'.json')
        # First assembly freezes the installation content for this product
        # build. A changed combination gets its own number, without recompiling.
        $identity=if([IO.File]::Exists($claimed)){New-TwmnBuildIdentity $Root $context}else{
            [pscustomobject]@{format=1;version=$context.version;build=$latest.build;commit=$context.commit;dirty=$context.dirty;createdAt=$latest.createdAt}
        }
        Write-TwmnBuildJson (Join-Path $store ('build'+$identity.build+'.json')) ([ordered]@{fingerprint=$Fingerprint})
        Write-TwmnBuildJson $record $identity
        $identity
    }finally{if($owned){$mutex.ReleaseMutex()};$mutex.Dispose()}
}
