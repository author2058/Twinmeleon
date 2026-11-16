function Invoke-TwmnSettingsLock([scriptblock]$Work) {
    # Same mutex as the game-side settings owner; do not hold it across prompts.
    $mutex=[Threading.Mutex]::new($false,'Local\Twinmeleon.Settings')
    $owned=$false
    try {
        try { $owned=$mutex.WaitOne() }
        catch [Threading.AbandonedMutexException] { $owned=$true }
        & $Work
    } finally {
        if($owned){$mutex.ReleaseMutex()}
        $mutex.Dispose()
    }
}
function Get-TwmnIniValue([string]$Text, [string]$Section, [string]$Key) {
    $active = $false
    foreach ($line in ($Text -split '\r?\n')) {
        if ($line -match '^\[(.+)\]\s*$') { $active = $Matches[1] -ieq $Section; continue }
        if ($active -and $line -match ('^' + [regex]::Escape($Key) + '=(.*)$')) { return [string]$Matches[1] }
    }
    $null
}
function Set-TwmnIniValue([string]$Text, [string]$Section, [string]$Key, [AllowNull()][string]$Value, [switch]$Delete) {
    $newline = if ($Text.Contains("`r`n")) { "`r`n" } else { "`n" }
    $lines = [Collections.Generic.List[string]]::new()
    foreach ($line in ($Text -split '\r?\n')) { $lines.Add($line) }
    $start = -1; $end = $lines.Count
    for ($n = 0; $n -lt $lines.Count; $n++) {
        if ($lines[$n] -match '^\[(.+)\]\s*$') {
            if ($start -ge 0) { $end = $n; break }
            if ($Matches[1] -ieq $Section) { $start = $n }
        }
    }
    if ($start -lt 0) {
        if ($Delete) { return $Text }
        if ($lines.Count -and $lines[$lines.Count - 1]) { $lines.Add('') }
        $lines.Add('[' + $Section + ']'); $lines.Add($Key + '=' + $Value)
    } else {
        $found = -1
        for ($n = $start + 1; $n -lt $end; $n++) { if ($lines[$n] -match ('^' + [regex]::Escape($Key) + '=')) { $found = $n; break } }
        if ($found -ge 0) { if ($Delete) { $lines.RemoveAt($found) } else { $lines[$found] = $Key + '=' + $Value } }
        elseif (!$Delete) { $lines.Insert($end, $Key + '=' + $Value) }
    }
    (($lines -join $newline).TrimEnd("`r", "`n") + $newline)
}
function Get-TwmnSearchPaths([string]$Value) {
    # ReShade doubles a literal comma inside an element; one comma separates
    # elements. Own Twmn INIs do not use this third-party escaping convention.
    $part = ''
    for ($n = 0; $n -lt $Value.Length; $n++) {
        if ($Value[$n] -ne ',') { $part += $Value[$n]; continue }
        if ($n + 1 -lt $Value.Length -and $Value[$n + 1] -eq ',') { $part += ','; $n++ }
        else { if ($part) { $part }; $part = '' }
    }
    if ($part) { $part }
}
function Join-TwmnSearchPaths([string[]]$Paths) { (@($Paths | ForEach-Object { $_.Replace(',',',,') }) -join ',') }
function Resolve-TmlnReShadeSearchPath([string]$Base,[string]$Value) {
    # ReShade's terminal ** selects recursion; it is not part of the directory.
    if($Value -ceq '**'){$Value='.'}
    elseif($Value -match '[\\/]\*\*$'){$Value=$Value.Substring(0,$Value.Length-2)}
    $resolved=Resolve-TwmnPath $Base $Value
    if($resolved.Length -gt [IO.Path]::GetPathRoot($resolved).Length){$resolved.TrimEnd('\','/')}else{$resolved}
}
function Add-TwmnSearchPath([string]$Before, [string]$Path) {
    $paths = @(Get-TwmnSearchPaths $Before)
    if ($paths -notcontains $Path) { $paths += $Path }
    Join-TwmnSearchPaths $paths
}
function Get-TwmnTextOrEmpty([string]$Path) { if ([IO.File]::Exists($Path)) { Read-TwmnText $Path } else { '' } }
function Set-TwmnRecordedIni($Record, [string]$Section, [string]$Key, [string]$Value, [string]$Mode = 'replace') {
    $path = Join-Path $Record.directory 'ReShade.ini'
    $text = Get-TwmnTextOrEmpty $path
    $before = Get-TwmnIniValue $text $Section $Key
    if ($Mode -eq 'replace') { $Value = $Value.Replace(',',',,') }
    $existing = @($Record.edits | Where-Object { $_.section -eq $Section -and $_.key -eq $Key })
    if (!$existing.Count) {
        $edit = [pscustomobject]@{ section = $Section; key = $Key; before = $before; installed = $Value; mode = $Mode; section_existed = [bool]($text -match ('(?m)^\[' + [regex]::Escape($Section) + '\]\r?$')) }
        $Record.edits = @($Record.edits) + $edit
    } else { $existing[0].installed = $Value; $existing[0].mode = $Mode }
    Save-TwmnRecord $Record # Persist ownership before the game file is changed.
    if ($before -cne $Value) { Write-TwmnText $path (Set-TwmnIniValue $text $Section $Key $Value) }
}
function Remove-TmlnConnectionReferences([string]$Text,[string]$Directory,[string]$Root,[string]$Runtime) {
    # An older product connection is never part of the state to resurrect.
    if($Root){
        $ownedRuntime=Join-Path $Root 'Runtime'
        $addon=Get-TwmnIniValue $Text 'ADDON' 'AddonPath'
        if($addon){
            $resolved=Resolve-TwmnPath $Directory $addon.Replace(',,',',')
            if((Test-TwmnWithin $ownedRuntime $resolved) -or ($Runtime -and $resolved -ieq (Join-Path $Runtime 'addons'))){$Text=Set-TwmnIniValue $Text 'ADDON' 'AddonPath' '' -Delete}
        }
        $paths=@(Get-TwmnSearchPaths (Get-TwmnIniValue $Text 'GENERAL' 'EffectSearchPaths'))
        $kept=@($paths | Where-Object {
            $resolved=Resolve-TmlnReShadeSearchPath $Directory $_
            !(Test-TwmnWithin $ownedRuntime $resolved) -and !($Runtime -and $resolved -ieq (Join-Path $Runtime 'ngx-probe'))
        })
        if($kept.Count -ne $paths.Count){$Text=Set-TwmnIniValue $Text 'GENERAL' 'EffectSearchPaths' (Join-TwmnSearchPaths $kept)}
    }
    Remove-TmlnGamePreferences $Text
}
function Get-TmlnGamePreferences([string]$Text) {
    [regex]::Matches($Text,'(?ims)^\[(?:Twinmeleon|TwinmeleonUI|TwinmeleonUIOverrides|TwinmeleonLabels|TwinmeleonLabelsOverrides)\][ \t]*\r?\n.*?(?=^\[|\z)') | ForEach-Object {$_.Value}
}
function Remove-TmlnGamePreferences([string]$Text) {
    foreach($section in @(Get-TmlnGamePreferences $Text)){$Text=$Text.Replace($section,'')}
    $Text
}
