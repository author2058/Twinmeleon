param([string]$Python='python',[int]$Jobs=2)
Set-StrictMode -Version Latest
$ErrorActionPreference='Stop'
$root=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
$source=Join-Path $root 'third_party/reshade'
$patch=Join-Path $PSScriptRoot 'reshade-runtime/packaged-desktop-input.patch'
$utf8=[Text.UTF8Encoding]::new($false)
. (Join-Path $PSScriptRoot 'experiment-storage.ps1')
$build=Get-ExperimentBuildDirectory $root 'deck-text-input' 'reshade'
$msbuild='C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\MSBuild\Current\Bin\MSBuild.exe'
Start-Sleep -Milliseconds 500
$revision=(& git -C $source rev-parse HEAD).Trim()
if($LASTEXITCODE -ne 0 -or $revision -ne '18deaa52de0c425a78b329e9cb3c497281cd00ec'){throw 'Unexpected ReShade source revision.'}
Start-Sleep -Milliseconds 500
& git -C $source diff --quiet
if($LASTEXITCODE -ne 0){throw 'ReShade has existing source changes; no patch was applied.'}
foreach($file in 'deps/fpng/src/fpng.h','deps/glad/glad/__main__.py','deps/utfcpp/source/utf8/unchecked.h'){
    if(![IO.File]::Exists((Join-Path $source $file))){throw 'Initialize the pinned ReShade source submodules before building.'}
}
$existingShaders=@(Get-ChildItem -LiteralPath (Join-Path $source 'res/shaders') -Filter '*.cso' -File | ForEach-Object {$_.FullName})
$generated=@(Join-Path $source 'res/version.h')
$newOutputs=@($generated|Where-Object {![IO.File]::Exists($_)})
$props=Join-Path $build 'build-paths.props'
$buildXml=[Security.SecurityElement]::Escape($build.Replace('\','/'))
[IO.File]::WriteAllText($props,@"
<Project xmlns="http://schemas.microsoft.com/developer/msbuild/2003">
  <PropertyGroup><OutDir>$buildXml/bin/</OutDir><IntDir>$buildXml/obj/`$(MSBuildProjectName)/</IntDir></PropertyGroup>
  <ItemDefinitionGroup><ClCompile><MultiProcessorCompilation>false</MultiProcessorCompilation></ClCompile></ItemDefinitionGroup>
</Project>
"@,$utf8)
$applied=$false
$previousLocation=Get-Location
try {
    Start-Sleep -Milliseconds 500
    & git -C $source apply --check $patch
    if($LASTEXITCODE -ne 0){throw 'The input fix does not apply to this ReShade revision.'}
    Start-Sleep -Milliseconds 500
    & git -C $source apply $patch
    if($LASTEXITCODE -ne 0){throw 'Cannot apply the ReShade input fix.'}
    $applied=$true
    if(![IO.File]::Exists((Join-Path $source 'deps/glad/target/src/gl.c'))){
        [xml]$project=[IO.File]::ReadAllText((Join-Path $source 'deps/glad.vcxproj'),$utf8)
        $properties=$project.Project.PropertyGroup
        $apis=@();$extensions=@()
        foreach($api in 'GL','WGL','Vulkan'){
            $apis+=@($properties|ForEach-Object {$_['Glad'+$api+'Version']}|Where-Object {$_})[0].InnerText
            $extensions+=@($properties|ForEach-Object {$_['Glad'+$api+'Extensions']}|Where-Object {$_})[0].InnerText.Split(';')
        }
        Set-Location (Join-Path $source 'deps/glad')
        Start-Sleep -Milliseconds 500
        # Use installed Jinja2/MarkupSafe sources; do not run upstream's implicit
        # pip install. The optional MarkupSafe native accelerator is unnecessary.
        & $Python (Join-Path $PSScriptRoot 'reshade-runtime/generate-glad.py') --out-path ./target --reproducible --api ($apis -join ',') --extensions ($extensions -join ',') c --mx
        if($LASTEXITCODE -ne 0){throw 'GLAD source generation failed; install the declared Python build dependencies.'}
    }
    Set-Location $source
    Start-Sleep -Milliseconds 500
    & $msbuild ReShade.vcxproj /t:Build /p:Configuration=Release /p:Platform=x64 ("/p:SolutionDir=$source\") ("/p:ForceImportBeforeCppTargets=$props") ("/m:$Jobs") /v:minimal /nologo
    if($LASTEXITCODE -ne 0){throw 'ReShade runtime build failed.'}
    $output=Join-Path $root 'build/reshade-runtime'
    [void][IO.Directory]::CreateDirectory($output)
    [IO.File]::Copy((Join-Path $build 'bin/ReShade64.dll'),(Join-Path $output 'Twinmeleon.ReShade.dll'),$true)
    $symbols=Join-Path $build 'bin/ReShade64.pdb'
    if([IO.File]::Exists($symbols)){[IO.File]::Copy($symbols,(Join-Path $output 'Twinmeleon.ReShade.pdb'),$true)}
    [IO.File]::WriteAllText((Join-Path $output 'source.json'),([ordered]@{
        createdAt=(Get-Date -Format 'yyyy-MM-dd HH:mm');source=$revision
        patch=(Get-FileHash -LiteralPath $patch).Hash.ToLowerInvariant()
        sha256=(Get-FileHash -LiteralPath (Join-Path $output 'Twinmeleon.ReShade.dll')).Hash.ToLowerInvariant()
    }|ConvertTo-Json),$utf8)
    Write-Output (Join-Path $output 'Twinmeleon.ReShade.dll')
} finally {
    Set-Location $previousLocation
    if($applied){
        Start-Sleep -Milliseconds 500
        & git -C $source apply --reverse $patch
        if($LASTEXITCODE -ne 0){throw 'Cannot reverse the owned ReShade input patch; source needs inspection.'}
    }
    foreach($file in $newOutputs){if([IO.File]::Exists($file)){Remove-Item -LiteralPath $file -ErrorAction Stop}}
    foreach($shader in @(Get-ChildItem -LiteralPath (Join-Path $source 'res/shaders') -Filter '*.cso' -File | Where-Object {$_.FullName -notin $existingShaders})){
        Remove-Item -LiteralPath $shader.FullName -ErrorAction Stop
    }
}
