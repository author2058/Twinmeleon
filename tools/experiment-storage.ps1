# Shared by every checkout; no game, plugin, branch or machine path is built in.
Set-StrictMode -Version Latest
$script:ExperimentUtf8 = [Text.UTF8Encoding]::new($false, $true)

function Write-ExperimentJson([string]$Path, $Value) {
    [void][IO.Directory]::CreateDirectory((Split-Path -Parent $Path))
    [IO.File]::WriteAllText($Path, ($Value | ConvertTo-Json -Depth 12) + "`n", $script:ExperimentUtf8)
}

function Measure-ExperimentBytes($Items, [string]$Property='Length') {
    [int64]$bytes=0
    foreach($item in $Items){$bytes += [int64]$item.$Property}
    $bytes
}

function Get-ExperimentStorage([string]$Root = (Split-Path -Parent $PSScriptRoot)) {
    $rootPath = [IO.Path]::GetFullPath($Root)
    $policyPath = Join-Path $rootPath 'tools/experiment-storage-policy.json'
    $policy = $script:ExperimentUtf8.GetString([IO.File]::ReadAllBytes($policyPath)) | ConvertFrom-Json
    foreach($default in @{maxWorktreeSteadyBytes=6000000000;maxWorktreeDynamicBytes=10000000000}.GetEnumerator()){
        if(!$policy.PSObject.Properties[$default.Key]){$policy|Add-Member -NotePropertyName $default.Key -NotePropertyValue $default.Value}
    }
    if ($policy.schemaVersion -ne 1 -or $policy.completedRetentionDays -lt 0 -or $policy.maxCompletedRuns -lt 1 -or $policy.maxTempBytes -lt 1) { throw 'Invalid experiment storage policy' }
    [pscustomobject]@{ root=$rootPath; temp=(Join-Path $rootPath 'Temp'); policy=$policy; report=(Join-Path $rootPath 'build/experiment-storage/cleanup-latest.json') }
}

