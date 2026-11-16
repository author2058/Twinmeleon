# Console-only interaction shared by installation and cleanup. File operations
# remain in Install.ps1/Clean.ps1; -NonInteractive never calls these functions.
$script:TwmnNavigation=$null
function Start-TwmnNavigation {
    [Console]::Clear()
    Write-TwmnHeader
    $script:TwmnNavigation=[pscustomobject]@{anchor=([Console]::CursorTop-1);records=[Collections.Generic.List[object]]::new();defaults=@{};position=0;path=[Collections.Generic.List[string]]::new();details='';consoleMode=$null}
    if(![Console]::IsOutputRedirected){$script:TwmnNavigation.consoleMode=[TwmnSetupConsole]::BeginNavigation()}
    Reset-TwmnNavigationPass
}
function Stop-TwmnNavigation {
    if($script:TwmnNavigation -and $null -ne $script:TwmnNavigation.consoleMode){[TwmnSetupConsole]::EndHeader($script:TwmnNavigation.consoleMode)}
    $script:TwmnNavigation=$null
}
function Reset-TwmnNavigationPass {
    $script:TwmnNavigation.position=0;$script:TwmnNavigation.path.Clear();$script:TwmnNavigation.details=''
    $script:TwmnNavigation.path.Add((Get-TwmnString 'title.setup'))
}
function Set-TwmnNavigationDetails([string[]]$Lines) {
    if($script:TwmnNavigation){$script:TwmnNavigation.details=$Lines -join "`n"}else{foreach($line in $Lines){Write-Host $line}}
}
function Add-TwmnNavigationLabel([string]$Label) {
    if($script:TwmnNavigation -and $Label){$script:TwmnNavigation.path.Add($Label)}
}
function Show-TwmnNavigationPage([int]$ReservedRows=6) {
    if(!$script:TwmnNavigation){return}
    # A previous page may have scrolled; rebuild from the viewport, not a stale row.
    [Console]::Clear()
    [Console]::Write(([string][char]27)+'[3J')
    Write-TwmnHeader
    $script:TwmnNavigation.anchor=[Console]::CursorTop-1
    [Console]::SetCursorPosition(0,$script:TwmnNavigation.anchor)
    $width=[Console]::BufferWidth-1
    foreach($line in @(Get-TmlnConsoleLines ($script:TwmnNavigation.path -join ' > ') $width)){Write-Host $line}
    if($script:TwmnNavigation.details){
        $lines=@(foreach($line in ($script:TwmnNavigation.details -split '\r?\n')){
            if($line){Get-TmlnConsoleLines $line $width}else{''}
        })
        $budget=[Math]::Max(0,[Console]::WindowTop+[Console]::WindowHeight-1-[Console]::CursorTop-$ReservedRows-2)
        if($budget){
            Write-Host ''
            for($row=0;$row -lt [Math]::Min($budget,$lines.Count);$row++){
                if($row -eq $budget-1 -and $lines.Count -gt $budget){Write-Host '...'}else{Write-Host $lines[$row]}
            }
        }
    }
    Write-Host ''
}
function Show-TmlnProcessing([string]$MessageKey='operation.processing') {
    Show-TwmnNavigationPage
    Write-Host (Get-TwmnString $MessageKey)
}
function Invoke-TwmnNavigationInput([string]$Key,[scriptblock]$Read) {
    $index=$script:TwmnNavigation.position++
    if($index -lt $script:TwmnNavigation.records.Count){
        $record=$script:TwmnNavigation.records[$index]
        if($record.key -ceq $Key){Add-TwmnNavigationLabel $record.label;return $record.value}
        $script:TwmnNavigation.records.RemoveRange($index,$script:TwmnNavigation.records.Count-$index)
    }
    $previous=$script:TwmnNavigation.defaults[$index]
    if($previous -and $previous.key -cne $Key){$previous=$null}
    $answer=& $Read $previous
    if($answer.cancelled){
        $back=[OperationCanceledException]::new('Twinmeleon navigation back')
        $back.Data['TwinmeleonNavigationBack']=$index
        throw $back
    }
    $script:TwmnNavigation.records.Add([pscustomobject]@{key=$Key;value=$answer.value;label=$answer.label})
    Add-TwmnNavigationLabel $answer.label
    $answer.value
}
function Move-TwmnNavigationBack([int]$From) {
    if($From -le 0){return $false}
    $index=$From-1
    if($index -lt $script:TwmnNavigation.records.Count){
        $script:TwmnNavigation.defaults[$index]=$script:TwmnNavigation.records[$index]
        $script:TwmnNavigation.records.RemoveRange($index,$script:TwmnNavigation.records.Count-$index)
    }
    $true
}
function Wait-TwmnNavigationResult {
    Write-Host '';Write-Host (Get-TwmnString 'menu.resultHint')
    while($true){switch([Console]::ReadKey($true).Key){Enter{return $true}Escape{return $false}}}
}
function Write-TwmnHeader {
    $banner=Read-TwmnText (Join-Path $script:SetupRoot 'resources\branding\twinmeleon-tui-title.ansi')
    $console=![Console]::IsOutputRedirected
    if($console){
        if(!('TwmnSetupConsole' -as [type])){
            Add-Type -TypeDefinition @'
using System;
using System.ComponentModel;
using System.Runtime.InteropServices;
public static class TwmnSetupConsole {
    static IntPtr smallIcon,largeIcon;
    [DllImport("kernel32.dll")] static extern IntPtr GetStdHandle(int id);
    [DllImport("kernel32.dll")] static extern IntPtr GetConsoleWindow();
    [DllImport("user32.dll")] static extern bool IsWindowVisible(IntPtr window);
    [DllImport("user32.dll")] static extern uint GetDpiForWindow(IntPtr window);
    [DllImport("user32.dll",CharSet=CharSet.Unicode,SetLastError=true)] static extern IntPtr LoadImage(IntPtr instance,string path,uint type,int width,int height,uint flags);
    [DllImport("user32.dll")] static extern IntPtr SendMessage(IntPtr window,uint message,IntPtr kind,IntPtr icon);
    [DllImport("user32.dll")] static extern bool DestroyIcon(IntPtr icon);
    [DllImport("kernel32.dll",SetLastError=true)] static extern bool GetConsoleMode(IntPtr handle,out uint mode);
    [DllImport("kernel32.dll",SetLastError=true)] static extern bool SetConsoleMode(IntPtr handle,uint mode);
    public static void SetIcon(string path) {
        var window=GetConsoleWindow();
        // Pseudoconsole handles do not represent the visible Terminal window.
        if(smallIcon!=IntPtr.Zero || window==IntPtr.Zero || !IsWindowVisible(window))return;
        uint dpi=GetDpiForWindow(window);
        if(dpi==0)throw new InvalidOperationException("Cannot query the console window DPI.");
        int small=(int)((16*dpi+48)/96),large=(int)((32*dpi+48)/96);
        var smallHandle=LoadImage(IntPtr.Zero,path,1,small,small,0x10);
        if(smallHandle==IntPtr.Zero)throw new Win32Exception(Marshal.GetLastWin32Error());
        var largeHandle=LoadImage(IntPtr.Zero,path,1,large,large,0x10);
        if(largeHandle==IntPtr.Zero){int error=Marshal.GetLastWin32Error();DestroyIcon(smallHandle);throw new Win32Exception(error);}
        // Keep both owned handles alive until this setup process exits.
        smallIcon=smallHandle;largeIcon=largeHandle;
        SendMessage(window,0x80,IntPtr.Zero,smallIcon);
        SendMessage(window,0x80,new IntPtr(1),largeIcon);
    }
    public static uint BeginHeader() {
        uint mode;var handle=GetStdHandle(-11);
        if(!GetConsoleMode(handle,out mode) || !SetConsoleMode(handle,(mode|4u)&~2u))
            throw new Win32Exception(Marshal.GetLastWin32Error());
        return mode;
    }
    public static uint BeginNavigation() {
        uint mode;var handle=GetStdHandle(-11);
        if(!GetConsoleMode(handle,out mode) || !SetConsoleMode(handle,mode|6u))
            throw new Win32Exception(Marshal.GetLastWin32Error());
        return mode;
    }
    public static void EndHeader(uint mode) {
        if(!SetConsoleMode(GetStdHandle(-11),mode))throw new Win32Exception(Marshal.GetLastWin32Error());
    }
}
'@
        }
        [TwmnSetupConsole]::SetIcon((Join-Path $script:SetupRoot 'resources\branding\twinmeleon.ico'))
        if([Console]::BufferWidth -lt 80){[Console]::SetBufferSize(80,[Console]::BufferHeight)}
        if([Console]::WindowWidth -lt 80){[Console]::SetWindowSize(80,[Console]::WindowHeight)}
        # No wrap while writing the 80th cell; restore the menu's original mode.
        $mode=[TwmnSetupConsole]::BeginHeader()
    }
    try{
        Write-Host -NoNewline (([string][char]27)+'[0m'+$banner+([string][char]27)+'[0m')
        Write-Host ''
        $manifest=Read-TwmnJson (Get-TwmnManifestPath $script:SetupRoot)
        Write-Host ('v'+(Get-TwmnBuildLabel $manifest $manifest.release)) -ForegroundColor DarkGray
        Write-Host (Get-TwmnString 'title.setup')
    }finally{if($console){[TwmnSetupConsole]::EndHeader($mode)}}
}
function Get-TwmnConsoleLabel([string]$Text, [int]$Width) {
    $result = [Text.StringBuilder]::new()
    $used = 0
    foreach ($character in $Text.ToCharArray()) {
        # CJK glyphs occupy two console
        # cells; do not pad by String.Length and accidentally wrap a menu row.
        $cells = if ([int]$character -ge 0x2E80 -and [int]$character -le 0xFF60) { 2 } else { 1 }
        if ($used + $cells -gt $Width) { break }
        [void]$result.Append($character)
        $used += $cells
    }
    $result.ToString()
}
function Get-TmlnConsoleLines([string]$Text,[int]$Width) {
    $lines=[Collections.Generic.List[string]]::new();$remaining=$Text
    while($remaining.Length){
        $line=Get-TwmnConsoleLabel $remaining $Width
        if(!$line.Length){throw [ArgumentOutOfRangeException]::new('Width')}
        if($line.Length -lt $remaining.Length -and ![char]::IsWhiteSpace($remaining[$line.Length]) -and ![char]::IsWhiteSpace($line[$line.Length-1])){
            $space=$line.LastIndexOf(' ')
            if($space -gt $line.Length/2){$line=$line.Substring(0,$space)}
        }
        $lines.Add($line.TrimEnd());$remaining=$remaining.Substring($line.Length).TrimStart()
    }
    $lines.ToArray()
}
function Select-TwmnChoice([string[]]$Options, [int]$Selected = 0, [string[]]$Descriptions, [int[]]$StayOn=@()) {
    if(!$Descriptions -or $Descriptions.Count -ne $Options.Count -or @($Descriptions | Where-Object {[string]::IsNullOrWhiteSpace($_)}).Count){
        throw [ArgumentException]::new('Each setup option must have a nonempty description.')
    }
    if(!$script:TwmnNavigation){return Select-TwmnChoiceCore $Options $Selected $Descriptions $StayOn}
    Invoke-TwmnNavigationInput ('choice:'+($Options -join "`0")) {
        param($previous)
        Show-TwmnNavigationPage
        $initial=if($previous){[int]$previous.value}else{$Selected}
        $value=Select-TwmnChoiceCore $Options $initial $Descriptions $StayOn
        [pscustomobject]@{value=$value;label=$(if($value -ge 0){$Options[$value]}else{''});cancelled=($value -lt 0)}
    }
}
function Select-TwmnChoiceCore([string[]]$Options, [int]$Selected = 0, [string[]]$Descriptions, [int[]]$StayOn=@()) {
    $foreground = [Console]::ForegroundColor
    $background = [Console]::BackgroundColor
    $cursorVisible = [Console]::CursorVisible
    $width = [Console]::BufferWidth - 1
    $top = [Console]::CursorTop
    $available = [Console]::WindowTop + [Console]::WindowHeight - 1 - $top
    $descriptionRows=1
    foreach($description in $Descriptions){$descriptionRows=[Math]::Max($descriptionRows,@(Get-TmlnConsoleLines $description $width).Count)}
    $descriptionRows=[Math]::Min($descriptionRows,[Math]::Max(1,$available-4))
    $optionRows=[Math]::Min($Options.Count,$available-$descriptionRows-3)
    $rows = $optionRows + $descriptionRows + 3
    $first=0
    try {
        [Console]::CursorVisible = $false
        # Reserve cells without emitting newlines into the terminal's scrollback.
        for($row=0;$row -lt $rows;$row++){
            [Console]::SetCursorPosition(0,$top+$row);[Console]::Write(' '*$width)
        }
        while ($true) {
            if($Selected -lt $first){$first=$Selected}
            if($Selected -ge $first+$optionRows){$first=$Selected-$optionRows+1}
            for ($row = 0; $row -lt $optionRows; ++$row) {
                $index=$first+$row
                [Console]::SetCursorPosition(0, $top + $row)
                [Console]::ForegroundColor = $foreground
                [Console]::BackgroundColor = $background
                [Console]::Write(' ' * $width)
                [Console]::SetCursorPosition(0, $top + $row)
                if ($index -eq $Selected) {
                    [Console]::ForegroundColor = [ConsoleColor]::White
                    [Console]::BackgroundColor = [ConsoleColor]::DarkCyan
                }
                $prefix = if ($index -eq $Selected) { ' > ' } else { '   ' }
                [Console]::Write((Get-TwmnConsoleLabel ($prefix + $Options[$index] + ' ') $width))
            }
            [Console]::ForegroundColor = $foreground
            [Console]::BackgroundColor = $background
            $lines=@(Get-TmlnConsoleLines $Descriptions[$Selected] $width)
            for($row=0;$row -lt $descriptionRows;$row++){
                [Console]::SetCursorPosition(0,$top+$optionRows+1+$row)
                [Console]::Write(' '*$width)
                [Console]::SetCursorPosition(0,$top+$optionRows+1+$row)
                [Console]::ForegroundColor=[ConsoleColor]::DarkGray
                if($row -lt $lines.Count){
                    $line=$lines[$row]
                    if($row -eq $descriptionRows-1 -and $lines.Count -gt $descriptionRows){$line=(Get-TwmnConsoleLabel $line ($width-3))+'...'}
                    [Console]::Write($line)
                }
            }
            [Console]::ForegroundColor = $foreground
            [Console]::SetCursorPosition(0, $top + $optionRows + $descriptionRows + 2)
            $hint=if($script:TwmnNavigation -and $script:TwmnNavigation.records.Count){'menu.backHint'}else{'menu.hint'}
            [Console]::Write((Get-TwmnConsoleLabel (Get-TwmnString $hint) $width))
            $key = [Console]::ReadKey($true).Key
            switch ($key) {
                'UpArrow' { $Selected = ($Selected + $Options.Count - 1) % $Options.Count }
                'DownArrow' { $Selected = ($Selected + 1) % $Options.Count }
                # Staying here must not create another confirmed breadcrumb.
                'Enter' { if($Selected -notin $StayOn){return $Selected} }
                'Escape' { return -1 }
            }
        }
    } finally {
        [Console]::ForegroundColor = $foreground
        [Console]::BackgroundColor = $background
        [Console]::CursorVisible = $cursorVisible
        [Console]::SetCursorPosition(0, $top + $rows)
    }
}
function Select-TwmnFolder([string]$Title) {
    if($script:TwmnNavigation){
        return Invoke-TwmnNavigationInput ('folder:'+$Title) {
            param($previous)
            Show-TwmnNavigationPage
            $value=Select-TwmnFolderCore $Title $(if($previous){[string]$previous.value}else{''})
            [pscustomobject]@{value=$value;label=$value;cancelled=(!$value)}
        }
    }
    Select-TwmnFolderCore $Title
}
function Select-TwmnFolderCore([string]$Title,[string]$Initial='') {
    if(!('TwmnSetupFolderDialog' -as [type])){
        # .NET Framework's FolderBrowserDialog has no address bar. Use the same
        # modern shell contract as the runtime, including on Windows PowerShell 5.1.
        Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
public static class TwmnSetupFolderDialog {
    [ComImport, Guid("DC1C5A9C-E88A-4DDE-A5A1-60F82A20AEF7")]
    class FileOpenDialog {}
    [ComImport, Guid("42F85136-DB7E-439C-85F1-E4075D135FC8"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
    interface IFileDialog {
        [PreserveSig] int Show(IntPtr owner);
        void SetFileTypes(uint count,IntPtr types);
        void SetFileTypeIndex(uint index);
        void GetFileTypeIndex(out uint index);
        void Advise(IntPtr events,out uint cookie);
        void Unadvise(uint cookie);
        void SetOptions(uint options);
        void GetOptions(out uint options);
        void SetDefaultFolder(IShellItem folder);
        void SetFolder(IShellItem folder);
        void GetFolder(out IShellItem folder);
        void GetCurrentSelection(out IShellItem item);
        void SetFileName([MarshalAs(UnmanagedType.LPWStr)] string name);
        void GetFileName(out IntPtr name);
        void SetTitle([MarshalAs(UnmanagedType.LPWStr)] string title);
        void SetOkButtonLabel([MarshalAs(UnmanagedType.LPWStr)] string label);
        void SetFileNameLabel([MarshalAs(UnmanagedType.LPWStr)] string label);
        void GetResult(out IShellItem item);
        void AddPlace(IShellItem item,uint placement);
        void SetDefaultExtension([MarshalAs(UnmanagedType.LPWStr)] string extension);
        void Close(int result);
        void SetClientGuid(ref Guid guid);
        void ClearClientData();
        void SetFilter(IntPtr filter);
    }
    [ComImport, Guid("43826D1E-E718-42EE-BC55-A1E261C37BFE"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
    interface IShellItem {
        void BindToHandler(IntPtr context,ref Guid handler,ref Guid iid,out IntPtr result);
        void GetParent(out IShellItem parent);
        void GetDisplayName(uint format,out IntPtr name);
        void GetAttributes(uint mask,out uint attributes);
        void Compare(IShellItem other,uint hint,out int order);
    }
    [DllImport("shell32.dll",CharSet=CharSet.Unicode,PreserveSig=true)]
    static extern int SHCreateItemFromParsingName(string path,IntPtr context,ref Guid iid,out IShellItem item);
    public static string Select(string title,string initial) {
        var dialog=(IFileDialog)new FileOpenDialog();
        IShellItem folder=null,selected=null;
        try {
            uint options;dialog.GetOptions(out options);
            // PICKFOLDERS | FORCEFILESYSTEM | PATHMUSTEXIST | NOCHANGEDIR.
            dialog.SetOptions(options|0x868);
            dialog.SetTitle(title);
            if(!string.IsNullOrEmpty(initial)) {
                var iid=typeof(IShellItem).GUID;
                Marshal.ThrowExceptionForHR(SHCreateItemFromParsingName(initial,IntPtr.Zero,ref iid,out folder));
                dialog.SetFolder(folder);
            }
            var shown=dialog.Show(IntPtr.Zero);
            if(shown==unchecked((int)0x800704C7))return "";
            Marshal.ThrowExceptionForHR(shown);
            dialog.GetResult(out selected);
            IntPtr name;selected.GetDisplayName(0x80058000,out name); // SIGDN_FILESYSPATH
            try{return Marshal.PtrToStringUni(name);}finally{Marshal.FreeCoTaskMem(name);}
        } finally {
            if(selected!=null)Marshal.ReleaseComObject(selected);
            if(folder!=null)Marshal.ReleaseComObject(folder);
            Marshal.ReleaseComObject(dialog);
        }
    }
}
'@
    }
    [TwmnSetupFolderDialog]::Select($Title,$Initial)
}
function Read-TwmnInput([string]$Prompt) {
    if(!$script:TwmnNavigation){return Read-Host $Prompt}
    Invoke-TwmnNavigationInput ('text:'+$Prompt) {
        param($previous)
        Show-TwmnNavigationPage
        Write-Host $Prompt
        Write-Host (Get-TwmnString 'menu.inputHint')
        $text=[Text.StringBuilder]::new();if($previous){[void]$text.Append([string]$previous.value)}
        $top=[Console]::CursorTop;$shown=0
        while($true){
            [Console]::SetCursorPosition(0,$top);[Console]::Write((' '*$shown));[Console]::SetCursorPosition(0,$top);[Console]::Write($text.ToString())
            $shown=0;foreach($ch in $text.ToString().ToCharArray()){$shown+=$(if([int]$ch -ge 0x2e80 -and [int]$ch -le 0xff60){2}else{1})}
            $key=[Console]::ReadKey($true)
            if($key.Key -eq 'Escape'){return [pscustomobject]@{value='';label='';cancelled=$true}}
            if($key.Key -eq 'Enter'){[Console]::WriteLine();return [pscustomobject]@{value=$text.ToString();label=$text.ToString();cancelled=$false}}
            if($key.Key -eq 'Backspace'){if($text.Length){[void]$text.Remove($text.Length-1,1)}}
            elseif(![char]::IsControl($key.KeyChar)){[void]$text.Append($key.KeyChar)}
        }
    }
}
function Select-TwmnTarget([switch]$AllowRunning,[ref]$UpdateOnly) {
    $options=@((Get-TwmnString 'target.installedGames'),(Get-TwmnString 'target.folder'), (Get-TwmnString 'target.exe'), (Get-TwmnString 'target.manual'))
    $descriptions=@((Get-TwmnString 'choice.targetInstalledGames'),(Get-TwmnString 'choice.targetFolder'),(Get-TwmnString 'choice.targetExe'),(Get-TwmnString 'choice.targetManual'))
    if($AllowRunning){
        $options+=Get-TwmnString 'target.runningEntry'
        $descriptions+=Get-TwmnString 'choice.targetRunning'
    }
    if($null -ne $UpdateOnly){
        $UpdateOnly.Value=$false
        $options+=Get-TwmnString 'menu.updateOnly'
        $descriptions+=Get-TwmnString 'choice.updateOnly'
    }
    $choice = Select-TwmnChoice $options -Descriptions $descriptions
    if($null -ne $UpdateOnly -and $choice -eq ($options.Count-1)){$UpdateOnly.Value=$true;return ''}
    if($choice -eq 0){return Select-TmlnInstalledGame}
    if($choice -gt 0){$choice--}
    if($AllowRunning -and $choice -eq 3){
        $root=Select-TwmnFolder (Get-TwmnString 'target.dialog')
        if($root){return Select-TwmnRunningDirectory (Get-TwmnDirectory $root)}
        return ''
    }
    if ($choice -eq 0) { return Select-TwmnFolder (Get-TwmnString 'target.dialog') }
    if ($choice -eq 2) { return (Read-TwmnInput (Get-TwmnString 'target.path')).Trim().Trim('"') }
    if ($choice -ne 1) { return '' }
    $read={
        param($previous)
        if($script:TwmnNavigation){Show-TwmnNavigationPage}
        Add-Type -AssemblyName System.Windows.Forms
        $dialog=New-Object Windows.Forms.OpenFileDialog
        # Only the executable's parent directory is needed. Xbox executables can
        # deny reads; keep existence checks without requiring an openable file.
        $dialog.ValidateNames=$false
        try{$dialog.Filter=Get-TwmnString 'target.filter';if($previous){$dialog.FileName=$previous.value};$value=if($dialog.ShowDialog() -eq [Windows.Forms.DialogResult]::OK){$dialog.FileName}else{''};[pscustomobject]@{value=$value;label=$value;cancelled=(!$value)}}finally{$dialog.Dispose()}
    }
    if($script:TwmnNavigation){Invoke-TwmnNavigationInput 'game-exe' $read}else{(& $read $null).value}
}
function Get-TwmnTargetLabel($Candidate,[string]$Root) {
    $relative=if($Candidate.directory -ieq $Root){Get-TwmnString 'target.here'}else{$Candidate.directory.Substring($Root.TrimEnd('\').Length).TrimStart('\')}
    $name=if($Candidate.title){$Candidate.title -replace '[\r\n\t]',' '}else{[IO.Path]::GetFileName($Candidate.executable)}
    Get-TwmnString 'target.candidate' @($name,$relative)
}
function Select-TwmnRunningDirectory([string]$Root) {
    Assert-TwmnPlainPath $Root
    while($true){
        Set-TwmnNavigationDetails @((Get-TwmnString 'target.startGame'),$Root)
        if((Select-TwmnChoice @((Get-TwmnString 'target.detectNow'),(Get-TwmnString 'target.back')) -Descriptions @((Get-TwmnString 'choice.detectRunning'),(Get-TwmnString 'choice.back'))) -ne 0){return ''}
        Show-TmlnProcessing 'operation.findRunning'
        $candidates=@(Get-TwmnRunningTargets $Root)
        if(!$candidates.Count){Set-TwmnNavigationDetails @((Get-TwmnString 'target.noRunning'),$Root);continue}
        $options=@($candidates|ForEach-Object {Get-TwmnTargetLabel $_ $Root})+@((Get-TwmnString 'target.rescan'),(Get-TwmnString 'target.back'))
        $descriptions=@($candidates|ForEach-Object {Get-TwmnString 'choice.targetCandidate' @($_.executable)})+@((Get-TwmnString 'choice.detectRunning'),(Get-TwmnString 'choice.back'))
        $choice=Select-TwmnChoice $options -Descriptions $descriptions
        if($choice -lt 0 -or $choice -eq $candidates.Count+1){return ''}
        if($choice -eq $candidates.Count){continue}
        return $candidates[$choice].directory
    }
}
function Select-TwmnInstallDirectory([string]$Target,[string]$PublicRoot,[switch]$NonInteractive) {
    $directory=Get-TwmnDirectory $Target
    Show-TmlnProcessing 'operation.findGame'
    $registered=@(Get-TwmnRegisteredTargets $directory $PublicRoot)
    if(@($registered|Where-Object {$_.directory -ieq $directory}).Count){return $directory}
    $scan=Get-TwmnStaticTargets $Target
    if($scan.candidates.Count -eq 1 -and @($registered|Where-Object {$_.directory -ieq $scan.candidates[0].directory}).Count){return $scan.candidates[0].directory}
    if($scan.explicitExe){return $scan.candidates[0].directory}
    if($NonInteractive){
        if($scan.candidates.Count -gt 1){throw (Get-TwmnString 'target.ambiguous' @($directory))}
        if($scan.candidates.Count){return $scan.candidates[0].directory}
        return $directory # An explicit noninteractive directory remains a manual target.
    }
    while($true){
        Set-TwmnNavigationDetails @((Get-TwmnString 'target.chooseDirectory'),$directory)
        $targets=@($scan.candidates)
        $options=@(if($targets.Count){$targets|ForEach-Object {Get-TwmnTargetLabel $_ $scan.root}}else{Get-TwmnString 'target.useSelected' @($directory)})
        $count=$options.Count
        $descriptions=@(if($targets.Count){$targets|ForEach-Object {Get-TwmnString 'choice.targetCandidate' @($_.executable)}}else{Get-TwmnString 'choice.targetDirectory'})
        $choice=Select-TwmnChoice ($options+@((Get-TwmnString 'target.fromRunning'),(Get-TwmnString 'target.manualDirectory'))) -Descriptions ($descriptions+@((Get-TwmnString 'choice.targetRunning'),(Get-TwmnString 'choice.targetDirectory')))
        if($choice -lt 0){return ''}
        if($choice -lt $count){if($targets.Count){return $targets[$choice].directory};return $directory}
        if($choice -eq $count){$selected=Select-TwmnRunningDirectory $scan.root}
        else{$selected=Select-TwmnFolder (Get-TwmnString 'target.manualDirectory')}
        if($selected){return Get-TwmnDirectory $selected}
    }
}
function Confirm-TwmnGameClosed([string]$Directory) {
    Show-TmlnProcessing 'operation.checkProcesses'
    while(@(Get-TwmnDirectoryProcesses $Directory).Count){
        Set-TwmnNavigationDetails @((Get-TwmnString 'target.closeGame'),$Directory)
        if((Select-TwmnChoice @((Get-TwmnString 'target.closedContinue'),(Get-TwmnString 'common.cancel')) -Descriptions @((Get-TwmnString 'choice.closedContinue'),(Get-TwmnString 'choice.cancel'))) -ne 0){return $false}
    }
    $true
}
function Select-TwmnRegisteredDirectory([string]$Directory,[string]$PublicRoot,[switch]$NonInteractive) {
    # Closed receipts may locate a nested game, but never own later files.
    $records=@(Get-TwmnRegisteredTargets $Directory $PublicRoot -IncludeRemoved)
    if(@($records|Where-Object {$_.directory -ieq $Directory}).Count -or !$records.Count){return $Directory}
    if($records.Count -eq 1){return $records[0].directory}
    if($NonInteractive){throw (Get-TwmnString 'target.ambiguous' @($Directory))}
    Set-TwmnNavigationDetails @((Get-TwmnString 'target.chooseInstalled'))
    $choice=Select-TwmnChoice @($records|ForEach-Object {$_.directory}) -Descriptions @($records|ForEach-Object {Get-TwmnString 'choice.registeredTarget'})
    if($choice -lt 0){return ''}
    $records[$choice].directory
}
function Select-TwmnPluginEnvironment($Catalog) {
    while($true){
        $entries=@($Catalog.entries)
        if(!$entries.Count){throw (Get-TwmnString 'plugin.empty')}
        $labels=@(foreach($entry in $entries){
            $label=$entry.displayLabel
            if($entry.id -ceq $Catalog.laneA){$label+=(Get-TwmnString 'plugin.laneA')}
            if($entry.id -ceq $Catalog.laneB){$label+=(Get-TwmnString 'plugin.laneB')}
            if($entry.uninitialized){$label+=(Get-TwmnString 'plugin.uninitialized')}elseif(!$entry.available){$label+=(Get-TwmnString 'plugin.disabled')}
            $label
        })
        $initial=0
        for($i=0;$i -lt $entries.Count;$i++){if($entries[$i].available -and $entries[$i].id -in @($Catalog.laneA,$Catalog.laneB)){$initial=$i;break}}
        $descriptions=@($entries|ForEach-Object {
            $description=Get-TwmnString 'choice.environment' @($_.packageDirectory)
            if($_.uninitialized -or !$_.available){$description+=' '+(Get-TwmnString 'plugin.reason' @($_.reason))}
            $description
        })
        $index=Select-TwmnChoice $labels $initial -Descriptions $descriptions
        if($index -lt 0){return ''}
        if($entries[$index].available -and !$entries[$index].uninitialized){return $entries[$index].id}
        Set-TwmnNavigationDetails @((Get-TwmnString 'plugin.reason' @($entries[$index].reason)))
    }
}
function Select-TwmnWorkspace([string]$Initial) {
    Set-TwmnNavigationDetails @((Get-TwmnString 'workspace.label'),$Initial)
    $choice = Select-TwmnChoice @((Get-TwmnString 'workspace.current'), (Get-TwmnString 'workspace.other'), (Get-TwmnString 'target.manual')) -Descriptions @((Get-TwmnString 'choice.workspaceCurrent'),(Get-TwmnString 'choice.workspaceFolder'),(Get-TwmnString 'choice.workspaceManual'))
    if ($choice -eq 0) { return $Initial }
    if ($choice -eq 1) { return Select-TwmnFolder (Get-TwmnString 'workspace.dialog') }
    if ($choice -eq 2) {
        $path = (Read-TwmnInput (Get-TwmnString 'target.path')).Trim().Trim('"')
        if ($path) { return $path }
        return $Initial
    }
    ''
}
function Select-TwmnInstallWorkspace([string]$Root, [string]$Workspace) {
    if ($Workspace) { return $Workspace }
    $saved = Get-TwmnIniValue (Get-TwmnTextOrEmpty (Join-Path $Root 'Settings.ini')) 'General' 'workspace'
    if ($saved) { return $saved }
    Select-TwmnWorkspace (Join-Path $Root 'Workspace')
}
function Get-TwmnPanelShortcut([string]$Settings, [string]$Runtime, [string]$GameDirectory='') {
    $configuration = Invoke-TwmnSettingsLock { Get-TwmnTextOrEmpty $Settings }
    $defaults = (Read-TwmnJson (Join-Path $Runtime 'package.json')).panelShortcut
    $key = Get-TwmnIniValue $configuration 'UI' 'PanelKey'
    $modifiers = Get-TwmnIniValue $configuration 'UI' 'PanelModifiers'
    if ($null -eq $key -or $key -eq '') { $key = $defaults.key }
    if ($null -eq $modifiers -or $modifiers -eq '') { $modifiers = $defaults.modifiers }
    if($GameDirectory){
        $local=Get-TwmnTextOrEmpty (Join-Path $GameDirectory 'ReShade.ini')
        $ownKey=Get-TwmnIniValue $local 'TwinmeleonUIOverrides' 'PanelKey'
        $ownModifiers=Get-TwmnIniValue $local 'TwinmeleonUIOverrides' 'PanelModifiers'
        if($null -ne $ownKey){$key=$ownKey}
        if($null -ne $ownModifiers){$modifiers=$ownModifiers}
    }
    $key = [uint32]$key
    $modifiers = [uint32]$modifiers
    if (!$key) { return '' }
    Add-Type -AssemblyName System.Windows.Forms
    $name = if ($key -ge 48 -and $key -le 57) { [string][char]$key } else { ([Windows.Forms.Keys]$key).ToString() }
    $parts = @()
    # Match panel_state::key_binding: Ctrl=1, Alt=2, Shift=4.
    if ($modifiers -band 1) { $parts += 'Ctrl' }
    if ($modifiers -band 2) { $parts += 'Alt' }
    if ($modifiers -band 4) { $parts += 'Shift' }
    ($parts + $name) -join '+'
}
