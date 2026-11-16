# One message catalogue per language; installation and cleanup share the same flow.
function Get-TwmnPreferredUILanguage {
    if(!('TwmnSetupLanguage' -as [type])){
        Add-Type -TypeDefinition @'
using System;
using System.ComponentModel;
using System.Runtime.InteropServices;
using System.Text;
public static class TwmnSetupLanguage {
    [DllImport("kernel32.dll", CharSet=CharSet.Unicode, SetLastError=true)]
    static extern bool GetUserPreferredUILanguages(uint flags, out uint count, StringBuilder buffer, ref uint size);
    public static string FirstPreference() {
        uint count, size=0;
        if(!GetUserPreferredUILanguages(8, out count, null, ref size))
            throw new Win32Exception(Marshal.GetLastWin32Error());
        var buffer=new StringBuilder((int)size);
        if(!GetUserPreferredUILanguages(8, out count, buffer, ref size))
            throw new Win32Exception(Marshal.GetLastWin32Error());
        return buffer.ToString().Split('\0')[0];
    }
}
'@
    }
    [TwmnSetupLanguage]::FirstPreference()
}
function Resolve-TwmnLanguage([string]$Directory,[string]$Preference) {
    # Use the first Windows UI preference, not region/number formatting or a
    # later fallback language. Culture parents map zh-CN/zh-SG to zh-Hans;
    # Traditional Chinese does not pass through the Simplified catalogue.
    $candidate=$Preference
    while($candidate){
        if($candidate -match '^[A-Za-z0-9]+(?:-[A-Za-z0-9]+)*$' -and
           [IO.File]::Exists((Join-Path $Directory ($candidate+'.json')))){return $candidate}
        try{$candidate=[Globalization.CultureInfo]::GetCultureInfo($candidate).Parent.Name}
        catch [Globalization.CultureNotFoundException]{
            $separator=$candidate.LastIndexOf('-')
            $candidate=if($separator -gt 0){$candidate.Substring(0,$separator)}else{''}
        }
    }
    'en'
}
function Initialize-TwmnLanguage([string]$Directory,[string]$Language='auto') {
    if($Language -eq 'auto'){$Language=Get-TwmnPreferredUILanguage}
    $script:TwmnSetupLanguage=Resolve-TwmnLanguage $Directory $Language
    $script:TwmnLanguagePath=Join-Path $Directory ($script:TwmnSetupLanguage+'.json')
    $utf8=[Text.UTF8Encoding]::new($false,$true)
    $content=$utf8.GetString([IO.File]::ReadAllBytes($script:TwmnLanguagePath))
    if($content.Length -and $content[0] -eq [char]0xFEFF){throw "Installer language files must use UTF-8 without BOM: $script:TwmnLanguagePath"}
    $script:TwmnMessages=@{}
    foreach($property in ($content | ConvertFrom-Json).PSObject.Properties){$script:TwmnMessages[$property.Name]=[string]$property.Value}
}
function Get-TwmnString([string]$Key,[object[]]$Arguments=@()) {
    if(!$script:TwmnMessages.ContainsKey($Key)){
        throw "Installer language file is incomplete. Extract the installation package again: $Key ($script:TwmnLanguagePath)"
    }
    [string]::Format([Globalization.CultureInfo]::InvariantCulture,$script:TwmnMessages[$Key],$Arguments)
}