function Assert-ExperimentChild([string]$Path, [string]$Parent) {
    $full = [IO.Path]::GetFullPath($Path)
    $base = [IO.Path]::GetFullPath($Parent).TrimEnd('\','/')
    if (!$full.StartsWith($base + [IO.Path]::DirectorySeparatorChar, [StringComparison]::OrdinalIgnoreCase)) { throw "Experiment path escapes its root: $full" }
    # Do not traverse a junction or symbolic link when deleting or publishing.
    $cursor = $full
    while ($cursor.Length -ge $base.Length) {
        if ((Test-Path -LiteralPath $cursor) -and ((Get-Item -LiteralPath $cursor -Force).Attributes -band [IO.FileAttributes]::ReparsePoint)) { throw "Experiment path traverses a reparse point: $cursor" }
        if ($cursor -eq $base) { break }
        $cursor = Split-Path -Parent $cursor
    }
    $full
}

function Get-ExperimentFiles([string]$Directory,[switch]$SkipReparse,[string[]]$ExcludeRootDirectory=@()) {
    if (!(Test-Path -LiteralPath $Directory)) { return }
    $excluded=[Collections.Generic.HashSet[string]]::new([StringComparer]::OrdinalIgnoreCase)
    foreach($relative in $ExcludeRootDirectory){[void]$excluded.Add([IO.Path]::GetFullPath((Join-Path $Directory $relative)))}
    $pending = [Collections.Generic.Stack[string]]::new()
    $pending.Push([IO.Path]::GetFullPath($Directory))
    while ($pending.Count) {
        $current = $pending.Pop()
        foreach ($item in Get-ChildItem -LiteralPath $current -Force) {
            if($item.PSIsContainer -and $excluded.Contains($item.FullName)){continue}
            if ($item.Attributes -band [IO.FileAttributes]::ReparsePoint) { if($SkipReparse){continue};throw "Experiment tree contains a reparse point: $($item.FullName)" }
            if ($item.PSIsContainer) { $pending.Push($item.FullName) } else { $item }
        }
    }
}

function Remove-ExperimentTree([string]$Directory, [string]$Parent) {
    $full = Assert-ExperimentChild $Directory $Parent
    $files = @(Get-ExperimentFiles $full)
    # Verify all handles before changing this run. Keep its manifest until last.
    foreach ($file in $files) {
        $handle = [IO.File]::Open($file.FullName, [IO.FileMode]::Open, [IO.FileAccess]::Read, [IO.FileShare]::None)
        $handle.Dispose()
    }
    foreach ($file in ($files | Sort-Object { $_.Name -eq '.experiment-run.json' })) { Remove-Item -LiteralPath $file.FullName -ErrorAction Stop }
    $directories = @(Get-ChildItem -LiteralPath $full -Recurse -Directory -Force | Sort-Object { $_.FullName.Length } -Descending)
    foreach ($childDirectory in $directories) { Remove-Item -LiteralPath $childDirectory.FullName -ErrorAction Stop }
    Remove-Item -LiteralPath $full -ErrorAction Stop
    if (Test-Path -LiteralPath $full) { throw "Experiment cleanup left its target: $full" }
}

function Get-ExperimentCleanupPlan([string]$Root = (Split-Path -Parent $PSScriptRoot)) {
    $storage = Get-ExperimentStorage $Root
    $files = @(Get-ExperimentFiles $storage.temp)
    $total = Measure-ExperimentBytes $files
    $runs = @(foreach ($file in ($files | Where-Object Name -EQ '.experiment-run.json')) {
        $record = $script:ExperimentUtf8.GetString([IO.File]::ReadAllBytes($file.FullName)) | ConvertFrom-Json
        if ($record.schemaVersion -ne 1) { throw "Unknown experiment manifest: $($file.FullName)" }
        $directory = Split-Path -Parent $file.FullName
        [void](Assert-ExperimentChild $directory $storage.temp)
        $runBytes = Measure-ExperimentBytes @($files | Where-Object { $_.FullName.StartsWith($directory+'\',[StringComparison]::OrdinalIgnoreCase) })
        $taskClosed=$record.PSObject.Properties['taskClosed'] -and $record.taskClosed -eq $true
        [pscustomobject]@{ directory=$directory; bytes=$runBytes; status=$record.status; pinned=$record.pinned; finishedAt=$record.finishedAt; eligible=($taskClosed -and !$record.pinned -and $record.restoration -in 'verified','not-required') }
    })
    $completed = @($runs | Where-Object eligible | Sort-Object finishedAt -Descending)
    $selected = [Collections.Generic.List[object]]::new()
    for ($i=0; $i -lt $completed.Count; ++$i) {
        $entry = $completed[$i]
        $expired = [DateTimeOffset]::Parse($entry.finishedAt).UtcDateTime -lt [DateTime]::UtcNow.AddDays(-$storage.policy.completedRetentionDays)
        if ($expired -or $i -ge $storage.policy.maxCompletedRuns) {
            $selected.Add([pscustomobject]@{directory=$entry.directory;bytes=$entry.bytes;reason=$(if($expired){'retention'}else{'run-count'})})
            $total -= $entry.bytes
        }
    }
    foreach ($entry in ($completed | Sort-Object finishedAt)) {
        if ($total -le $storage.policy.maxTempBytes) { break }
        if (@($selected | Where-Object directory -EQ $entry.directory).Count) { continue }
        $selected.Add([pscustomobject]@{directory=$entry.directory;bytes=$entry.bytes;reason='capacity'})
        $total -= $entry.bytes
    }
    [pscustomobject]@{ recordedAt=(Get-Date -Format 'yyyy-MM-dd HH:mm'); timezone=([TimeZoneInfo]::Local.Id); temp=$storage.temp; policy=$storage.policy; currentBytes=(Measure-ExperimentBytes $files); selected=@($selected.ToArray()); selectedBytes=(Measure-ExperimentBytes $selected 'bytes'); remainingBytes=$total; protected=@($runs | Where-Object { !$_.eligible }); overBudget=($total -gt $storage.policy.maxTempBytes) }
}

function Invoke-ExperimentCleanup([string]$Root = (Split-Path -Parent $PSScriptRoot), [switch]$Apply) {
    $storage = Get-ExperimentStorage $Root
    $plan = Get-ExperimentCleanupPlan $Root
    if (!$Apply) { return $plan }
    $report = [ordered]@{recordedAt=$plan.recordedAt;timezone=$plan.timezone;preview=$plan;deleted=@();finishedAt=$null}
    Write-ExperimentJson $storage.report $report
    foreach ($entry in $plan.selected) {
        Remove-ExperimentTree $entry.directory $storage.temp
        $report.deleted += $entry
        Write-ExperimentJson $storage.report $report
    }
    $report.finishedAt = Get-Date -Format 'yyyy-MM-dd HH:mm'
    Write-ExperimentJson $storage.report $report
    Get-ExperimentCleanupPlan $Root
}

function Get-ExperimentBuildDirectory([string]$Root, [string]$Area, [string]$Name) {
    if ($Area -notmatch '^[a-z0-9-]+$' -or $Name -notmatch '^[a-z0-9-]+$') { throw 'Use a simple experiment area/name' }
    $storage = Get-ExperimentStorage $Root
    . (Join-Path $PSScriptRoot 'experiment-disk.ps1')
    $directory = Assert-ExperimentChild (Join-Path $storage.temp "$Area/build/$Name") $storage.temp
    # Reusing an existing build directory is not a new experiment allocation.
    # Task entry/closeout own the full disk census; do not repeat it per build.
    if (!(Test-Path -LiteralPath $directory -PathType Container)) {
        [void](Assert-ExperimentBudget $Root 'dynamic' 536870912)
    }
    [void][IO.Directory]::CreateDirectory($directory)
    $directory
}

function New-ExperimentRun([string]$Root, [string]$Area, [string]$Name, [int64]$ReserveBytes=0) {
    if ($Area -notmatch '^[a-z0-9-]+$' -or $Name -notmatch '^[a-z0-9-]+$' -or $ReserveBytes -lt 0) { throw 'Invalid experiment run request' }
    $storage = Get-ExperimentStorage $Root
    $plan = Invoke-ExperimentCleanup $Root -Apply
    if ($plan.overBudget) { throw "Temp budget exhausted ($($plan.remainingBytes) bytes retained). Review protected runs or reusable build files; no evidence was silently removed." }
    . (Join-Path $PSScriptRoot 'experiment-disk.ps1')
    # A run belongs to an active task. The steady-state limit is checked by
    # task closeout after curation, not between experiments in that task.
    [void](Assert-ExperimentBudget $Root 'dynamic' $ReserveBytes)
    $drive = [IO.DriveInfo]::new([IO.Path]::GetPathRoot($storage.root))
    if ($drive.AvailableFreeSpace -lt $ReserveBytes) { throw "Insufficient free space for this experiment: $ReserveBytes bytes requested" }
    $directory = Assert-ExperimentChild (Join-Path $storage.temp "$Area/runs/$((Get-Date).ToString('yyyyMMdd-HHmmss-fff'))-$Name") $storage.temp
    [void][IO.Directory]::CreateDirectory($directory)
    $record = [ordered]@{schemaVersion=1;recordedAt=(Get-Date -Format 'yyyy-MM-dd HH:mm');timezone=([TimeZoneInfo]::Local.Id);area=$Area;name=$Name;status='active';restoration='pending';pinned=$false;finishedAt=$null;evidence=$null;taskClosed=$false}
    Write-ExperimentJson (Join-Path $directory '.experiment-run.json') $record
    [pscustomobject]@{root=$storage.root;directory=$directory;record=$record}
}

function Copy-ExperimentRecord([string]$Source,[string]$Destination) {
    $file=Get-Item -LiteralPath $Source -ErrorAction Stop
    if($file.Extension -in '.json','.jsonl','.log','.txt' -and $file.Length -gt 2000000){
        $stream=[IO.File]::Open($Destination+'.zip',[IO.FileMode]::Create,[IO.FileAccess]::Write,[IO.FileShare]::None)
        try{
            $zip=[IO.Compression.ZipArchive]::new($stream,[IO.Compression.ZipArchiveMode]::Create,$true)
            try{[void][IO.Compression.ZipFileExtensions]::CreateEntryFromFile($zip,$file.FullName,$file.Name,[IO.Compression.CompressionLevel]::Optimal)}finally{$zip.Dispose()}
        }finally{$stream.Dispose()}
        if(Test-Path -LiteralPath $Destination){Remove-Item -LiteralPath $Destination -ErrorAction Stop}
    }else{
        Copy-Item -LiteralPath $file.FullName -Destination $Destination
        if(Test-Path -LiteralPath ($Destination+'.zip')){Remove-Item -LiteralPath ($Destination+'.zip') -ErrorAction Stop}
    }
}

function Complete-ExperimentRun($Run, [bool]$Succeeded, [ValidateSet('verified','not-required','pending')][string]$Restoration, [string]$EvidenceDirectory, [string[]]$Keep=@('*.json','*.ini','*.jpg'), [switch]$Pin) {
    $storage = Get-ExperimentStorage $Run.root
    [void](Assert-ExperimentChild $Run.directory $storage.temp)
    $destination = Assert-ExperimentChild $EvidenceDirectory $storage.root
    if ($destination.StartsWith($storage.temp+'\',[StringComparison]::OrdinalIgnoreCase)) { throw 'Curated evidence must be outside Temp' }
    [void][IO.Directory]::CreateDirectory($destination)
    . (Join-Path $PSScriptRoot 'experiment-disk.ps1')
    foreach ($file in @(Get-ExperimentFiles $Run.directory)) {
        $relative = $file.FullName.Substring($Run.directory.Length+1)
        if ($relative -eq '.experiment-run.json') { continue }
        $keepFile = @($Keep | Where-Object { $relative.Replace('\','/') -like $_.Replace('\','/') }).Count -gt 0
        if (!$keepFile) { continue }
        $target = Assert-ExperimentChild (Join-Path $destination $relative) $destination
        if ((Test-Path -LiteralPath $target) -or (Test-Path -LiteralPath ($target+'.zip'))) { throw "Evidence already exists: $target" }
        [void][IO.Directory]::CreateDirectory((Split-Path -Parent $target))
        # Only small selected records are copied. Keep their working versions
        # for existing follow-up analyzers until this temporary run is pruned.
        Copy-ExperimentRecord $file.FullName $target
    }
    $Run.record.status = $(if($Restoration -eq 'pending'){'restore-pending'}elseif($Succeeded){'completed'}else{'failed'})
    $Run.record.restoration = $Restoration
    $Run.record.pinned = [bool]$Pin
    $Run.record.finishedAt = [DateTimeOffset]::Now.ToString('o')
    $Run.record.evidence = $destination
    Write-ExperimentJson (Join-Path $Run.directory '.experiment-run.json') $Run.record
    Write-ExperimentJson (Join-Path $destination 'storage.json') ([ordered]@{recordedAt=(Get-Date -Format 'yyyy-MM-dd HH:mm');timezone=([TimeZoneInfo]::Local.Id);rawDirectory=$Run.directory;status=$Run.record.status;restoration=$Restoration;pinned=[bool]$Pin;policy=$storage.policy})
    if ($Restoration -eq 'verified' -and (Test-Path -LiteralPath (Join-Path $Run.directory 'before'))) { Remove-ExperimentTree (Join-Path $Run.directory 'before') $Run.directory }
    [void](Assert-ExperimentBudget $Run.root 'dynamic')
    # Raw files remain available for immediate follow-up; the next run enforces retention.
    $destination
}

function Save-ExperimentOriginal([string]$Root, [string]$Path, [switch]$Move) {
    $storage = Get-ExperimentStorage $Root
    $hash = (Get-FileHash -LiteralPath $Path -Algorithm SHA256).Hash
    $directory = Join-Path $storage.root 'build/experiment-originals'
    [void][IO.Directory]::CreateDirectory($directory)
    $target = Join-Path $directory ($hash+[IO.Path]::GetExtension($Path))
    if (Test-Path -LiteralPath $target) {
        if ((Get-FileHash -LiteralPath $target -Algorithm SHA256).Hash -ne $hash) { throw 'Experiment original identity changed' }
        if ($Move -and [IO.Path]::GetFullPath($Path) -ne [IO.Path]::GetFullPath($target)) { Remove-Item -LiteralPath $Path -ErrorAction Stop }
    } elseif ($Move) { Move-Item -LiteralPath $Path -Destination $target } else { Copy-Item -LiteralPath $Path -Destination $target }
    [pscustomobject]@{path=$target;sha256=$hash}
}

function Copy-ExperimentComponent([string]$Source,[string]$Destination) {
    . (Join-Path $PSScriptRoot 'experiment-disk.ps1')
    if(Test-Path -LiteralPath $Destination){
        $sourceInfo=[TwmnExperimentDisk]::Read($Source)
        $destinationInfo=[TwmnExperimentDisk]::Read($Destination)
        if($sourceInfo.identity -eq $destinationInfo.identity){return}
        # Replacing one lane's version must not overwrite the shared inode.
        if($destinationInfo.links -gt 1){Remove-Item -LiteralPath $Destination -ErrorAction Stop}
    }
    Copy-Item -LiteralPath $Source -Destination $Destination -Force
}
