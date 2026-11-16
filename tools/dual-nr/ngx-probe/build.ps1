param(
    [string]$ReShadeRoot = '',
    [string]$MinHookRoot = '',
    [string]$OutputDirectory = '',
    [switch]$HostOnly,
    [switch]$LinkMap,
    [switch]$ParameterTest,
    [switch]$PackageTest,
    [switch]$EnvironmentUsageTest,
    [switch]$RuntimeTest,
    [switch]$ObjectTest,
    [switch]$TraceTest,
    [switch]$ObserverExitTest,
    [switch]$ResourceTest,
    [switch]$BindingArrayTest,
    [switch]$ReplayTablesTest,
    [switch]$DemandTest,
    [switch]$DxilTest,
    [switch]$CallbackTest,
    [switch]$SourceEntryTest,
    [switch]$HostApiTest,
    [switch]$FgCapabilityTest,
    [switch]$AudienceFgTest,
    [switch]$AudienceSharingTest,
    [switch]$PanelSnapshotTest,
    [switch]$ControlTest,
    [switch]$ProcessStopTest,
    [switch]$StartupPriorityTest,
    [switch]$ShutdownTest
)
Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
$root = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..\..\..'))
. (Join-Path $root 'tools/experiment-storage.ps1')
$utf8 = [Text.UTF8Encoding]::new($false, $true)
[Console]::OutputEncoding = $utf8
$OutputEncoding = $utf8
Start-Sleep -Milliseconds 500
$top = & git -C $root rev-parse --show-toplevel
if ($LASTEXITCODE -ne 0 -or $top -ne $root.Replace('\', '/')) { throw 'Unexpected Git worktree' }
# Build the checkout that owns this script; a development branch name is not a
# build dependency. The pinned source dependencies belong to the same checkout.
if (!$ReShadeRoot) { $ReShadeRoot = Join-Path $root 'third_party\reshade' }
$defaultOutput = Join-Path $root 'build\dual-nr-environment\ngx-probe'
$output = if($OutputDirectory) { [IO.Path]::GetFullPath($OutputDirectory) } else { $defaultOutput }
$productOutput = if($OutputDirectory) { $output } else { Join-Path $root 'build\bin' }
$intermediate = Get-ExperimentBuildDirectory $root 'dual-nr' 'ngx-probe'
if (!$MinHookRoot) { $MinHookRoot = Join-Path $ReShadeRoot 'deps\minhook' }
Start-Sleep -Milliseconds 500
[void][IO.Directory]::CreateDirectory($output)
$msvc = 'C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Tools\MSVC\14.44.35207'
$sdk = 'C:\Program Files (x86)\Windows Kits\10'
$include = @((Join-Path $msvc 'include'), (Join-Path $sdk 'Include\10.0.26100.0\ucrt'),
    (Join-Path $sdk 'Include\10.0.26100.0\shared'), (Join-Path $sdk 'Include\10.0.26100.0\um'), (Join-Path $sdk 'Include\10.0.26100.0\winrt'),
    (Join-Path $ReShadeRoot 'include'), (Join-Path $ReShadeRoot 'deps\imgui'), (Join-Path $MinHookRoot 'include'))
$libraries = @((Join-Path $msvc 'lib\x64'), (Join-Path $sdk 'Lib\10.0.26100.0\ucrt\x64'), (Join-Path $sdk 'Lib\10.0.26100.0\um\x64'))
$compiler = Join-Path $msvc 'bin\Hostx64\x64\cl.exe'
if($ControlTest) {
    $testExe=Join-Path $output 'RuntimeControlTest.exe'
    $arguments=@('/nologo','/std:c++20','/O2','/EHsc','/MT','/W4','/WX','/utf-8')+@($include|ForEach-Object{'/I'+$_})+
        @((Join-Path $root 'tests/runtime_control_tests.cpp'),('/Fo'+(Join-Path $intermediate 'runtime_control_tests.obj')),'/link')+
        @($libraries|ForEach-Object{'/LIBPATH:'+$_})+@('/OUT:'+$testExe)
    Start-Sleep -Milliseconds 500
    & $compiler @arguments
    if($LASTEXITCODE -ne 0){throw 'Runtime control test build failed'}
    Start-Sleep -Milliseconds 500
    & $testExe
    if($LASTEXITCODE -ne 0){throw 'Runtime control test failed'}
    return
}
if($AudienceFgTest) {
    $testExe=Join-Path $output 'AudienceFgInputsTest.exe'
    $arguments=@('/nologo','/std:c++20','/O2','/EHsc','/MT','/W4','/WX','/utf-8')+@($include|ForEach-Object{'/I'+$_})+
        @((Join-Path $root 'tests/audience_fg_inputs_tests.cpp'),('/Fo'+(Join-Path $intermediate 'audience_fg_inputs_tests.obj')),'/link')+
        @($libraries|ForEach-Object{'/LIBPATH:'+$_})+@('/OUT:'+$testExe)
    Start-Sleep -Milliseconds 500
    & $compiler @arguments
    if($LASTEXITCODE -ne 0){throw 'Audience FG input test build failed'}
    Start-Sleep -Milliseconds 500
    & $testExe
    if($LASTEXITCODE -ne 0){throw 'Audience FG input test failed'}
    return
}
if($PanelSnapshotTest) {
    $objects=Join-Path $intermediate 'panel-snapshot';[void][IO.Directory]::CreateDirectory($objects)
    $sources=@((Join-Path $root 'tests/panel_draw_snapshot_tests.cpp'))+
        @('imgui.cpp','imgui_draw.cpp','imgui_widgets.cpp','imgui_tables.cpp' | ForEach-Object {Join-Path $ReShadeRoot ('deps/imgui/'+$_)})
    $exe=Join-Path $output 'PanelSnapshotTest.exe'
    $arguments=@('/nologo','/std:c++20','/O2','/EHsc','/MT','/utf-8')+@($include|ForEach-Object{'/I'+$_})+
        @('/Fo'+$objects+'\')+$sources+@('/link')+@($libraries|ForEach-Object{'/LIBPATH:'+$_})+
        @('user32.lib','imm32.lib','dwmapi.lib','gdi32.lib','dwrite.lib','ole32.lib','windowscodecs.lib',('/OUT:'+$exe))
    Start-Sleep -Milliseconds 500
    & $compiler @arguments
    if($LASTEXITCODE -ne 0){throw 'Panel draw snapshot test build failed'}
    Start-Sleep -Milliseconds 500
    & $exe
    if($LASTEXITCODE -ne 0){throw 'Panel draw snapshot test failed'}
    exit
}
if($DemandTest) {
    $msbuild='C:/Program Files (x86)/Microsoft Visual Studio/2022/BuildTools/MSBuild/Current/Bin/MSBuild.exe'
    Start-Sleep -Milliseconds 500
    $productArguments=@((Join-Path $root 'src/backends/reshade/Twinmeleon.ReShade.vcxproj'),'/p:Configuration=Release','/p:Platform=x64','/m','/v:minimal','/nologo')
    if($OutputDirectory){$productArguments+=('/p:OutDir='+$productOutput+'\')}
    & $msbuild @productArguments
    if($LASTEXITCODE -ne 0){throw 'Product build for downstream demand tests failed'}
    $testOutput=Join-Path $root 'build/tests';[void][IO.Directory]::CreateDirectory($testOutput)
    $productObjects=@(Get-ChildItem -LiteralPath (Join-Path $root 'Temp/product/build/reshade/Release') -Filter '*.obj' |
        Where-Object BaseName -NotIn @('addon','observer','addon_entry') | ForEach-Object FullName)
    foreach($name in @('d3d12_replay_branch_demand_tests','d3d12_downstream_demand_gpu_tests','d3d12_replay_swapchain_lifetime_tests')) {
        $testExe=Join-Path $testOutput ($name+'.exe')
        $arguments=@('/nologo','/std:c++20','/O2','/EHsc','/MT','/W4','/utf-8')+@($include|ForEach-Object{'/I'+$_})+
            @((Join-Path $root ('tests/'+$name+'.cpp')),('/Fo'+(Join-Path $intermediate ($name+'.obj'))))
        if($name -ne 'd3d12_replay_branch_demand_tests'){$arguments+=$productObjects}
        $arguments+=@('/link','/LTCG','/OPT:REF','/INCREMENTAL:NO')+@($libraries|ForEach-Object{'/LIBPATH:'+$_})+
            @('d3d12.lib','d3d11.lib','dxgi.lib','dxguid.lib','d3dcompiler.lib','user32.lib','gdi32.lib','bcrypt.lib','advapi32.lib',('/OUT:'+$testExe))
        Start-Sleep -Milliseconds 500
        & $compiler @arguments
        if($LASTEXITCODE -ne 0){throw ('Downstream demand test build failed: '+$name)}
        Start-Sleep -Milliseconds 500
        & $testExe
        if($LASTEXITCODE -ne 0){throw ('Downstream demand test failed: '+$name)}
    }
    return
}
if($EnvironmentUsageTest) {
    $testExe=Join-Path $output 'environment_usage_test.exe'
    $arguments=@('/nologo','/std:c++20','/O2','/EHsc','/MD','/W4','/WX','/utf-8')+@($include|ForEach-Object{'/I'+$_})
    $arguments+=@((Join-Path $PSScriptRoot 'environment_usage_test.cpp'),('/Fo'+(Join-Path $intermediate 'environment_usage_test.obj')),'/link')+@($libraries|ForEach-Object{'/LIBPATH:'+$_})+@('/OUT:'+$testExe)
    Start-Sleep -Milliseconds 500
    & $compiler @arguments
    if($LASTEXITCODE -ne 0){throw 'Environment usage test build failed'}
    Start-Sleep -Milliseconds 500
    & $testExe (Join-Path $intermediate 'environment-usage-fixtures')
    if($LASTEXITCODE -ne 0){throw 'Environment usage test failed'}
    return
}
if($BindingArrayTest) {
    $testExe=Join-Path $output 'binding_array_storage_test.exe'
    $arguments=@('/nologo','/std:c++20','/O2','/EHsc','/MD','/W4','/WX','/utf-8')+@($include|ForEach-Object{'/I'+$_})
    $arguments+=@((Join-Path $PSScriptRoot 'binding_array_storage_test.cpp'),('/Fo'+(Join-Path $intermediate 'binding_array_storage_test.obj')),'/link')+@($libraries|ForEach-Object{'/LIBPATH:'+$_})+@('/OUT:'+$testExe)
    Start-Sleep -Milliseconds 500
    & $compiler @arguments
    if($LASTEXITCODE -ne 0){throw 'Binding array storage test build failed'}
    Start-Sleep -Milliseconds 500
    & $testExe
    if($LASTEXITCODE -ne 0){throw 'Binding array storage test failed'}
    return
}
if($ReplayTablesTest) {
    $testDirectory=Join-Path $root 'build/tests'
    [void][IO.Directory]::CreateDirectory($testDirectory)
    foreach($name in @('d3d12_replay_table_updates','d3d12_command_context_identity','d3d12_replay_borrow','d3d12_descriptor_versions','d3d12_descriptor_copy_batch','d3d12_downstream_view','d3d12_cpu_table_heap_pool')) {
        $testExe=Join-Path $testDirectory ($name+'_tests.exe')
        $testArguments=@('/nologo','/std:c++20','/EHsc','/MD','/W4','/WX','/utf-8')+@($include|ForEach-Object{'/I'+$_})
        $testArguments+=@((Join-Path $root ('tests/'+$name+'_tests.cpp')),('/Fo'+(Join-Path $intermediate ($name+'_tests.obj'))),'/link')+@($libraries|ForEach-Object{'/LIBPATH:'+$_})+@('/OUT:'+$testExe)
        Start-Sleep -Milliseconds 500
        & $compiler @testArguments
        if($LASTEXITCODE -ne 0){throw "Replay table contract build failed: $name"}
        Start-Sleep -Milliseconds 500
        & $testExe
        if($LASTEXITCODE -ne 0){throw "Replay table contract failed: $name"}
    }
    return
}
if($DxilTest) {
    $testExe=Join-Path $output 'dxil_resource_bindings_test.exe'
    $arguments=@('/nologo','/std:c++20','/EHsc','/MD','/W4','/WX','/utf-8')+@($include|ForEach-Object{'/I'+$_})
    $arguments+=@((Join-Path $PSScriptRoot 'dxil_resource_bindings_test.cpp'),('/Fo'+(Join-Path $intermediate 'dxil_resource_bindings_test.obj')),'/link')+@($libraries|ForEach-Object{'/LIBPATH:'+$_})+@('/OUT:'+$testExe)
    Start-Sleep -Milliseconds 500
    & $compiler @arguments
    if($LASTEXITCODE -ne 0){throw 'DXIL binding test build failed'}
    $dxc=Join-Path $sdk 'bin/10.0.26100.0/x64/dxc.exe'
    $source=Join-Path $PSScriptRoot 'dxil_resource_bindings_test.hlsl'
    $compute=Join-Path $intermediate 'binding-compute.dxil'
    $vertex=Join-Path $intermediate 'binding-vertex.dxil'
    Start-Sleep -Milliseconds 500
    & $dxc -T cs_6_0 -E main -Qstrip_reflect -Fo $compute $source
    if($LASTEXITCODE -ne 0){throw 'Stripped compute fixture compile failed'}
    Start-Sleep -Milliseconds 500
    & $dxc -T vs_6_0 -E main -D EMPTY_VERTEX=1 -Qstrip_reflect -Fo $vertex $source
    if($LASTEXITCODE -ne 0){throw 'Resource-free vertex fixture compile failed'}
    Start-Sleep -Milliseconds 500
    & $testExe $compute $vertex
    if($LASTEXITCODE -ne 0){throw 'DXIL binding format or compiled fixture test failed'}
    return
}
if($StartupPriorityTest) {
    $testExe=Join-Path $output 'startup_thread_priority_test.exe'
    $testArguments=@('/nologo','/std:c++20','/EHsc','/MD','/W4','/WX','/utf-8')+@($include|ForEach-Object{'/I'+$_})
    $testArguments+=@((Join-Path $PSScriptRoot 'startup_thread_priority_test.cpp'),('/Fo'+(Join-Path $intermediate 'startup_thread_priority_test.obj')),'/link')+@($libraries|ForEach-Object{'/LIBPATH:'+$_})+@('/OUT:'+$testExe)
    Start-Sleep -Milliseconds 500
    & $compiler @testArguments
    if($LASTEXITCODE -ne 0){throw 'Startup thread priority test build failed'}
    Start-Sleep -Milliseconds 500
    & $testExe
    if($LASTEXITCODE -ne 0){throw 'Startup thread priority test failed'}
    return
}
if($ProcessStopTest) {
    $testArguments=@('/nologo','/std:c++20','/EHsc','/MD','/W4','/utf-8')+@($include|ForEach-Object{'/I'+$_})
    $testArguments+=@((Join-Path $PSScriptRoot 'managed_process_stop_test.cpp'),('/Fo'+(Join-Path $intermediate 'managed_process_stop_test.obj')),'/link')+@($libraries|ForEach-Object{'/LIBPATH:'+$_})+@('/OUT:'+(Join-Path $output 'managed_process_stop_test.exe'))
    Start-Sleep -Milliseconds 500
    & $compiler @testArguments
    if($LASTEXITCODE -ne 0){throw 'Managed process stop test build failed'}
    Start-Sleep -Milliseconds 500
    & (Join-Path $output 'managed_process_stop_test.exe')
    if($LASTEXITCODE -ne 0){throw 'Managed process stop test failed'}
    return
}
# Existing standalone test fixtures use /MD. The shipped host and every object
# it links use /MT together; no VC++ redistributable is needed by our product.
$productHost = !($ParameterTest -or $PackageTest -or $RuntimeTest -or $ObjectTest -or $TraceTest -or $ResourceTest -or $AudienceSharingTest -or $CallbackTest -or $SourceEntryTest -or $HostApiTest -or $FgCapabilityTest -or $ProcessStopTest -or $ShutdownTest)
$runtimeFlag = if($productHost){'/MT'}else{'/MD'}
$buildContextFile=''
if($productHost){
    . (Join-Path $root 'tools/build-identity.ps1')
    $buildIdentity=New-TwmnBuildIdentity $root (Get-TwmnBuildContext $root)
    $buildContextFile=Join-Path $intermediate 'product-build-context.json'
    Write-TwmnBuildJson $buildContextFile $buildIdentity
}
$loggingObject = & (Join-Path $PSScriptRoot '..\build-logging.ps1') -Root $root -Output $intermediate -Compiler $compiler -Include $include -Runtime $runtimeFlag.Substring(1)
if($ShutdownTest) {
    $testArguments=@('/nologo','/std:c++20','/EHsc','/MD','/W4','/utf-8')+@($include|ForEach-Object{'/I'+$_})
    $testArguments+=@((Join-Path $PSScriptRoot 'shutdown_diagnostics_test.cpp'),('/Fo'+(Join-Path $intermediate 'shutdown_diagnostics_test.obj')),$loggingObject,'/link')+@($libraries|ForEach-Object{'/LIBPATH:'+$_})+@('user32.lib',('/OUT:'+(Join-Path $output 'shutdown_diagnostics_test.exe')))
    Start-Sleep -Milliseconds 500
    & $compiler @testArguments
    if($LASTEXITCODE -ne 0){throw 'Shutdown diagnostics test build failed'}
    Start-Sleep -Milliseconds 500
    & (Join-Path $output 'shutdown_diagnostics_test.exe') (Join-Path $intermediate 'diagnostic-tests')
    if($LASTEXITCODE -ne 0){throw 'Shutdown diagnostics test failed'}
    return
}
if($TraceTest) {
    $traceArguments=@('/nologo','/std:c++20','/EHsc','/MD','/W4','/utf-8')+@($include|ForEach-Object{'/I'+$_})
    $traceArguments+=@((Join-Path $PSScriptRoot 'diagnostic_logging_test.cpp'),('/Fo'+(Join-Path $intermediate 'diagnostic_logging_test.obj')),$loggingObject,'/link')+@($libraries|ForEach-Object{'/LIBPATH:'+$_})+@('/OUT:'+(Join-Path $output 'diagnostic_logging_test.exe'))
    Start-Sleep -Milliseconds 500
    & $compiler @traceArguments
    if($LASTEXITCODE -ne 0){throw 'Diagnostic logging test build failed'}
    Start-Sleep -Milliseconds 500
    & (Join-Path $output 'diagnostic_logging_test.exe')
    if($LASTEXITCODE -ne 0){throw 'Diagnostic logging test failed'}
    # The shipped host uses static CRT. Its allocating TLS must remain lazy
    # when an imported injection DLL starts a thread before the CRT entry.
    $startupLogging=& (Join-Path $PSScriptRoot '..\build-logging.ps1') -Root $root -Output $intermediate -Compiler $compiler -Include $include -Runtime MT
    $startupArguments=@('/nologo','/std:c++20','/EHsc','/MT','/O2','/W4','/utf-8')+@($include|ForEach-Object{'/I'+$_})
    $startupArguments+=@((Join-Path $PSScriptRoot 'logging_thread_startup_test.cpp'),('/Fo'+(Join-Path $intermediate 'logging_thread_startup_test.obj')),$startupLogging,'/link','/ENTRY:LoggingThreadStartup','/SUBSYSTEM:CONSOLE')+@($libraries|ForEach-Object{'/LIBPATH:'+$_})
    $startupArguments+=@('kernel32.lib','user32.lib','libcmt.lib','libvcruntime.lib','libucrt.lib',('/OUT:'+(Join-Path $output 'logging_thread_startup_test.exe')))
    Start-Sleep -Milliseconds 500
    & $compiler @startupArguments
    if($LASTEXITCODE -ne 0){throw 'Logging thread startup test build failed'}
    Start-Sleep -Milliseconds 500
    & (Join-Path $output 'logging_thread_startup_test.exe')
    if($LASTEXITCODE -ne 0){throw 'Logging thread startup test failed'}
}
if($TraceTest -or $ObserverExitTest) {
    if(!$TraceTest){$startupLogging=$loggingObject}
    # Conversely, DLL detach may call public hooks after the /MT CRT has ended.
    # Exercise the real observer, not a substitute writer or exception handler.
    $exitFixture=Join-Path $output 'observer_exit_lifetime_fixture.dll'
    $exitArguments=@('/nologo','/std:c++20','/EHsc','/MT','/O2','/W4','/utf-8')+@($include|ForEach-Object{'/I'+$_})
    $fixtureArguments=$exitArguments+@('/LD',(Join-Path $PSScriptRoot 'observer_exit_lifetime_fixture.cpp'),('/Fo'+(Join-Path $intermediate 'observer_exit_lifetime_fixture.obj')),'/link')+@($libraries|ForEach-Object{'/LIBPATH:'+$_})+@(('/OUT:'+$exitFixture),('/IMPLIB:'+(Join-Path $intermediate 'observer_exit_lifetime_fixture.lib')))
    Start-Sleep -Milliseconds 500
    & $compiler @fixtureArguments
    if($LASTEXITCODE -ne 0){throw 'Observer exit fixture build failed'}
    $exitTest=Join-Path $output 'observer_exit_lifetime_test.exe'
    $exitArguments+=@((Join-Path $PSScriptRoot 'observer_exit_lifetime_test.cpp'),('/Fo'+(Join-Path $intermediate 'observer_exit_lifetime_test.obj')),$startupLogging,'/link')+@($libraries|ForEach-Object{'/LIBPATH:'+$_})+@('user32.lib','d3d12.lib','version.lib','bcrypt.lib',('/OUT:'+$exitTest))
    Start-Sleep -Milliseconds 500
    & $compiler @exitArguments
    if($LASTEXITCODE -ne 0){throw 'Observer exit lifetime test build failed'}
    foreach($mode in @('cli','early','late')) {
        Start-Sleep -Milliseconds 500
        $rows=@(& $exitTest $exitFixture $mode)
        if($LASTEXITCODE -ne 0){throw ('Observer exit lifetime test failed: '+$mode)}
        $subscriptions=@($rows|Where-Object{$_ -like '*"event":"host_event_subscription"*'}).Count
        $expected=if($mode -eq 'early'){2}else{1}
        if($subscriptions -ne $expected){throw ('Observer log lifetime mismatch: '+$mode)}
        if($mode -ne 'cli' -and !($rows|Where-Object{$_ -like '*"observerExitLifetime":true*'})){throw ('Observer detach result missing: '+$mode)}
        $rows|Write-Output
    }
    return
}
if($PackageTest) {
    $packageArguments=@('/nologo','/std:c++20','/EHsc','/MD','/W4','/utf-8')+@($include|ForEach-Object{'/I'+$_})
    $packageArguments+=@((Join-Path $PSScriptRoot 'package_inspection_test.cpp'),('/Fo'+(Join-Path $intermediate 'package_inspection_test.obj')),$loggingObject,'/link')+@($libraries|ForEach-Object{'/LIBPATH:'+$_})+@('/OUT:'+(Join-Path $output 'package_inspection_test.exe'))
    Start-Sleep -Milliseconds 500
    & $compiler @packageArguments
    if($LASTEXITCODE -ne 0){throw 'Package inspection test build failed'}
    Start-Sleep -Milliseconds 500
    & (Join-Path $output 'package_inspection_test.exe') $output
    if($LASTEXITCODE -ne 0){throw 'Package inspection test failed'}
    return
}
if($ParameterTest) {
    $parameterArguments=@('/nologo','/std:c++20','/EHsc','/MD','/W4','/utf-8')+@($include|ForEach-Object{'/I'+$_})
    $parameterArguments+=@((Join-Path $PSScriptRoot 'parameter_observer_test.cpp'),('/Fo'+(Join-Path $intermediate 'parameter_observer_test.obj')),$loggingObject,'/link')+@($libraries|ForEach-Object{'/LIBPATH:'+$_})+@('/OUT:'+(Join-Path $output 'parameter_observer_test.exe'))
    Start-Sleep -Milliseconds 500
    & $compiler @parameterArguments
    if($LASTEXITCODE -ne 0){throw 'Public parameter observation test build failed'}
    Start-Sleep -Milliseconds 500
    & (Join-Path $output 'parameter_observer_test.exe')
    if($LASTEXITCODE -ne 0){throw 'Public parameter observation test failed'}
    return
}
$objects = foreach ($source in @('src\buffer.c', 'src\hook.c', 'src\trampoline.c', 'src\hde\hde64.c')) {
    $object = Join-Path $intermediate ([IO.Path]::GetFileNameWithoutExtension($source) + '.obj')
    $cargs = @('/nologo', '/TC', '/c', $runtimeFlag, '/W4', '/utf-8') + @($include | ForEach-Object { '/I' + $_ })
    $cargs += @((Join-Path $MinHookRoot $source), ('/Fo' + $object))
    Start-Sleep -Milliseconds 500
    & $compiler @cargs | Out-Host
    if ($LASTEXITCODE -ne 0) { throw "MinHook source build failed: $source ($LASTEXITCODE)" }
    $object
}
if($FgCapabilityTest) {
    $testExe=Join-Path $output 'host_fg_capabilities_test.exe'
    $fixture=Join-Path $intermediate 'fg-capability-provider.custom'
    $fixtureArguments=@('/nologo','/std:c++20','/O2','/EHsc','/MD','/W4','/WX','/utf-8','/LD')+@($include|ForEach-Object{'/I'+$_})
    $fixtureArguments+=@((Join-Path $PSScriptRoot 'host_fg_capabilities_fixture.cpp'),('/Fo'+(Join-Path $intermediate 'host_fg_capabilities_fixture.obj')),'/link')+@($libraries|ForEach-Object{'/LIBPATH:'+$_})+@(('/OUT:'+$fixture),('/IMPLIB:'+(Join-Path $intermediate 'host_fg_capabilities_fixture.lib')))
    Start-Sleep -Milliseconds 500
    & $compiler @fixtureArguments
    if($LASTEXITCODE -ne 0){throw 'Host FG capability fixture build failed'}
    $arguments=@('/nologo','/std:c++20','/O2','/EHsc','/MD','/W4','/WX','/utf-8')+@($include|ForEach-Object{'/I'+$_})
    $arguments+=@((Join-Path $PSScriptRoot 'host_fg_capabilities_test.cpp'),('/Fo'+(Join-Path $intermediate 'host_fg_capabilities_test.obj')),$loggingObject)+$objects+@('/link')+@($libraries|ForEach-Object{'/LIBPATH:'+$_})+@('/OUT:'+$testExe)
    Start-Sleep -Milliseconds 500
    & $compiler @arguments
    if($LASTEXITCODE -ne 0){throw 'Host FG capability test build failed'}
    Start-Sleep -Milliseconds 500
    & $testExe $fixture
    if($LASTEXITCODE -ne 0){throw 'Host FG capability test failed'}
    return
}
if($HostApiTest) {
    $testArguments=@('/nologo','/std:c++20','/EHsc','/MD','/W4','/utf-8')+@($include|ForEach-Object{'/I'+$_})
    $testArguments+=@((Join-Path $PSScriptRoot 'host_d3d11_test.cpp'),('/Fo'+(Join-Path $intermediate 'host_d3d11_test.obj')))+$objects+@($loggingObject,'/link')+@($libraries|ForEach-Object{'/LIBPATH:'+$_})+@('d3d12.lib','dxgi.lib','d3dcompiler.lib','user32.lib',('/OUT:'+(Join-Path $output 'host_d3d11_test.exe')))
    Start-Sleep -Milliseconds 500
    & $compiler @testArguments
    if($LASTEXITCODE -ne 0){throw 'Host D3D11 test build failed'}
    Start-Sleep -Milliseconds 500
    & (Join-Path $output 'host_d3d11_test.exe')
    if($LASTEXITCODE -ne 0){throw 'Host D3D11 test failed'}
    return
}
if($ObjectTest) {
    $resource=Join-Path $intermediate 'driver_shutdown_test_version.res'
    $resourceCompiler=Join-Path $sdk 'bin\10.0.26100.0\x64\rc.exe'
    $resourceArguments=@('/nologo','/fo',$resource)+@($include|ForEach-Object{'/I'+$_})+@(Join-Path $PSScriptRoot 'driver_shutdown_test_version.rc')
    Start-Sleep -Milliseconds 500
    & $resourceCompiler @resourceArguments
    if($LASTEXITCODE -ne 0){throw 'Driver shutdown test version resource build failed'}
    $testArguments=@('/nologo','/std:c++20','/EHsc','/MD','/W4','/utf-8')+@($include|ForEach-Object{'/I'+$_})
    $testArguments+=@((Join-Path $PSScriptRoot 'driver_object_boundary_test.cpp'),('/Fo'+(Join-Path $intermediate 'driver_object_boundary_test.obj')))+$objects+@($loggingObject,'/link')+@($libraries|ForEach-Object{'/LIBPATH:'+$_})+@($resource,'user32.lib','d3d12.lib','d3dcompiler.lib','version.lib','bcrypt.lib',('/OUT:'+(Join-Path $output 'driver_object_boundary_test.exe')))
    Start-Sleep -Milliseconds 500
    & $compiler @testArguments
    if($LASTEXITCODE -ne 0){throw 'Driver object boundary test build failed'}
    Start-Sleep -Milliseconds 500
    & (Join-Path $output 'driver_object_boundary_test.exe') (Join-Path $root 'build/dual-nr-environment/compatibility/driver-info.bin')
    if($LASTEXITCODE -ne 0){throw 'Driver object boundary test failed'}
    return
}
if($SourceEntryTest) {
    $argsTest=@('/nologo','/std:c++20','/EHsc','/MD','/W4','/utf-8')+@($include|ForEach-Object{'/I'+$_})
    $argsTest+=@((Join-Path $PSScriptRoot 'source_entry_router_test.cpp'),('/Fo'+(Join-Path $intermediate 'source_entry_router_test.obj')))+$objects+@('/link')+@($libraries|ForEach-Object{'/LIBPATH:'+$_})+@('/OUT:'+(Join-Path $output 'source_entry_router_test.exe'))
    Start-Sleep -Milliseconds 500
    & $compiler @argsTest
    if($LASTEXITCODE -ne 0){throw 'Source entry test build failed'}
    Start-Sleep -Milliseconds 500
    & (Join-Path $output 'source_entry_router_test.exe')
    if($LASTEXITCODE -ne 0){throw 'Source entry test failed'}
    return
}
if($RuntimeTest) {
    $fixtureRoot=Join-Path $output 'entry-runtime-test'
    $package=Join-Path $fixtureRoot 'package'
    $runtimes=Join-Path $fixtureRoot 'runtimes'
    [void][IO.Directory]::CreateDirectory($package);[void][IO.Directory]::CreateDirectory($runtimes)
    foreach($model in @($false,$true)) {
        $fixtureName=if($model){'model-like.custom'}else{'自有入口.custom'}
        $fixtureArguments=@('/nologo','/std:c++20','/EHsc','/MD','/W4','/utf-8','/LD','/O2')+@($include|ForEach-Object{'/I'+$_})
        if($model){$fixtureArguments+='/DMODEL_LIKE'}
        $fixtureArguments+=@((Join-Path $PSScriptRoot 'runtime_observation_fixture.cpp'),('/Fo'+(Join-Path $intermediate ($fixtureName+'.obj'))),$loggingObject,'/link')+@($libraries|ForEach-Object{'/LIBPATH:'+$_})+@(('/OUT:'+(Join-Path $package $fixtureName)),('/IMPLIB:'+(Join-Path $intermediate ($fixtureName+'.lib'))))
        if(!$model){$fixtureArguments+=@('/EXPORT:CreateDXGIFactory1=FixtureFactory','/EXPORT:D3D12CreateDevice=FixtureDevice')}
        Start-Sleep -Milliseconds 500
        & $compiler @fixtureArguments
        if($LASTEXITCODE -ne 0){throw 'Runtime observation fixture build failed'}
    }
    Start-Sleep -Milliseconds 500
    Copy-Item -LiteralPath (Join-Path $package '自有入口.custom') -Destination (Join-Path $runtimes 'runtime.custom')
    foreach($alias in @($false,$true)) {
        $name=if($alias){'non-ngx-proxy'}else{'injection-only'}
        $injectionArguments=@('/nologo','/std:c++20','/EHsc','/MD','/W4','/utf-8','/LD','/O2','/DINJECT_ONLY')+@($include|ForEach-Object{'/I'+$_})
        $injectionArguments+=@((Join-Path $PSScriptRoot 'runtime_observation_fixture.cpp'),('/Fo'+(Join-Path $intermediate ($name+'.obj'))),$loggingObject,'/link')+@($libraries|ForEach-Object{'/LIBPATH:'+$_})+@(('/OUT:'+(Join-Path $fixtureRoot ($name+'.custom'))),('/IMPLIB:'+(Join-Path $intermediate ($name+'.lib'))))
        if($alias){$injectionArguments+='/EXPORT:PlaySoundW=FixturePlaySound'}
        Start-Sleep -Milliseconds 500
        & $compiler @injectionArguments
        if($LASTEXITCODE -ne 0){throw 'Generic native DLL fixture build failed'}
    }
    $nativeArguments=@('/nologo','/std:c++20','/EHsc','/MD','/W4','/utf-8','/LD','/O2','/DNATIVE_BOOTSTRAP')+@($include|ForEach-Object{'/I'+$_})
    $nativeArguments+=@((Join-Path $PSScriptRoot 'runtime_observation_fixture.cpp'),('/Fo'+(Join-Path $intermediate 'native_bootstrap.obj')),$loggingObject,'/link')+@($libraries|ForEach-Object{'/LIBPATH:'+$_})+@('/EXPORT:CreateDXGIFactory1=FixtureFactory','/EXPORT:D3D12CreateDevice=FixtureDevice','/EXPORT:PlaySoundW=FixturePlaySound',('/OUT:'+(Join-Path $fixtureRoot 'payload.custom')),('/IMPLIB:'+(Join-Path $intermediate 'native_bootstrap.lib')))
    Start-Sleep -Milliseconds 500
    & $compiler @nativeArguments
    if($LASTEXITCODE -ne 0){throw 'Native bootstrap fixture build failed'}
    foreach($case in @(@{directory='native-dxgi';entry='dxgi.dll'},@{directory='native-winmm';entry='winmm.dll'})) {
        $nativeDirectory=Join-Path $fixtureRoot $case.directory
        [void][IO.Directory]::CreateDirectory($nativeDirectory)
        Start-Sleep -Milliseconds 500
        Copy-Item -LiteralPath (Join-Path $fixtureRoot 'payload.custom') -Destination (Join-Path $nativeDirectory $case.entry)
        Copy-Item -LiteralPath (Join-Path $fixtureRoot 'payload.custom') -Destination (Join-Path $nativeDirectory '发行原件.custom')
        $nested=Join-Path $nativeDirectory 'plugins';[void][IO.Directory]::CreateDirectory($nested)
        Copy-Item -LiteralPath (Join-Path $fixtureRoot 'payload.custom') -Destination (Join-Path $nested $case.entry)
    }
    $testArguments=@('/nologo','/std:c++20','/EHsc','/MD','/W4','/utf-8')+@($include|ForEach-Object{'/I'+$_})
    $testArguments+=@((Join-Path $PSScriptRoot 'runtime_observation_test.cpp'),('/Fo'+(Join-Path $intermediate 'runtime_observation_test.obj')))+$objects+@($loggingObject,'/link')+@($libraries|ForEach-Object{'/LIBPATH:'+$_})+@('/OUT:'+(Join-Path $output 'runtime_observation_test.exe'))
    Start-Sleep -Milliseconds 500
    & $compiler @testArguments
    if($LASTEXITCODE -ne 0){throw 'Entry and runtime observation test build failed'}
    Start-Sleep -Milliseconds 500
    & (Join-Path $output 'runtime_observation_test.exe') $fixtureRoot
    if($LASTEXITCODE -ne 0){throw 'Entry and runtime observation test failed'}
    return
}
if ($ResourceTest -or $CallbackTest -or $AudienceSharingTest) {
    $resourceArguments=@('/nologo','/std:c++20','/EHsc','/MD','/W4','/utf-8')+@($include|ForEach-Object{'/I'+$_})
    $resourceArguments+=@((Join-Path $PSScriptRoot 'resource_transport_test.cpp'),('/Fo'+(Join-Path $intermediate 'resource_transport_test.obj')))+$objects+@($loggingObject,'/link')+@($libraries|ForEach-Object{'/LIBPATH:'+$_})+@('user32.lib','d3d11.lib','d3d12.lib','dxgi.lib','d3dcompiler.lib',('/OUT:'+(Join-Path $output 'resource_transport_test.exe')))
    Start-Sleep -Milliseconds 500
    & $compiler @resourceArguments
    if($LASTEXITCODE -ne 0){throw 'GPU resource transport test build failed'}
    Start-Sleep -Milliseconds 500
    if($AudienceSharingTest){& (Join-Path $output 'resource_transport_test.exe') --audience-sharing}
    elseif($CallbackTest){& (Join-Path $output 'resource_transport_test.exe') --callbacks}else{& (Join-Path $output 'resource_transport_test.exe')}
    if($LASTEXITCODE -ne 0){throw 'GPU resource transport test failed'}
    if($ResourceTest){
        Start-Sleep -Milliseconds 500
        & (Join-Path $output 'resource_transport_test.exe') --runtime-surface
        if($LASTEXITCODE -ne 0){throw 'Native runtime presentation surface test failed'}
    }
    return
}
if (!$HostOnly) {
    $msbuild = 'C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\MSBuild\Current\Bin\MSBuild.exe'
    $productArguments = @((Join-Path $root 'src\backends\reshade\Twinmeleon.ReShade.vcxproj'), '/p:Configuration=Release', '/p:Platform=x64', '/m', '/v:minimal', '/nologo')
    $productArguments+=('/p:TwmnBuildContext='+$buildContextFile)
    if($OutputDirectory) {
        $productArguments += @(('/p:OutDir=' + $productOutput + '\'))
    }
    # Share the product project's fixed Temp/product build cache with direct
    # MSBuild invocations rather than keeping a second full add-on cache here.
    Start-Sleep -Milliseconds 500
    & $msbuild @productArguments
    if ($LASTEXITCODE -ne 0) { throw "Twinmeleon product add-on build failed: $LASTEXITCODE" }
}
# This helper is a runtime product. Raw cl.exe defaults to disabled
# optimization; the add-on's Release project does not configure this command.
$hostArguments = @('/nologo', '/std:c++20', '/EHsc', $runtimeFlag, '/O2', '/W4', '/utf-8') + @($include | ForEach-Object { '/I' + $_ })
$hostArguments += @((Join-Path $PSScriptRoot 'host_receiver.cpp'), ('/Fo' + (Join-Path $intermediate 'host_receiver.obj'))) + $objects + @($loggingObject,'/link') + @($libraries | ForEach-Object { '/LIBPATH:' + $_ })
$hostArguments += @('user32.lib', 'shcore.lib', 'ole32.lib', 'windowscodecs.lib', 'd3d12.lib', 'd3dcompiler.lib', 'version.lib', 'bcrypt.lib', ('/OUT:' + (Join-Path $output 'Twinmeleon.NgxHost.exe')))
if($LinkMap){$hostArguments += '/MAP:' + (Join-Path $output 'Twinmeleon.NgxHost.map')}
Start-Sleep -Milliseconds 500
& $compiler @hostArguments
if ($LASTEXITCODE -ne 0) { throw "NGX host build failed: $LASTEXITCODE" }
Start-Sleep -Milliseconds 500
Write-TwmnArtifactIdentity $buildIdentity (Join-Path $output 'Twinmeleon.NgxHost.exe')
Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'TwinmeleonResources.addonfx') -Destination $output
$resultPath = if($HostOnly){Join-Path $output 'Twinmeleon.NgxHost.exe'}else{Join-Path $productOutput 'Twinmeleon.addon64'}
Get-Item -LiteralPath $resultPath | Select-Object FullName, Length
