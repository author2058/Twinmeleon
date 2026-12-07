param([string]$Root,[string]$Output,[string]$Compiler,[string[]]$Include,[ValidateSet('MD','MT')][string]$Runtime='MD')
$loggingObject=Join-Path $Output 'twmn-logging.obj'
# Keep assertion locations repository-relative in the host executable.
$sourcePrefix=[IO.Path]::GetFullPath($Root).TrimEnd('\')+'\'
$arguments=@('/nologo','/std:c++20','/EHsc',('/'+$Runtime),'/O2','/W4','/utf-8','/c','/external:W0',('/d1trimfile:'+$sourcePrefix),('/external:I'+(Join-Path $Root 'third_party\spdlog\include')))+@($Include|ForEach-Object{'/I'+$_})
Start-Sleep -Milliseconds 500
& $Compiler @arguments (Join-Path $Root 'src\diagnostics\logging.cpp') ('/Fo'+$loggingObject) | Out-Host
if($LASTEXITCODE -ne 0){throw 'Twmn logging source build failed'}
$loggingObject
