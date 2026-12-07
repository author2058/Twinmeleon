$script:TmlnPackageArchiveDirectory=Join-Path $PSScriptRoot '../build/packages'
function Get-TwmnPackageMembers($Manifest) {
    @('package.json')+@($Manifest.files|ForEach-Object {'resources/runtime/'+$_.path})+
        @($Manifest.setupFiles|ForEach-Object {$_.path.Replace('\','/')})
}
function Assert-TwmnPackageLayout([string]$Directory,$Manifest) {
    $root=[IO.Path]::GetFullPath($Directory).TrimEnd('\','/')
    $rootFiles=@('Setup.bat','README.zh-CN.md','README.en.md','THIRD_PARTY_NOTICES.txt','package.json')
    foreach($name in $rootFiles){if(![IO.File]::Exists((Join-Path $root $name))){throw ('Missing package root file: '+$name)}}
    $files=[Collections.Generic.HashSet[string]]::new([StringComparer]::OrdinalIgnoreCase)
    $directories=[Collections.Generic.HashSet[string]]::new([StringComparer]::OrdinalIgnoreCase)
    foreach($relative in Get-TwmnPackageMembers $Manifest){
        if($relative -notin $rootFiles -and !$relative.StartsWith('resources/',[StringComparison]::Ordinal)){throw ('Unexpected package location: '+$relative)}
        if(!$files.Add($relative)){throw ('Duplicate package entry: '+$relative)}
        $parent=$relative
        while($parent.Contains('/')){$parent=$parent.Substring(0,$parent.LastIndexOf('/'));[void]$directories.Add($parent)}
    }
    foreach($item in Get-ChildItem -LiteralPath $root -Recurse -Force){
        Assert-TwmnPlainPath $item.FullName
        $relative=$item.FullName.Substring($root.Length+1).Replace('\','/')
        if($item.PSIsContainer){$known=$directories.Contains($relative)}else{$known=$files.Remove($relative)}
        if(!$known){throw ('Unlisted package entry: '+$relative)}
    }
    if($files.Count){throw ('Missing package entries: '+(($files|Sort-Object)-join ', '))}
}
function Write-TwmnPackageArchive([string]$Directory,[string]$Path,$Manifest,[switch]$NoOverwrite) {
    $Directory=[IO.Path]::GetFullPath($Directory);$Path=[IO.Path]::GetFullPath($Path)
    if(Test-TwmnWithin $Directory $Path){throw 'The archive must be outside its input directory.'}
    if($NoOverwrite -and [IO.File]::Exists($Path)){throw ('Archive already exists: '+$Path)}
    Assert-TwmnPackageLayout $Directory $Manifest
    [void][IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($Path))
    Add-Type -AssemblyName System.IO.Compression
    Add-Type -AssemblyName System.IO.Compression.FileSystem
    Publish-TwmnFile $Path {
        param($temporary)
        $zip=[IO.Compression.ZipFile]::Open($temporary,[IO.Compression.ZipArchiveMode]::Create,$script:TwmnUtf8)
        try {
            $time=if($Manifest.PSObject.Properties['publishedAt']){$Manifest.publishedAt}else{$Manifest.createdAt}
            $stamp=[DateTimeOffset]::Parse($time,[Globalization.CultureInfo]::InvariantCulture)
            $zip.CreateEntry('Twinmeleon/').LastWriteTime=$stamp
            $members=Get-TwmnPackageMembers $Manifest
            foreach($relative in @($members|Sort-Object -Unique)){
                $file=Get-Item -LiteralPath (Join-Path $Directory $relative) -ErrorAction Stop
                if(!(Test-TwmnWithin $Directory $file.FullName)){throw 'A package entry leaves its input directory.'}
                $entry=$zip.CreateEntry('Twinmeleon/'+$relative,[IO.Compression.CompressionLevel]::Optimal)
                $entry.LastWriteTime=$stamp
                $stream=$entry.Open()
                try{
                    if($relative -ceq 'package.json'){
                        $bytes=$script:TwmnUtf8.GetBytes(($Manifest|ConvertTo-Json -Depth 16)+"`n");$stream.Write($bytes,0,$bytes.Length)
                    }else{
                        $source=[IO.File]::OpenRead($file.FullName)
                        try{$source.CopyTo($stream)}finally{$source.Dispose()}
                    }
                }finally{$stream.Dispose()}
            }
        }finally{$zip.Dispose()}
    } 'write-package-archive' $Directory
}
