param(
    [string]$ReShadeRuntime='', [string]$Output='', [switch]$Zip, [string]$ObsComponentDirectory=''
)
Set-StrictMode -Version Latest
$ErrorActionPreference='Stop'
$root=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
if(!$Output){$Output=Join-Path $root 'build\release-candidate'}
$Output=[IO.Path]::GetFullPath($Output)
if(!$ReShadeRuntime){
    $runtimeDirectory=Join-Path $root 'build\reshade-runtime'
    $ReShadeRuntime=Join-Path $runtimeDirectory 'Twinmeleon.ReShade.dll'
    $runtimeIdentity=Join-Path $runtimeDirectory 'source.json'
    if(Test-Path -LiteralPath $runtimeIdentity -PathType Leaf){
        $identity=Get-Content -LiteralPath $runtimeIdentity -Raw -Encoding UTF8 | ConvertFrom-Json
        if($identity.PSObject.Properties['patch'] -or $identity.PSObject.Properties['deviceIdentityPatch']){
            throw 'Rebuild the ReShade runtime from unmodified upstream source before packaging.'
        }
    }
}
. (Join-Path $root 'distribution\resources\setup\lib\Files.ps1')
. (Join-Path $root 'tools\build-identity.ps1')
. (Join-Path $root 'tools\package-archive.ps1')
if($Output -eq $root -or !(Test-TwmnWithin (Join-Path $root 'build') $Output)){throw 'Candidate output must be a dedicated directory under build.'}
Assert-TwmnPlainPath $Output
$components=[ordered]@{
    'addons/Twinmeleon.addon64'=(Join-Path $root 'build\bin\Twinmeleon.addon64')
    'ngx-probe/Twinmeleon.NgxHost.exe'=(Join-Path $root 'build\dual-nr-environment\ngx-probe\Twinmeleon.NgxHost.exe')
    'ngx-probe/TwinmeleonResources.addonfx'=(Join-Path $root 'tools\dual-nr\ngx-probe\TwinmeleonResources.addonfx')
    'runtimes/reshade-6.8.0/Twinmeleon.ReShade.dll'=$ReShadeRuntime
    'compatibility/driver-info.bin'=(Join-Path $root 'tools\dual-nr\ngx-probe\driver-compatibility\driver-info.bin')
}
foreach($source in $components.Values){if(!(Test-Path -LiteralPath $source -PathType Leaf)){throw "Required package input is missing: $source"}}
$payload=Join-Path $Output 'resources/runtime'
$oldSemanticEffect=Join-Path $payload 'ngx-probe/TwinmeleonResources.fx'
if([IO.File]::Exists($oldSemanticEffect)){Remove-Item -LiteralPath $oldSemanticEffect -ErrorAction Stop}
foreach($entry in $components.GetEnumerator()){Copy-TwmnFile $entry.Value (Join-Path $payload $entry.Key)}
$setupEntries=Get-TwmnSetupFiles
foreach($file in @(Get-ChildItem -LiteralPath (Join-Path $root 'distribution') -File -Recurse -Force)){
    $relative=$file.FullName.Substring((Join-Path $root 'distribution').Length).TrimStart('\')
    if($relative -notin $setupEntries){throw ('Undeclared distribution input: '+$relative)}
    Copy-TwmnFile $file.FullName (Join-Path $Output $relative)
}
foreach($file in Get-TwmnObsoleteSetupFiles){Remove-TwmnFile (Join-Path $Output $file)}
Copy-TwmnFile (Join-Path $root 'src\ui\assets\twinmeleon-tui-title.ansi') (Join-Path $Output 'resources\branding\twinmeleon-tui-title.ansi')
# The GPL receiver remains a separate OBS-loaded component. The internal
# catalog supplies fixed build inputs and is never copied into the product.
$obsDirectory=Join-Path $Output 'resources\components\obs-spout2'
$obsComponent=Read-TwmnJson (Join-Path $obsDirectory 'component.json')
Start-Sleep -Milliseconds 500
$common=(& git -C $root rev-parse --path-format=absolute --git-common-dir).Trim()
if($LASTEXITCODE -ne 0){throw 'Cannot locate the shared component store.'}
Start-Sleep -Milliseconds 500
$store=Join-Path ([IO.Path]::GetDirectoryName($common)) 'catalog\objects'
foreach($file in $obsComponent.files){
    $source=if($ObsComponentDirectory){Join-Path $ObsComponentDirectory $file.file}else{Join-Path $store ($file.sha256+'\'+$file.originalFileName)}
    if(![IO.File]::Exists($source) -or (Get-FileHash -LiteralPath $source).Hash -ine $file.sha256){throw ('Missing or changed OBS component build input: '+$source)}
    Copy-TwmnFile $source (Join-Path $obsDirectory $file.file)
}
. (Join-Path $root 'distribution\resources\setup\lib\ObsSpout.ps1')
[void](Get-TwmnObsSpoutBundle $Output)
# Preserve the licensed dependencies' actual notice files, not internal docs or
# plugin/model archives. ReShade's third-party header notices are included too.
$licenses=[ordered]@{
    'Twinmeleon.txt'=(Join-Path $root 'LICENSE')
    'Twinmeleon-NOTICE.txt'=(Join-Path $root 'NOTICE')
    'ReShade.txt'=(Join-Path $root 'third_party\reshade\LICENSE.md')
    'ImGui.txt'=(Join-Path $root 'third_party\reshade\deps\imgui\LICENSE.txt')
    'MinHook-HDE.txt'=(Join-Path $root 'third_party\reshade\deps\minhook\LICENSE.txt')
    'Spout.txt'=(Join-Path $root 'third_party\spout2\LICENSE')
    'spdlog.txt'=(Join-Path $root 'third_party\spdlog\LICENSE')
    'AMD-FFX-API.txt'=(Join-Path $root 'docs\legal\amd-ffx-api-notice.txt')
    'fpng.txt'=(Join-Path $root 'docs\legal\fpng-notice.txt')
}
foreach($entry in $licenses.GetEnumerator()){Copy-TwmnFile $entry.Value (Join-Path $payload ('LICENSES\'+$entry.Key))}
$depRoot=Join-Path $root 'third_party\reshade\deps'
foreach($file in @(Get-ChildItem -LiteralPath $depRoot -File -Recurse | Where-Object {$_.Name -match '^(LICENSE|LICENCE|COPYING)(\.|$)' -and $_.FullName -notmatch '[\\/]\.git[\\/]'})){
    $relative=$file.FullName.Substring($depRoot.Length).TrimStart('\')
    Copy-TwmnFile $file.FullName (Join-Path $payload ('LICENSES\ReShade-deps\'+$relative))
}
$notice=@'
Twinmeleon - third-party notices
Twinmeleon's own code: Apache License 2.0. See resources/runtime/LICENSES/Twinmeleon.txt and Twinmeleon-NOTICE.txt. Third-party components retain their own licenses.
After installation, runtime licenses are also available in %LOCALAPPDATA%/Twinmeleon/Runtime/current/LICENSES.
ReShade 6.8.0: Copyright Patrick Mours; BSD-3-Clause runtime, BSD/MIT public API. See resources/runtime/LICENSES/ReShade.txt and resources/runtime/LICENSES/ReShade-deps.
Dear ImGui: Copyright Omar Cornut; MIT. See resources/runtime/LICENSES/ImGui.txt.
MinHook/HDE: BSD and accompanying notices. See resources/runtime/LICENSES/MinHook-HDE.txt.
Spout2: Copyright Leading Edge Pty. Ltd.; BSD-2-Clause. See resources/runtime/LICENSES/Spout.txt.
spdlog: Copyright Gabi Melman; MIT. See resources/runtime/LICENSES/spdlog.txt.
AMD FidelityFX API declaration reference: MIT. See resources/runtime/LICENSES/AMD-FFX-API.txt. No FidelityFX SDK library is included.
Local game discovery includes adapted MIT-licensed code from WindowsGameExport (John Ray) and PlayniteExtensions (Josef Nemec). Copyright and the full MIT license are included in resources/setup/lib/GameLibraries.ps1.
Windows system libraries and installed fonts are not redistributed.
OBS Spout2 Plugin 1.15.0: Copyright Off World Live Ltd; independent GPL v2 component, loaded by OBS. Official binaries, complete corresponding source and licenses are in resources/components/obs-spout2. Twinmeleon's proprietary terms do not restrict rights granted by those licenses.
No NVIDIA driver, NGX/DLSS SDK library, model, OptiScaler/RenoDX plugin, game or OBS Studio binary is included.
'@
Write-TwmnText (Join-Path $Output 'THIRD_PARTY_NOTICES.txt') ($notice+"`n")
$files=@(Get-ChildItem -LiteralPath $payload -File -Recurse | Sort-Object FullName | ForEach-Object {
    [pscustomobject]@{path=$_.FullName.Substring($payload.Length).TrimStart('\').Replace('\','/');sha256=(Get-FileHash -LiteralPath $_.FullName -Algorithm SHA256).Hash.ToLowerInvariant();bytes=$_.Length}
})
# Read the existing product default before freezing assembly metadata.
$panelSource=Read-TwmnText (Join-Path $root 'src\ui\unified_panel.hpp')
$panelDefault=[regex]::Match($panelSource,'key_binding\s+panel_key\s*\{\s*VK_F(?<number>\d+)\s*,\s*(?<modifiers>\d+)\s*\}')
if(!$panelDefault.Success){throw 'Cannot extract the default panel shortcut from panel_state.'}
$panelShortcut=[ordered]@{key=(111+[int]$panelDefault.Groups['number'].Value);modifiers=[uint32]$panelDefault.Groups['modifiers'].Value}
$baseVersion=(Read-TwmnJson (Join-Path $root 'version.json')).version
$setupFiles=@(foreach($relative in Get-TwmnSetupFiles){
    $path=Join-Path $Output $relative
    [pscustomobject]@{path=$relative.Replace('\','/');sha256=(Get-FileHash -LiteralPath $path).Hash.ToLowerInvariant();bytes=(Get-Item -LiteralPath $path).Length}
})
$hash=[Security.Cryptography.SHA256]::Create()
try{$fingerprint=([BitConverter]::ToString($hash.ComputeHash($script:TwmnUtf8.GetBytes((@($baseVersion,($panelShortcut|ConvertTo-Json -Compress))+@($files|ForEach-Object {$_.path+':'+$_.sha256})+@($setupFiles|ForEach-Object {$_.path+':'+$_.sha256})) -join "`n")))).Replace('-','').ToLowerInvariant()}
finally{$hash.Dispose()}
$addonIdentity=Read-TwmnArtifactIdentity $components['addons/Twinmeleon.addon64']
$hostIdentity=Read-TwmnArtifactIdentity $components['ngx-probe/Twinmeleon.NgxHost.exe']
$identity=Get-TwmnPackageBuild $root $fingerprint $addonIdentity $hostIdentity
$manifest=[ordered]@{format=2;version=$identity.version;build=$identity.build;release='';commit=$identity.commit;dirty=$identity.dirty;createdAt=$identity.createdAt;architecture='x64';componentBuilds=[ordered]@{addon=$addonIdentity.build;host=$hostIdentity.build};panelShortcut=$panelShortcut;files=$files;setupFiles=$setupFiles;optionalComponents=@([ordered]@{id=$obsComponent.id;version=$obsComponent.version;manifestSha256=(Get-FileHash -LiteralPath (Join-Path $obsDirectory 'component.json')).Hash.ToLowerInvariant()})}
Write-TwmnJson (Join-Path $Output 'package.json') $manifest
[void](Get-TwmnPackage $Output)
Assert-TwmnPackageLayout $Output $manifest
if($Zip){
    $archive=Join-Path $script:TmlnPackageArchiveDirectory ('Twinmeleon-'+(Get-TwmnBuildLabel $identity)+'.zip')
    Write-TwmnPackageArchive $Output $archive $manifest
}
[pscustomobject]@{directory=$Output;version=$identity.version;build=$identity.build;archive=$(if($Zip){$archive}else{''});payloadBytes=($files | Measure-Object bytes -Sum).Sum;fileCount=$files.Count}
