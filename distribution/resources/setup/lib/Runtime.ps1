function Invoke-TwmnInstallLock([scriptblock]$Work) {
    $mutex=[Threading.Mutex]::new($false,'Local\Twinmeleon.Installation');$owned=$false
    try{
        try{$owned=$mutex.WaitOne()}catch [Threading.AbandonedMutexException]{$owned=$true}
        & $Work
    }finally{if($owned){$mutex.ReleaseMutex()};$mutex.Dispose()}
}
function Test-TwmnRuntimeContent([string]$Directory,$Manifest) {
    if(![IO.File]::Exists((Join-Path $Directory 'package.json'))){return $false}
    $installed=Read-TwmnJson (Join-Path $Directory 'package.json')
    if($installed.build -cne $Manifest.build -or $installed.version -cne $Manifest.version){return $false}
    $logs=Get-TmlnRuntimeLogDirectory $Directory
    if(@(Get-ChildItem -LiteralPath $Directory -File -Recurse | Where-Object {!(Test-TwmnWithin $logs $_.FullName)}).Count -ne $Manifest.files.Count+1){return $false}
    foreach($file in $Manifest.files){
        $path=Join-Path $Directory $file.path
        if(![IO.File]::Exists($path) -or (Get-FileHash -LiteralPath $path).Hash -ine $file.sha256){return $false}
    }
    $true
}
function Move-TwmnRuntimeDirectory([string]$Source,[string]$Destination) {
    Assert-TwmnPlainPath $Source;Assert-TwmnPlainPath $Destination
    Invoke-TwmnMutation 'move-directory' $Destination {[IO.Directory]::Move($Source,$Destination)} $Source
}
function Assert-TwmnRuntimeIdle([string]$Root,[string]$Runtime) {
    foreach($record in @(Get-TwmnRecords $Root | Where-Object {$_.state -eq 'installed'})){
        if(!(Test-TmlnGameConnection $record $Root)){continue}
        if((Get-TwmnEffectiveRuntime $record.directory $Root) -ieq $Runtime){Assert-TwmnIdle $record.directory}
    }
    # Mapped images outside the selected game's directory must also be released.
    if([IO.Directory]::Exists($Runtime)){
        foreach($file in Get-ChildItem -LiteralPath $Runtime -File -Recurse){
            $handle=[IO.File]::Open($file.FullName,[IO.FileMode]::Open,[IO.FileAccess]::ReadWrite,[IO.FileShare]::None);$handle.Dispose()
        }
    }
}
function Install-TwmnRuntime([string]$Package,$Manifest,[string]$Root,[switch]$Development) {
    $runtime=Get-TwmnRuntimePath $Root $Manifest -Development:$Development
    Assert-TwmnPlainPath $runtime
    $changed=!(Test-TwmnRuntimeContent $runtime $Manifest)
    if($changed){
        Assert-TwmnRuntimeIdle $Root $runtime
        $stage=$runtime+'.next';$previous=$runtime+'.previous'
        foreach($path in @($stage,$previous)){if([IO.Directory]::Exists($path)){Remove-TwmnTree $path}}
        [void][IO.Directory]::CreateDirectory($stage)
        foreach($file in $Manifest.files){Copy-TwmnFile (Join-Path (Get-TwmnPayload $Package) $file.path) (Join-Path $stage $file.path)}
        Copy-TwmnFile (Get-TwmnManifestPath $Package) (Join-Path $stage 'package.json')
        $logs=Get-TmlnRuntimeLogDirectory $runtime
        if([IO.Directory]::Exists($logs)){
            foreach($file in Get-ChildItem -LiteralPath $logs -File -Recurse){
                Assert-TwmnPlainPath $file.FullName
                Copy-TwmnFile $file.FullName (Join-Path $stage $file.FullName.Substring($runtime.Length).TrimStart('\'))
            }
        }
        if(!(Test-TwmnRuntimeContent $stage $Manifest)){throw (Get-TwmnString 'runtime.content' @($stage))}
        if([IO.Directory]::Exists($runtime)){Move-TwmnRuntimeDirectory $runtime $previous}
        try{Move-TwmnRuntimeDirectory $stage $runtime}
        catch{
            $original=$_
            if([IO.Directory]::Exists($previous) -and ![IO.Directory]::Exists($runtime)){
                try{Move-TwmnRuntimeDirectory $previous $runtime}catch{$original.Exception.Data['runtimeRestoreFailure']=$_.Exception.ToString()}
            }
            throw $original
        }
    }
    elseif((Read-TwmnText (Get-TwmnManifestPath $Package)) -cne (Read-TwmnText (Join-Path $runtime 'package.json'))){
        # Promotion can change beta/final metadata while all program bytes stay
        # identical. Publish that metadata without replacing the runtime tree.
        Assert-TwmnRuntimeIdle $Root $runtime
        Copy-TwmnFile (Get-TwmnManifestPath $Package) (Join-Path $runtime 'package.json')
    }
    $tools=Join-Path $Root 'Setup'
    $toolSource=if([IO.File]::Exists((Join-Path $Package 'resources\setup\Manage.ps1'))){$Package}else{$tools}
    foreach($file in Get-TwmnSetupFiles){Copy-TwmnFile (Join-Path $toolSource $file) (Join-Path $tools $file)}
    foreach($file in Get-TwmnObsoleteSetupFiles){Remove-TwmnFile (Join-Path $tools $file)}
    foreach($directory in @(Get-ChildItem -LiteralPath $tools -Directory -Recurse | Sort-Object {$_.FullName.Length} -Descending)){
        if(!@(Get-ChildItem -LiteralPath $directory.FullName -Force).Count){Remove-TwmnDirectory $directory.FullName}
    }
    [pscustomobject]@{path=$runtime;changed=$changed}
}
function Update-TmlnInstallation([string]$Package,[string]$Root) {
    Invoke-TwmnInstallLock {
        if(![IO.File]::Exists((Join-Path $Root 'Settings.ini'))){throw (Get-TwmnString 'update.notInstalled')}
        [void](Get-TwmnWorkspace $Root)
        $manifest=Get-TwmnPackage $Package
        Initialize-TwmnAudit $Root
        $update=Install-TwmnRuntime $Package $manifest $Root
        Update-TwmnRegisteredGames $Root '' $update.path -RuntimeChanged:$update.changed
        Complete-TwmnRuntimeUpdate $Root $update.path
        [pscustomobject]@{result='updated';runtime=$update.path;version=$manifest.version;build=$manifest.build;changed=$update.changed}
    }
}
function Complete-TwmnRuntimeUpdate([string]$Root,[string]$Runtime) {
    $previous=$Runtime+'.previous';if([IO.Directory]::Exists($previous)){Remove-TwmnTree $previous}
    $workspace=Get-TwmnWorkspace $Root
    $legacy=Join-Path $workspace 'Twinmeleon.Runtime.ini'
    if([IO.File]::Exists($legacy) -and (Get-TwmnIniValue (Read-TwmnText $legacy) 'Runtime' 'format') -eq '1'){Remove-TwmnFile $legacy}
    if($Runtime -ine (Join-Path $Root 'Runtime\current')){return}
    $issues=[Collections.Generic.List[string]]::new()
    $records=@(Get-TwmnRecords $Root $issues)
    # Unknown bindings cannot be proved unused. Keep their possible runtimes,
    # without undoing a successfully installed, independently verified game.
    if($issues.Count){return}
    $used=@(foreach($record in @($records | Where-Object {$_.state -eq 'installed'})){
        if([IO.Directory]::Exists($record.directory)){Get-TwmnEffectiveRuntime $record.directory $Root}
    })
    foreach($directory in @(Get-ChildItem -LiteralPath (Join-Path $Root 'Runtime') -Directory)){
        if($directory.Name -notmatch '^\d+\.\d+\.\d+-(?:build[1-9][0-9]*|[a-f0-9]{12})$' -or $directory.FullName -in $used){continue}
        $manifestPath=Join-Path $directory.FullName 'package.json'
        if(![IO.File]::Exists($manifestPath)){continue}
        $manifest=Read-TwmnJson $manifestPath
        if(!(Test-TwmnRuntimeContent $directory.FullName $manifest)){continue}
        Assert-TwmnRuntimeIdle $Root $directory.FullName
        Remove-TwmnTree $directory.FullName
    }
}
