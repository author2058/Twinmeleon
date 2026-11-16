function Get-TwmnRuntimePath([string]$Root,$Manifest,[switch]$Development) {
    if($Development){Join-Path $Root ('Runtime\'+$Manifest.version+'-build'+$Manifest.build)}
    else{Join-Path $Root 'Runtime\current'}
}
function Get-TwmnEffectiveRuntime([string]$Directory,[string]$Root) {
    $override=Get-TwmnIniValue (Get-TwmnTextOrEmpty (Join-Path $Directory 'Twinmeleon.ini')) 'Installation' 'runtimeOverride'
    if(!$override){return Join-Path $Root 'Runtime\current'}
    if(![IO.Path]::IsPathRooted($override)){throw (Get-TwmnString 'runtime.override' @($override))}
    [IO.Path]::GetFullPath($override)
}
function Get-TwmnWorkspace([string]$Root) {
    $settings=Join-Path $Root 'Settings.ini'
    $text=Read-TwmnText $settings
    if((Get-TwmnIniValue $text 'General' 'format') -ne '1'){throw (Get-TwmnString 'settings.format' @($settings))}
    $workspace=Get-TwmnIniValue $text 'General' 'workspace'
    if(!$workspace -or ![IO.Path]::IsPathRooted($workspace)){throw (Get-TwmnString 'install.workspace' @($settings))}
    [IO.Path]::GetFullPath($workspace)
}
function Get-TmlnRuntimeLogDirectory([string]$Runtime) {Join-Path $Runtime 'addons\TwinmeleonLogs'}
function Get-TmlnLogDirectories([string]$Root) {
    $directories=[Collections.Generic.HashSet[string]]::new([StringComparer]::OrdinalIgnoreCase)
    $settings=Join-Path $Root 'Settings.ini'
    $workspace=Get-TwmnIniValue (Get-TwmnTextOrEmpty $settings) 'General' 'workspace'
    if($workspace){[void]$directories.Add((Join-Path $workspace 'logs'))}
    foreach($record in @(Get-TwmnRecords $Root)){
        if($record.workspace){[void]$directories.Add((Join-Path $record.workspace 'logs'))}
        if($record.runtime){[void]$directories.Add((Get-TmlnRuntimeLogDirectory $record.runtime))}
        [void]$directories.Add((Join-Path $record.directory 'TwinmeleonLogs'))
        foreach($file in @($record.files | Where-Object {$_.kind -eq 'twmn' -and $_.path -like '*Twinmeleon.addon64'})){
            [void]$directories.Add((Join-Path ([IO.Path]::GetDirectoryName((Get-TwmnOwnedPath $record $file))) 'TwinmeleonLogs'))
        }
    }
    $runtimes=Join-Path $Root 'Runtime'
    if([IO.Directory]::Exists($runtimes)){
        foreach($runtime in Get-ChildItem -LiteralPath $runtimes -Directory){[void]$directories.Add((Get-TmlnRuntimeLogDirectory $runtime.FullName))}
    }
    @($directories)
}
