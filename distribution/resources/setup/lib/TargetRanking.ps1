# Soft evidence only: ranking never removes a candidate or chooses a graphics API.
function ConvertTo-TwmnComparableName([string]$Name) {
    $name=[regex]::Replace($Name,'(?i)(?:[-_. ](?:win32|win64|wingdk|shipping|release|dx11|dx12|vulkan))+$','')
    [regex]::Replace($name.Normalize([Text.NormalizationForm]::FormKD),'[^\p{L}\p{Nd}]','').ToLowerInvariant()
}
function Get-TwmnNameSimilarity([string]$Left,[string]$Right) {
    $left=ConvertTo-TwmnComparableName $Left;$right=ConvertTo-TwmnComparableName $Right
    if(!$left -or !$right){return 0.0}
    if($left -ceq $right){return 1.0}
    if([Math]::Min($left.Length,$right.Length) -ge 4 -and ($left.Contains($right) -or $right.Contains($left))){return 0.85}
    $a=[Collections.Generic.HashSet[string]]::new([StringComparer]::Ordinal)
    $b=[Collections.Generic.HashSet[string]]::new([StringComparer]::Ordinal)
    for($n=0;$n -lt $left.Length-1;$n++){[void]$a.Add($left.Substring($n,2))}
    for($n=0;$n -lt $right.Length-1;$n++){[void]$b.Add($right.Substring($n,2))}
    if(!$a.Count -or !$b.Count){return 0.0}
    $same=0;foreach($pair in $a){if($b.Contains($pair)){$same++}}
    2.0*$same/($a.Count+$b.Count)
}
function Get-TwmnGraphicsImportScore([string[]]$Imports) {
    # Streamline can replace all direct DXGI/D3D imports. Shader compilers and
    # vendor utilities alone are weaker evidence than rendering/upscaling APIs.
    if(@($Imports|Where-Object {$_ -match '^(dxgi|d3d(?:8|9|10|10_1|11|12)|d3d12core|vulkan-1|opengl32|sl\.(interposer|common|dlss|dlss_g|dlss_d)|_?nvngx(?:_dlss[a-z_]*)?|libxess(?:_fg)?|libxell|amd_fidelityfx[^.]*|ffx_[^.]*|UnityPlayer|CrySystem|CryRender[^.]*)\.dll$'}).Count){return 25}
    if(@($Imports|Where-Object {$_ -match '^(SDL[23]?|glfw[23]?|bgfx[^.]*|OgreMain[^.]*|nvapi(?:64)?|amd_ags_x64|GFSDK_[^.]*)\.dll$'}).Count){return 10}
    if(@($Imports|Where-Object {$_ -match '^(d3dcompiler_\d+|dxcompiler|dxil|d3dx\d+_\d+)\.dll$'}).Count){return 5}
    0
}
function Get-TwmnAuxiliaryPenalty([string]$Executable) {
    $name=[IO.Path]::GetFileName($Executable)
    if($name -match '^(setup|install|uninstall|unins\d*|REDprelauncher|REDlauncher|LariLauncher|CrashReportClient(?:Editor)?|CrashReporter|crash_reporter|crashpad_handler|gamelaunchhelper|UnityCrashHandler\d*|ShaderMake|UnrealPak|7z(?:a|r|g)?|vcredist_[^.]*|vc_redist[^.]*|dxsetup|Twinmeleon\..*)\.exe$'){return 100}
    0
}
function Get-TwmnKnownEntryPaths([string]$Root) {
    $rules=Read-TwmnJson (Join-Path $script:SetupRoot 'resources/rules/game-entries.json')
    if($rules.format -ne 1){throw (Get-TwmnString 'package.manifest')}
    $known=[Collections.Generic.HashSet[string]]::new([StringComparer]::OrdinalIgnoreCase)
    foreach($game in $rules.games){foreach($relative in $game.entries){
        $path=Resolve-TwmnPath $Root $relative
        if(!(Test-TwmnWithin $Root $path)){throw (Get-TwmnString 'package.path' @($relative))}
        if([IO.File]::Exists($path)){[void]$known.Add($path)}
    }}
    # PowerShell otherwise enumerates a one-element HashSet into a string.
    return ,$known
}
function Get-TwmnTargetScore([string]$Root,[string]$Executable,$Pe,$KnownEntries) {
    $directory=[IO.Path]::GetDirectoryName($Executable)
    $stem=[IO.Path]::GetFileNameWithoutExtension($Executable)
    $relative=$Executable.Substring($Root.TrimEnd('\').Length).TrimStart('\').Replace('\','/')
    $score=[int][Math]::Round(30*(Get-TwmnNameSimilarity $stem ([IO.Path]::GetFileName($Root))))
    if($stem -match '-Shipping$'){$score+=40}
    if($relative -match '(^|/)(Binaries/(Win64|WinGDK)|bin/(x64(?:_dx(?:11|12))?|win_x64|win64[^/]*|win32)|bin64|win64|win_x64)/[^/]+$'){$score+=15}
    if($pe){if($pe.Machine -eq 0x8664){$score+=5};$score+=Get-TwmnGraphicsImportScore $pe.Imports}
    if([IO.File]::Exists((Join-Path $directory 'UnityPlayer.dll'))){$score+=15}
    if([IO.Directory]::Exists((Join-Path $directory ($stem+'_Data')))){$score+=15}
    if([IO.File]::Exists((Join-Path $directory ($stem+'.pck'))) -or [IO.File]::Exists((Join-Path $directory 'data.pck'))){$score+=15}
    if($relative -match '(^|/)(CrashReporter|CrashReportClient|redist|_commonredist|support|tools|backup|backups)(/|$)'){$score-=40}
    $score-=Get-TwmnAuxiliaryPenalty $Executable
    # A published path is corroboration, not a whitelist or a guaranteed match.
    if($KnownEntries.Contains($Executable)){$score+=80}
    $score
}
