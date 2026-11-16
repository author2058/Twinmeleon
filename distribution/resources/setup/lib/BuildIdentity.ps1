# Embedded product metadata is read as data; no DLL entry point is executed.
$script:TwmnIdentityUtf8=[Text.UTF8Encoding]::new($false,$true)
function Assert-TwmnBuildIdentity($Identity) {
    if($Identity.format -ne 1 -or $Identity.version -cnotmatch '^\d+\.\d+\.\d+$' -or
       [string]$Identity.build -cnotmatch '^[1-9][0-9]*$' -or [long]$Identity.build -lt 1001 -or
       $Identity.commit -cnotmatch '^[a-f0-9]{40}$' -or $Identity.dirty -isnot [bool]){throw 'Invalid Twinmeleon build identity.'}
}
function Get-TwmnBuildLabel($Identity,[string]$Release='') {
    if($Release -and $Release -cnotmatch '^(final|beta[1-9][0-9]*)$'){throw 'Release must be final or beta followed by a positive integer.'}
    if($Release){return $Identity.version+'-'+$Release}
    $Identity.version+'-build'+$Identity.build+$(if($Identity.dirty){'-dirty'})
}
function Initialize-TwmnResourceApi {
    if(!('TwmnBuildResource' -as [type])){
        # MSBuild exports native LIB paths, including optional ATL directories.
        # The managed compiler needs none of them; restore the caller afterwards.
        $savedBuildLib=$env:LIB
        try {
        $env:LIB=$null
        Add-Type -TypeDefinition @'
using System;
using System.ComponentModel;
using System.IO;
using System.Runtime.InteropServices;
public static class TwmnBuildResource {
    [DllImport("kernel32.dll",CharSet=CharSet.Unicode,SetLastError=true)] static extern IntPtr LoadLibraryExW(string path,IntPtr file,uint flags);
    [DllImport("kernel32.dll",SetLastError=true)] static extern bool FreeLibrary(IntPtr module);
    [DllImport("kernel32.dll",CharSet=CharSet.Unicode,SetLastError=true)] static extern IntPtr FindResourceW(IntPtr module,IntPtr name,IntPtr type);
    [DllImport("kernel32.dll",SetLastError=true)] static extern uint SizeofResource(IntPtr module,IntPtr resource);
    [DllImport("kernel32.dll",SetLastError=true)] static extern IntPtr LoadResource(IntPtr module,IntPtr resource);
    [DllImport("kernel32.dll",SetLastError=true)] static extern IntPtr LockResource(IntPtr resource);
    [DllImport("kernel32.dll",CharSet=CharSet.Unicode,SetLastError=true)] static extern IntPtr BeginUpdateResourceW(string path,bool deleteExisting);
    [DllImport("kernel32.dll",CharSet=CharSet.Unicode,SetLastError=true)] static extern bool UpdateResourceW(IntPtr update,IntPtr type,IntPtr name,ushort language,byte[] bytes,uint count);
    [DllImport("kernel32.dll",CharSet=CharSet.Unicode,SetLastError=true)] static extern bool EndUpdateResourceW(IntPtr update,bool discard);
    public static byte[] Read(string path,int id) {
        var module=LoadLibraryExW(path,IntPtr.Zero,0x22); // DATAFILE | IMAGE_RESOURCE
        if(module==IntPtr.Zero)throw new Win32Exception(Marshal.GetLastWin32Error(),path);
        try {
            var entry=FindResourceW(module,new IntPtr(id),new IntPtr(10));
            if(entry==IntPtr.Zero)return null;
            var size=SizeofResource(module,entry);var data=LockResource(LoadResource(module,entry));
            if(data==IntPtr.Zero||size==0)throw new Win32Exception(Marshal.GetLastWin32Error(),path);
            var bytes=new byte[size];Marshal.Copy(data,bytes,0,bytes.Length);return bytes;
        } finally {FreeLibrary(module);}
    }
    public static void Write(string path,byte[] bytes,int id) {
        var update=BeginUpdateResourceW(path,false);
        if(update==IntPtr.Zero)throw new Win32Exception(Marshal.GetLastWin32Error(),path);
        if(!UpdateResourceW(update,new IntPtr(10),new IntPtr(id),0,bytes,(uint)bytes.Length)){
            var error=new Win32Exception(Marshal.GetLastWin32Error(),path);
            if(!EndUpdateResourceW(update,true))error.Data["resourceDiscardError"]=Marshal.GetLastWin32Error();
            throw error;
        }
        if(!EndUpdateResourceW(update,false))throw new Win32Exception(Marshal.GetLastWin32Error(),path);
    }
}
'@
        }finally{$env:LIB=$savedBuildLib}
    }
}
function Read-TwmnArtifactIdentity([string]$Path,[switch]$AllowMissing) {
    Initialize-TwmnResourceApi
    $bytes=[TwmnBuildResource]::Read([IO.Path]::GetFullPath($Path),65001)
    if($null -eq $bytes){if($AllowMissing){return $null};throw ('Twinmeleon build identity is missing: '+$Path)}
    $text=$script:TwmnIdentityUtf8.GetString($bytes)
    if($text.Length -and $text[0] -eq [char]0xFEFF){throw 'Build identity requires UTF-8 without BOM.'}
    $identity=$text|ConvertFrom-Json
    Assert-TwmnBuildIdentity $identity
    $identity
}
