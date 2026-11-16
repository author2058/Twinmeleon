# Resolve installation directories without executing game code or guessing an API.
function Add-TwmnTarget($Targets,[string]$Executable,[string]$Kind,[int]$Score,[string]$Title='',[uint32]$ProcessId=0) {
    $full=[IO.Path]::GetFullPath($Executable)
    $directory=[IO.Path]::GetDirectoryName($full)
    # Several launch/render executables in one directory need the same installation.
    if(!$Targets.ContainsKey($directory) -or $Targets[$directory].score -lt $Score){
        $Targets[$directory]=[pscustomobject]@{directory=$directory;executable=$full;kind=$Kind;score=$Score;title=$Title;processId=$ProcessId}
    }
}
function Read-TwmnBootstrapTarget([string]$Executable,[string]$Root,$Pe) {
    if(!$Pe){return ''}
    Initialize-TwmnResourceApi
    $bytes=[TwmnBuildResource]::Read($Executable,201)
    if($null -eq $bytes){return ''}
    # Resource 201 is not reserved globally; unrelated binary data is not a bootstrap.
    if($bytes.Length % 2){return ''}
    try{$relative=[Text.UnicodeEncoding]::new($false,$false,$true).GetString($bytes).TrimEnd([char]0)}
    catch [Text.DecoderFallbackException]{return ''}
    if(!$relative -or [IO.Path]::GetExtension($relative) -ine '.exe'){return ''}
    $path=Resolve-TwmnPath ([IO.Path]::GetDirectoryName($Executable)) $relative
    if(!(Test-TwmnWithin $Root $path)){throw (Get-TwmnString 'target.outside' @($Executable,$path))}
    if(![IO.File]::Exists($path)){Write-Warning (Get-TwmnString 'target.bootstrapMissing' @($Executable,$path));return ''}
    $path
}
function Get-TwmnTargetPe([string]$Executable) {
    try { Get-TwmnPe $Executable -AllowNonPe }
    catch [UnauthorizedAccessException] {
        # Protected game EXEs can run without permitting content inspection.
        # Discovery uses optional PE hints; payload/proxy validation stays strict.
        Write-Warning (Get-TwmnString 'target.metadataRestricted' @($Executable))
        $null
    }
}
function Get-TwmnStaticTargets([string]$Target) {
    $root=Get-TwmnDirectory $Target
    Assert-TwmnPlainPath $root
    $targets=[Collections.Generic.Dictionary[string,object]]::new([StringComparer]::OrdinalIgnoreCase)
    $item=Get-Item -LiteralPath $Target -ErrorAction Stop
    if(!$item.PSIsContainer){
        $pe=Get-TwmnTargetPe $item.FullName
        $actual=Read-TwmnBootstrapTarget $item.FullName $root $pe
        if(!$actual){$actual=$item.FullName}
        Add-TwmnTarget $targets $actual 'selected' 1000
        return [pscustomobject]@{root=$root;explicitExe=$true;candidates=@($targets.Values)}
    }
    foreach($config in @((Join-Path $root 'MicrosoftGame.config'),(Join-Path $root 'Content\MicrosoftGame.config'))){
        if(![IO.File]::Exists($config)){continue}
        $settings=[Xml.XmlReaderSettings]::new();$settings.DtdProcessing=[Xml.DtdProcessing]::Prohibit;$settings.XmlResolver=$null
        # XML owns its encoding/BOM contract; do not decode it as installer JSON.
        $reader=[Xml.XmlReader]::Create($config,$settings)
        try{$xml=[Xml.XmlDocument]::new();$xml.XmlResolver=$null;$xml.Load($reader)}finally{$reader.Dispose()}
        foreach($entry in $xml.SelectNodes('//*[local-name()="Executable"]')){
            $name=$entry.GetAttribute('Name');if(!$name){continue}
            $path=Resolve-TwmnPath ([IO.Path]::GetDirectoryName($config)) $name
            if(!(Test-TwmnWithin $root $path)){throw (Get-TwmnString 'target.outside' @($config,$path))}
            if([IO.Path]::GetExtension($path) -ieq '.exe' -and [IO.File]::Exists($path)){Add-TwmnTarget $targets $path 'manifest' 1000}
        }
    }
    $peCache=@{}
    if(!$targets.Count){
        foreach($exe in Get-ChildItem -LiteralPath $root -File -Filter '*.exe' -ErrorAction Stop){
            $pe=Get-TwmnTargetPe $exe.FullName;$peCache[$exe.FullName]=$pe
            $actual=Read-TwmnBootstrapTarget $exe.FullName $root $pe
            if($actual){Add-TwmnTarget $targets $actual 'bootstrap' 1000}
        }
    }
    if(!$targets.Count){
        $knownEntries=Get-TwmnKnownEntryPaths $root
        $pending=[Collections.Generic.Stack[string]]::new();$pending.Push($root)
        while($pending.Count){
            $directory=$pending.Pop()
            try{$children=@(Get-ChildItem -LiteralPath $directory -ErrorAction Stop)}
            catch [UnauthorizedAccessException]{Write-Warning (Get-TwmnString 'target.unreadable' @($directory,$_.Exception.Message));continue}
            foreach($child in $children){
                if($child.Attributes -band [IO.FileAttributes]::ReparsePoint){continue}
                if($child.PSIsContainer){
                    if($child.Name -notmatch '^(paks|movies|screenshots|saved|logs|reshade-shaders|node_modules|\.git|_commonredist|redist|_dlss5_backup|_dlss5master_backup)$'){$pending.Push($child.FullName)}
                    continue
                }
                if($child.Extension -ine '.exe'){continue}
                $pe=if($peCache.ContainsKey($child.FullName)){$peCache[$child.FullName]}else{Get-TwmnTargetPe $child.FullName}
                $actual=Read-TwmnBootstrapTarget $child.FullName $root $pe
                if($actual){Add-TwmnTarget $targets $actual 'bootstrap' 1000;continue}
                $score=Get-TwmnTargetScore $root $child.FullName $pe $knownEntries
                # Missing API imports or small files remain selectable, with no size gate.
                Add-TwmnTarget $targets $child.FullName 'scan' $score
            }
        }
    }
    [pscustomobject]@{root=$root;explicitExe=$false;candidates=@($targets.Values|Sort-Object @{Expression='score';Descending=$true},directory)}
}
function Get-TwmnRunningTargets([string]$Root) {
    $targets=[Collections.Generic.Dictionary[string,object]]::new([StringComparer]::OrdinalIgnoreCase)
    foreach($entry in @(Get-TwmnDirectoryProcesses $Root -Descendants)){
        if($entry.Name -like 'Twinmeleon.*'){continue}
        $title='';$visible=$false
        Start-Sleep -Milliseconds 500
        try{
            $process=[Diagnostics.Process]::GetProcessById([int]$entry.ProcessId)
            try{
                # CIM_DATETIME has microseconds; Process.StartTime has 100 ns ticks.
                $ticks=$process.StartTime.ToUniversalTime().Ticks
                if(($ticks-($ticks % 10)) -ne $entry.CreationDate.ToUniversalTime().Ticks){continue}
                $title=$process.MainWindowTitle;$visible=$process.MainWindowHandle -ne [IntPtr]::Zero
            }finally{$process.Dispose()}
        }catch [ArgumentException]{continue} # The process exited after the snapshot.
        catch [ComponentModel.Win32Exception]{Write-Warning (Get-TwmnString 'target.unreadable' @($entry.ExecutablePath,$_.Exception.Message))}
        finally{Start-Sleep -Milliseconds 500}
        $score=if($visible){100}else{0}
        $score-=Get-TwmnAuxiliaryPenalty $entry.ExecutablePath
        Add-TwmnTarget $targets $entry.ExecutablePath 'running' $score $title $entry.ProcessId
    }
    @($targets.Values|Sort-Object @{Expression='score';Descending=$true},directory)
}
function Get-TwmnRegisteredTargets([string]$Directory,[string]$PublicRoot,[switch]$IncludeRemoved) {
    $targets=@(Get-TwmnRecords $PublicRoot | Where-Object {($IncludeRemoved -or $_.state -ne 'removed') -and (Test-TwmnWithin $Directory $_.directory)})
    foreach($state in @(Get-TmlnPluginCopyStates $PublicRoot)){
        if(@($state.receipts).Count -and (Test-TwmnWithin $Directory $state.directory) -and $state.directory -notin @($targets|ForEach-Object {$_.directory})){$targets+=$state}
    }
    @($targets|Sort-Object directory)
}
