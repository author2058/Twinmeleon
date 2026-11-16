# Shared by the installer, package builder and its tests. No plugin is executed.
if(!(Get-Command Invoke-TwmnMutation -ErrorAction SilentlyContinue)){
    . ([scriptblock]::Create([IO.File]::ReadAllText((Join-Path $PSScriptRoot 'Audit.ps1'),[Text.UTF8Encoding]::new($false,$true))))
}
$script:TwmnUtf8 = [Text.UTF8Encoding]::new($false, $true)
if(!(Get-Command Read-TwmnArtifactIdentity -ErrorAction SilentlyContinue)){
    . ([scriptblock]::Create([IO.File]::ReadAllText((Join-Path $PSScriptRoot 'BuildIdentity.ps1'),$script:TwmnUtf8)))
}
function Read-TwmnText([string]$Path) {
    $text = $script:TwmnUtf8.GetString([IO.File]::ReadAllBytes($Path))
    # .NET Framework's culture-sensitive string overload can ignore FEFF and
    # report a BOM on every string. Compare the first code unit explicitly.
    if ($text.Length -gt 0 -and $text[0] -eq [char]0xFEFF) {
        if(Get-Command Get-TwmnString -ErrorAction SilentlyContinue){throw [IO.InvalidDataException]::new((Get-TwmnString 'file.utf8' @($Path)))}
        throw ('UTF-8 without BOM is required: '+$Path)
    }
    $text
}
function Write-TwmnText([string]$Path, [string]$Text) {
    Write-TwmnBytes $Path ($script:TwmnUtf8.GetBytes($Text))
}
function Write-TwmnBytes([string]$Path,[byte[]]$Bytes) {
    Assert-TwmnPlainPath $Path
    [void][IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($Path))
    Publish-TwmnFile $Path {param($temporary);[IO.File]::WriteAllBytes($temporary,$Bytes)} 'write-file'
}
function Publish-TwmnFile([string]$Destination,[scriptblock]$Prepare,[string]$Action,[string]$Source='') {
    # Appending a GUID to the destination can exceed the legacy Win32 path
    # limit even when the actual destination is valid. Keep a short sibling.
    $temporary=Join-Path ([IO.Path]::GetDirectoryName($Destination)) ([guid]::NewGuid().ToString('N')+'.tmp')
    Invoke-TwmnMutation $Action $Destination {
        try{
            & $Prepare $temporary
            if([IO.File]::Exists($Destination)){[IO.File]::Replace($Temporary,$Destination,[Management.Automation.Language.NullString]::Value)}
            else{[IO.File]::Move($Temporary,$Destination)}
        }catch{
            $original=$_
            try{Remove-TwmnFile $Temporary}catch{$original.Exception.Data['temporaryCleanupFailure']=$_.Exception.ToString()}
            throw $original
        }
    } $Source
}
function Read-TwmnJson([string]$Path) { Read-TwmnText $Path | ConvertFrom-Json }
function Write-TwmnJson([string]$Path, $Value) { Write-TwmnText $Path (($Value | ConvertTo-Json -Depth 16) + "`n") }
function Get-TwmnDirectory([string]$Target,[switch]$AllowMissing) {
    if ([string]::IsNullOrWhiteSpace($Target)) { throw (Get-TwmnString 'target.none') }
    $full=[IO.Path]::GetFullPath($Target)
    if($AllowMissing -and !(Test-Path -LiteralPath $full)){
        if([IO.Path]::GetExtension($full) -ieq '.exe'){$full=[IO.Path]::GetDirectoryName($full)}
        Assert-TwmnPlainPath $full
        return $full.TrimEnd('\')
    }
    $item = Get-Item -LiteralPath $full -ErrorAction Stop
    if (!$item.PSIsContainer) {
        if ($item.Extension -ine '.exe') { throw (Get-TwmnString 'target.type' @($item.FullName)) }
        $item = $item.Directory
    }
    # Normalize only. Installation resolves game roots and bootstrap EXEs separately.
    $item.FullName.TrimEnd('\')
}
function Test-TwmnWithin([string]$Root, [string]$Path) {
    $base = [IO.Path]::GetFullPath($Root).TrimEnd('\')
    $full = [IO.Path]::GetFullPath($Path)
    $full.Equals($base, [StringComparison]::OrdinalIgnoreCase) -or $full.StartsWith($base + '\', [StringComparison]::OrdinalIgnoreCase)
}
function Assert-TwmnPlainPath([string]$Path) {
    $item = [IO.Path]::GetFullPath($Path)
    while ($item) {
        if ((Test-Path -LiteralPath $item) -and ((Get-Item -LiteralPath $item -Force).Attributes -band [IO.FileAttributes]::ReparsePoint)) {
            throw (Get-TwmnString 'file.link' @($item))
        }
        $parent = [IO.Path]::GetDirectoryName($item)
        if ($parent -eq $item) { break }
        $item = $parent
    }
}
function Get-TwmnId([string]$Directory) {
    $hash = [Security.Cryptography.SHA256]::Create()
    try { ([BitConverter]::ToString($hash.ComputeHash($script:TwmnUtf8.GetBytes($Directory.ToUpperInvariant())))).Replace('-', '').Substring(0, 20).ToLowerInvariant() }
    finally { $hash.Dispose() }
}
function Copy-TwmnFile([string]$Source, [string]$Destination) {
    if ([IO.Path]::GetFullPath($Source).Equals([IO.Path]::GetFullPath($Destination), [StringComparison]::OrdinalIgnoreCase)) { return }
    Assert-TwmnPlainPath $Destination
    [void][IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($Destination))
    if ([IO.File]::Exists($Destination)) {
        $lock = [IO.File]::Open($Destination, [IO.FileMode]::Open, [IO.FileAccess]::ReadWrite, [IO.FileShare]::None)
        $lock.Dispose()
    }
    # Replace the file, not a shared inode. Never overwrite through a hard link.
    Publish-TwmnFile $Destination {param($temporary);[IO.File]::Copy($Source,$temporary,$false)} 'copy-file' $Source
}
function Get-TwmnDirectoryProcesses([string]$Directory,[switch]$Descendants) {
    Start-Sleep -Milliseconds 500
    $processes = @(Get-CimInstance Win32_Process -ErrorAction Stop | Where-Object {
        $_.ExecutablePath -and $(if($Descendants){Test-TwmnWithin $Directory $_.ExecutablePath}else{[IO.Path]::GetDirectoryName($_.ExecutablePath).Equals($Directory, [StringComparison]::OrdinalIgnoreCase)})
    })
    Start-Sleep -Milliseconds 500
    $processes
}
function Assert-TwmnIdle([string]$Directory) {
    $processes=@(Get-TwmnDirectoryProcesses $Directory)
    if ($processes.Count) { throw (Get-TwmnString 'target.running' @($Directory,($processes.ProcessId -join ','))) }
}
function Get-TwmnPe([string]$Path,[switch]$AllowNonPe) {
    $bytes = [IO.File]::ReadAllBytes($Path)
    if ($bytes.Length -lt 64 -or [BitConverter]::ToUInt16($bytes, 0) -ne 0x5A4D) {
        if($AllowNonPe){return $null}
        throw [IO.InvalidDataException]::new((Get-TwmnString 'pe.image' @($Path)))
    }
    $pe = [BitConverter]::ToInt32($bytes, 60)
    if ($pe -lt 0 -or $pe + 264 -gt $bytes.Length -or [BitConverter]::ToUInt32($bytes, $pe) -ne 0x4550) { throw [IO.InvalidDataException]::new((Get-TwmnString 'pe.header' @($Path))) }
    $machine = [BitConverter]::ToUInt16($bytes, $pe + 4)
    $sections = [BitConverter]::ToUInt16($bytes, $pe + 6)
    $optional = $pe + 24
    $size = [BitConverter]::ToUInt16($bytes, $pe + 20)
    $magic = [BitConverter]::ToUInt16($bytes, $optional)
    $directories = if ($magic -eq 0x20B) { $optional + 112 } elseif ($magic -eq 0x10B) { $optional + 96 } else { throw [IO.InvalidDataException]::new((Get-TwmnString 'pe.optional' @($Path))) }
    $sectionRows = @()
    for ($n = 0; $n -lt $sections; $n++) {
        $offset = $optional + $size + $n * 40
        if ($offset + 40 -gt $bytes.Length) { throw [IO.InvalidDataException]::new((Get-TwmnString 'pe.sections' @($Path))) }
        $sectionRows += [pscustomobject]@{ Rva = [BitConverter]::ToUInt32($bytes, $offset + 12); Size = [Math]::Max([BitConverter]::ToUInt32($bytes, $offset + 8), [BitConverter]::ToUInt32($bytes, $offset + 16)); Raw = [BitConverter]::ToUInt32($bytes, $offset + 20) }
    }
    $rvaOffset = { param([uint32]$Rva)
        foreach ($row in $sectionRows) { if ($Rva -ge $row.Rva -and $Rva -lt $row.Rva + $row.Size) { return [int]($row.Raw + $Rva - $row.Rva) } }
        throw [IO.InvalidDataException]::new((Get-TwmnString 'pe.rva' @($Rva,$Path)))
    }
    $ascii = { param([int]$Offset)
        if ($Offset -lt 0 -or $Offset -ge $bytes.Length) { throw [IO.InvalidDataException]::new((Get-TwmnString 'pe.bounds' @($Path))) }
        $end = $Offset
        while ($end -lt $bytes.Length -and $bytes[$end]) { $end++ }
        if ($end -eq $bytes.Length) { throw [IO.InvalidDataException]::new((Get-TwmnString 'pe.string' @($Path))) }
        [Text.Encoding]::ASCII.GetString($bytes, $Offset, $end - $Offset)
    }
    $exports = @(); $imports = @()
    $exportRva = [BitConverter]::ToUInt32($bytes, $directories)
    if ($exportRva) {
        $offset = & $rvaOffset $exportRva
        $count = [BitConverter]::ToUInt32($bytes, $offset + 24)
        $names = & $rvaOffset ([BitConverter]::ToUInt32($bytes, $offset + 32))
        for ($n = 0; $n -lt $count; $n++) { $exports += & $ascii (& $rvaOffset ([BitConverter]::ToUInt32($bytes, $names + $n * 4))) }
    }
    $importRva = [BitConverter]::ToUInt32($bytes, $directories + 8)
    if ($importRva) {
        $offset = & $rvaOffset $importRva
        while ($offset + 20 -le $bytes.Length -and [BitConverter]::ToUInt32($bytes, $offset + 12)) {
            $imports += & $ascii (& $rvaOffset ([BitConverter]::ToUInt32($bytes, $offset + 12)))
            $offset += 20
        }
    }
    [pscustomobject]@{ Machine = $machine; Exports = $exports; Imports = $imports; ReShade = $exports -contains 'ReShadeRegisterAddon' }
}
function Get-TwmnRecordPath([string]$Root, [string]$Directory) { Join-Path $Root ('Installations\' + (Get-TwmnId $Directory) + '\installation.json') }
function Resolve-TwmnPath([string]$Base, [string]$Value) {
    if ([IO.Path]::IsPathRooted($Value)) { [IO.Path]::GetFullPath($Value) } else { [IO.Path]::GetFullPath((Join-Path $Base $Value)) }
}
function Get-TwmnPayload([string]$Package) {
    if([IO.Directory]::Exists((Join-Path $Package 'resources\runtime'))){return Join-Path $Package 'resources\runtime'}
    if([IO.File]::Exists((Join-Path $Package 'package.json'))){return $Package}
    if([IO.Path]::GetFileName($Package) -ieq 'Setup' -and [IO.File]::Exists((Join-Path $Package 'resources\setup\Manage.ps1'))){
        return Join-Path ([IO.Path]::GetDirectoryName($Package)) 'Runtime\current'
    }
    Join-Path $Package 'resources\runtime'
}
function Get-TwmnManifestPath([string]$Package) {
    if([IO.File]::Exists((Join-Path $Package 'package.json'))){Join-Path $Package 'package.json'}
    else{Join-Path (Get-TwmnPayload $Package) 'package.json'}
}
function Get-TwmnPackage([string]$Package) {
    $manifest = Read-TwmnJson (Get-TwmnManifestPath $Package)
    $payload = Get-TwmnPayload $Package
    if ($manifest.format -ne 2 -or $manifest.version -notmatch '^\d+\.\d+\.\d+$' -or [string]$manifest.build -notmatch '^[1-9][0-9]*$' -or [long]$manifest.build -lt 1001 -or $manifest.release -cnotmatch '^(|final|beta[1-9][0-9]*)$' -or $manifest.dirty -isnot [bool]) { throw (Get-TwmnString 'package.manifest') }
    $required = @('addons/Twinmeleon.addon64', 'ngx-probe/Twinmeleon.NgxHost.exe', 'ngx-probe/TwinmeleonResources.addonfx', 'runtimes/reshade-6.8.0/Twinmeleon.ReShade.dll', 'compatibility/driver-info.bin')
    foreach ($name in $required) { if (@($manifest.files | Where-Object { $_.path -ceq $name }).Count -ne 1) { throw (Get-TwmnString 'package.entry' @($name)) } }
    foreach ($file in $manifest.files) {
        $path = [IO.Path]::GetFullPath((Join-Path $payload $file.path))
        if (!(Test-TwmnWithin $payload $path) -or $file.path -match '(^|[/\\])\.\.([/\\]|$)') { throw (Get-TwmnString 'package.path' @($file.path)) }
        if (!(Test-Path -LiteralPath $path -PathType Leaf)) { throw (Get-TwmnString 'package.missing' @($path)) }
        if ((Get-FileHash -LiteralPath $path -Algorithm SHA256).Hash -ine $file.sha256) { throw (Get-TwmnString 'package.changed' @($path)) }
    }
    foreach ($name in @($required[0], $required[1], $required[3])) {
        $peInfo = Get-TwmnPe (Join-Path $payload $name)
        if ($peInfo.Machine -ne 0x8664) { throw (Get-TwmnString 'package.x64' @($name)) }
        if ($name -like '*ReShade.dll' -and !$peInfo.ReShade) { throw (Get-TwmnString 'package.reshade') }
        if ($name -notlike '*ReShade.dll' -and @($peInfo.Imports | Where-Object { $_ -match '^(MSVCP|VCRUNTIME)' }).Count) { throw (Get-TwmnString 'package.runtime' @($name)) }
    }
    foreach($entry in @(@{role='addon';file=$required[0]},@{role='host';file=$required[1]})){
        $identity=Read-TwmnArtifactIdentity (Join-Path $payload $entry.file)
        if($identity.build -ne $manifest.componentBuilds.($entry.role)){throw (Get-TwmnString 'package.changed' @($entry.file))}
        if($identity.dirty -and !$manifest.dirty){throw (Get-TwmnString 'package.changed' @($entry.file))}
    }
    if([IO.Directory]::Exists((Join-Path $Package 'resources\runtime'))){
        foreach($file in $manifest.setupFiles){
            $path=[IO.Path]::GetFullPath((Join-Path $Package $file.path))
            if(!(Test-TwmnWithin $Package $path) -or ![IO.File]::Exists($path) -or (Get-FileHash -LiteralPath $path).Hash -ine $file.sha256){throw (Get-TwmnString 'package.changed' @($path))}
        }
    }
    $manifest
}
if(!(Get-Command Get-TwmnString -ErrorAction SilentlyContinue)){
    # Package tools import this module directly; use the same English catalogue.
    $localizationUtf8=[Text.UTF8Encoding]::new($false,$true)
    . ([scriptblock]::Create([IO.File]::ReadAllText((Join-Path $PSScriptRoot 'Localization.ps1'),$localizationUtf8)))
    Initialize-TwmnLanguage (Join-Path $PSScriptRoot '..\..\locales') 'en'
}
