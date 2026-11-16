function Get-TmlnPluginCopyStatePath([string]$Root,[string]$Directory) {
    $key=[IO.Path]::GetFileName([IO.Path]::GetDirectoryName((Get-TwmnRecordPath $Root $Directory)))
    Join-Path $Root ('Operations\PluginCopies\'+$key+'.json')
}
function Get-TmlnPluginCopyStates([string]$Root,[string]$Directory='') {
    $states=[ordered]@{}
    $index=Join-Path $Root 'Operations\PluginCopies'
    if($Directory){
        $path=Get-TmlnPluginCopyStatePath $Root $Directory
        if([IO.File]::Exists($path)){
            $state=Read-TwmnJson $path
            if($state.format -ne 1 -or $state.directory -ine $Directory){throw (Get-TwmnString 'record.invalid' @($path))}
            return $state
        }
    }elseif([IO.Directory]::Exists($index)){
        foreach($file in Get-ChildItem -LiteralPath $index -File -Filter '*.json'){
            $state=Read-TwmnJson $file.FullName
            if($state.format -ne 1 -or (Get-TmlnPluginCopyStatePath $Root $state.directory) -ine $file.FullName){throw (Get-TwmnString 'record.invalid' @($file.FullName))}
            $states[$state.directory]=$state
        }
    }
    # Old successful copies have receipts but no active index. Empty indexes retire them.
    $operations=Join-Path $Root 'Operations'
    $legacy=[Collections.Generic.List[object]]::new()
    if([IO.Directory]::Exists($operations)){
        foreach($operation in Get-ChildItem -LiteralPath $operations -Directory){
            foreach($transaction in Get-ChildItem -LiteralPath $operation.FullName -Directory -Filter 'plugin-copy-*'){
                $path=Join-Path $transaction.FullName 'copy.json'
                if(![IO.File]::Exists($path)){continue}
                $receipt=Read-TwmnJson $path
                if($Directory -and $receipt.directory -ine $Directory){continue}
                if($states.Contains($receipt.directory)){continue}
                $legacy.Add([pscustomobject]@{directory=$receipt.directory;path=$path;created=(Get-Item -LiteralPath $path).LastWriteTimeUtc})
            }
        }
    }
    foreach($group in @($legacy|Group-Object directory)){
        $states[$group.Name]=[pscustomobject]@{format=1;directory=$group.Name;receipts=@($group.Group|Sort-Object created,path|Select-Object -ExpandProperty path)}
    }
    if($Directory){
        if($states.Contains($Directory)){return $states[$Directory]}
        return [pscustomobject]@{format=1;directory=$Directory;receipts=@()}
    }
    @($states.Values)
}
function Get-TmlnCopyOwnedDirectories($Receipt,[string]$Path) {
    if($Receipt.PSObject.Properties['ownedDirectories']){return @($Receipt.ownedDirectories)}
    $operation=[IO.Path]::GetDirectoryName([IO.Path]::GetDirectoryName($Path))
    $log=Join-Path $operation 'operations.jsonl'
    if(![IO.File]::Exists($log)){throw (Get-TwmnString 'plugin.missingDirectoryRecord' @($Path))}
    $end=(Get-Item -LiteralPath $Path).LastWriteTimeUtc
    $previous=@(Get-ChildItem -LiteralPath $operation -Directory -Filter 'plugin-copy-*'|ForEach-Object {$candidate=Join-Path $_.FullName 'copy.json';if([IO.File]::Exists($candidate)){Get-Item -LiteralPath $candidate}}|Where-Object {$_.FullName -ine $Path -and $_.LastWriteTimeUtc -lt $end}|Sort-Object LastWriteTimeUtc -Descending)
    $start=if($previous.Count){$previous[0].LastWriteTimeUtc}else{[DateTime]::MinValue}
    foreach($line in [IO.File]::ReadLines($log,$script:TwmnUtf8)){
        $row=$line|ConvertFrom-Json
        if($row.action -eq 'create-directory' -and $row.status -eq 'completed' -and (Test-TwmnWithin $Receipt.directory $row.path)){
            $time=[DateTimeOffset]::Parse($row.time).UtcDateTime
            if($time -gt $start -and $time -le $end){$row.path}
        }
    }
}
function Get-TmlnPluginRemovalPlans([string]$Root,$State) {
    $plans=[Collections.Generic.List[object]]::new()
    $operationRoot=Join-Path $Root 'Operations'
    foreach($path in @($State.receipts)){
        if(!(Test-TwmnWithin $operationRoot $path)){throw (Get-TwmnString 'record.path' @($path))}
        Assert-TwmnPlainPath $path
        $receipt=Read-TwmnJson $path
        if($receipt.directory -ine $State.directory){throw (Get-TwmnString 'record.invalid' @($path))}
        $directories=@(Get-TmlnCopyOwnedDirectories $receipt $path|Select-Object -Unique)
        foreach($directory in $directories){
            if(!(Test-TwmnWithin $State.directory $directory) -or $directory -ieq $State.directory){throw (Get-TwmnString 'record.path' @($directory))}
            Assert-TwmnPlainPath $directory
        }
        foreach($file in @($receipt.files)){
            $target=[IO.Path]::GetFullPath((Join-Path $State.directory $file.relative))
            if($target -ine $file.target -or !(Test-TwmnWithin $State.directory $target) -or $target -ieq $State.directory){throw (Get-TwmnString 'record.path' @($file.target))}
            Assert-TwmnPlainPath $target
            if($file.backup){
                if(!(Test-TwmnWithin (Join-Path ([IO.Path]::GetDirectoryName($path)) 'original') $file.backup)){throw (Get-TwmnString 'record.path' @($file.backup))}
                Assert-TwmnPlainPath $file.backup
                if(![IO.File]::Exists($file.backup)){throw (Get-TwmnString 'clean.original' @($file.backup))}
            }
        }
        $plans.Add([pscustomobject]@{path=$path;files=@($receipt.files);directories=$directories})
    }
    @($plans.ToArray())
}
function Register-TmlnPluginCopy([string]$Root,[string]$Directory,[string]$Receipt) {
    $state=Get-TmlnPluginCopyStates $Root $Directory
    if($Receipt -notin @($state.receipts)){$state.receipts=@($state.receipts)+$Receipt}
    Write-TwmnJson (Get-TmlnPluginCopyStatePath $Root $Directory) $state
}
function Disconnect-TmlnGameOwned([string]$Directory,[string]$Root) {
    $Directory=Get-TwmnDirectory $Directory -AllowMissing
    $state=Get-TmlnPluginCopyStates $Root $Directory
    $directoryExists=[IO.Directory]::Exists($Directory)
    # Closing an externally deleted game must not recreate its saved files.
    $plans=@(if($directoryExists){Get-TmlnPluginRemovalPlans $Root $state}else{foreach($path in @($state.receipts)){[pscustomobject]@{path=$path;files=@();directories=@()}}})
    $recordPath=Get-TwmnRecordPath $Root $Directory
    if(![IO.File]::Exists($recordPath) -and !$plans.Count -and ![IO.File]::Exists((Get-TmlnPluginCopyStatePath $Root $Directory))){throw (Get-TwmnString 'clean.noRecord' @($Directory))}
    Initialize-TwmnAudit $Root
    $result=if([IO.File]::Exists($recordPath)){Disconnect-TmlnOwned $Directory $Root}else{[pscustomobject]@{result='already-removed';directory=$Directory;unrestored=@()}}
    if($plans.Count -and $directoryExists){Assert-TwmnIdle $Directory}
    for($index=$plans.Count-1;$index -ge 0;$index--){
        $plan=$plans[$index]
        foreach($file in $plan.files){
            if(@($plan.directories|Where-Object {Test-TwmnWithin $_ $file.target}).Count){continue}
            if($file.backup){Copy-TwmnFile $file.backup $file.target}else{Remove-TwmnFile $file.target}
        }
        # Outermost owned directories include all subsequently generated content.
        foreach($ownedDirectory in @($plan.directories|Sort-Object Length)){
            if(@($plan.directories|Where-Object {$_ -ine $ownedDirectory -and (Test-TwmnWithin $_ $ownedDirectory)}).Count){continue}
            if([IO.File]::Exists($ownedDirectory)){Remove-TwmnFile $ownedDirectory}else{Remove-TwmnTree $ownedDirectory}
        }
        $state.receipts=@($state.receipts|Where-Object {$_ -ine $plan.path})
        Write-TwmnJson (Get-TmlnPluginCopyStatePath $Root $State.directory) $state
    }
    if($plans.Count -and $result.result -eq 'already-removed'){$result.result='removed'}
    $result
}
