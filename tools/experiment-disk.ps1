# Count allocated file content once per NTFS file identity, including hard links.
if(!(Get-Command Get-ExperimentFiles -ErrorAction SilentlyContinue)){. (Join-Path $PSScriptRoot 'experiment-storage.ps1')}
if (!('TwmnExperimentDisk' -as [type])) {
    Add-Type -TypeDefinition @'
using System;
using System.ComponentModel;
using System.IO;
using System.Runtime.InteropServices;
using Microsoft.Win32.SafeHandles;
public static class TwmnExperimentDisk {
    [StructLayout(LayoutKind.Sequential)] struct Info {
        public uint attributes; public System.Runtime.InteropServices.ComTypes.FILETIME created,accessed,written;
        public uint volume,sizeHigh,sizeLow,links,indexHigh,indexLow;
    }
    [StructLayout(LayoutKind.Sequential)] struct StandardInfo {
        public long allocated,end;public uint links;[MarshalAs(UnmanagedType.U1)]public bool deleted;[MarshalAs(UnmanagedType.U1)]public bool directory;
    }
    [DllImport("kernel32.dll",SetLastError=true)] static extern bool GetFileInformationByHandle(SafeFileHandle handle,out Info info);
    [DllImport("kernel32.dll",SetLastError=true)] static extern bool GetFileInformationByHandleEx(SafeFileHandle handle,int kind,out StandardInfo info,uint bytes);
    [DllImport("kernel32.dll",CharSet=CharSet.Unicode,SetLastError=true)] static extern bool CreateHardLinkW(string path,string existing,IntPtr security);
    public static void Link(string path,string existing){if(!CreateHardLinkW(path,existing,IntPtr.Zero))throw new Win32Exception(Marshal.GetLastWin32Error(),path);}
    public sealed class Item { public string identity; public long logicalBytes,allocatedBytes; public uint links; }
    public static Item Read(string path) {
        using (var stream=new FileStream(path,FileMode.Open,FileAccess.Read,FileShare.ReadWrite|FileShare.Delete)) {
            Info info;
            if(!GetFileInformationByHandle(stream.SafeFileHandle,out info))throw new Win32Exception(Marshal.GetLastWin32Error(),path);
            StandardInfo standard;
            if(!GetFileInformationByHandleEx(stream.SafeFileHandle,1,out standard,(uint)Marshal.SizeOf(typeof(StandardInfo))))throw new Win32Exception(Marshal.GetLastWin32Error(),path);
            return new Item{identity=info.volume.ToString("X8")+":"+info.indexHigh.ToString("X8")+info.indexLow.ToString("X8"),
                logicalBytes=standard.end,allocatedBytes=standard.allocated,links=standard.links};
        }
    }
}
'@
}
function Get-ExperimentCatalogIdentities([string]$Directory) {
    $identities=[Collections.Generic.HashSet[string]]::new()
    $metadata=Join-Path $Directory 'catalog/catalog.json'
    # Only checkout measurements borrow the shared store's allocation. Measuring
    # the catalog directory itself must continue to count its actual files.
    if((Test-Path -LiteralPath (Join-Path $Directory '.git')) -and [IO.File]::Exists($metadata)){
        $common=@(& git -C $Directory rev-parse --path-format=absolute --git-common-dir)
        if($LASTEXITCODE -ne 0 -or $common.Count -ne 1){throw 'Cannot locate the shared catalog for disk accounting.'}
        $store=Join-Path (Split-Path -Parent $common[0]) 'catalog/objects'
        $catalog=$script:ExperimentUtf8.GetString([IO.File]::ReadAllBytes($metadata))|ConvertFrom-Json
        foreach($entry in $catalog.entries){foreach($asset in $entry.artifacts){
            if($asset.sha256 -notmatch '^[a-f0-9]{64}$' -or !$asset.fileName -or
                $asset.fileName -match '[\\/:]' -or $asset.fileName -in '.','..'){
                throw 'Invalid catalog artifact path in disk accounting.'
            }
            $path=Join-Path $store ($asset.sha256+'/'+$asset.fileName)
            if([IO.File]::Exists($path)){[void]$identities.Add([TwmnExperimentDisk]::Read($path).identity)}
        }}
    }
    ,$identities
}
function Get-ExperimentDiskUsage([string]$Directory,[switch]$ExcludeTemp) {
    $ErrorActionPreference='Stop'
    $seen=[Collections.Generic.HashSet[string]]::new()
    $catalog=Get-ExperimentCatalogIdentities $Directory
    [int64]$logical=0;[int64]$allocated=0;[int64]$count=0
    [int64]$referenced=0;[int64]$shared=0;[int64]$sharedFiles=0
    $excluded=@('.git','worktrees','catalog/objects')
    if($ExcludeTemp){$excluded+='Temp'}
    foreach($file in Get-ExperimentFiles $Directory -SkipReparse -ExcludeRootDirectory $excluded){
        $item=[TwmnExperimentDisk]::Read($file.FullName)
        $logical += $item.logicalBytes; ++$count
        if($seen.Add($item.identity)){
            $referenced += $item.allocatedBytes
            if($catalog.Contains($item.identity)){$shared += $item.allocatedBytes;++$sharedFiles}
            else{$allocated += $item.allocatedBytes}
        }
    }
    [pscustomobject]@{directory=[IO.Path]::GetFullPath($Directory);files=$count;uniqueFiles=$seen.Count;logicalBytes=$logical;allocatedBytes=$allocated;totalAllocatedBytes=$referenced;catalogSharedAllocatedBytes=$shared;catalogSharedUniqueFiles=$sharedFiles;excludesTemp=[bool]$ExcludeTemp}
}

function Assert-ExperimentBudget([string]$Root,[ValidateSet('steady','dynamic')][string]$Phase='steady',[int64]$ReserveBytes=0,$Usage=$null) {
    $storage=Get-ExperimentStorage $Root
    # Temp has its own budget. The steady checkout excludes it; the existing
    # dynamic budget still measures the complete active-task footprint.
    if(!$Usage){$Usage=Get-ExperimentDiskUsage $storage.root -ExcludeTemp:($Phase -eq 'steady')}
    $limit=$(if($Phase -eq 'dynamic'){$storage.policy.maxWorktreeDynamicBytes}else{$storage.policy.maxWorktreeSteadyBytes})
    if($Usage.allocatedBytes+$ReserveBytes -gt $limit){throw "Worktree $Phase budget exceeded: $($Usage.allocatedBytes) allocated bytes + $ReserveBytes requested, limit $limit. Finish compaction before continuing."}
    $Usage
}
