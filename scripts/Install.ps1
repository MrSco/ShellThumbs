param(
    [string]$DllPath
)
$ErrorActionPreference = 'Stop'

if (-not $DllPath) {
    $searchPaths = @(
        (Join-Path $env:LOCALAPPDATA "ShellThumbs\ShellThumbs.dll"),
        (Join-Path $PSScriptRoot "ShellThumbs.dll"),
        (Join-Path $PSScriptRoot "release\ShellThumbs.dll"),
        (Join-Path $PSScriptRoot "x64\Release\ShellThumbs.dll")
    )
    foreach ($p in $searchPaths) {
        if (Test-Path $p) {
            $DllPath = $p
            break
        }
    }
}
if (-not $DllPath) { throw "ShellThumbs.dll not found!" }
$DllPath = [System.IO.Path]::GetFullPath($DllPath)

Write-Host "Target DLL: $DllPath" -ForegroundColor Cyan

# Terminate locking surrogates
foreach ($p in Get-Process prevhost -ErrorAction SilentlyContinue) { try { $p.Kill() } catch {} }
foreach ($p in Get-Process dllhost -ErrorAction SilentlyContinue) { try { $p.Kill() } catch {} }
Start-Sleep -Milliseconds 100

# Set Low IL permissions
try {
    $dllDir = [System.IO.Path]::GetDirectoryName($DllPath)
    Start-Process icacls -ArgumentList "`"$dllDir`" /grant `"*S-1-15-2-1:(OI)(CI)RX`" /grant `"*S-1-15-2-2:(OI)(CI)RX`"" -NoNewWindow -Wait -ErrorAction SilentlyContinue
    Start-Process icacls -ArgumentList "`"$DllPath`" /setintegritylevel L" -NoNewWindow -Wait -ErrorAction SilentlyContinue
} catch {}

$ITHUMB = "{E357FCCD-A995-4576-B01F-234630154E96}"
$IPREV  = "{8895B1C6-B41F-4C1C-A562-0D564250836F}"
$APPID  = "{6d2b5079-2f0b-48dd-ab7f-97cec514d30b}"

$cu = [Microsoft.Win32.Registry]::CurrentUser
$phKey = $cu.CreateSubKey("Software\Microsoft\Windows\CurrentVersion\PreviewHandlers")

# List of primary formats
$formats = @(
    # 2D Vector & Publishing
    @{ Ext = '.svg';   Name = 'Vector Graphic';            Thumb = '{0F53D95A-FA8C-4A0C-9A53-1B6E0C9E7F41}'; Prev = '{D6E31A62-5A73-4B2C-A5CE-4E30F7C7DAB9}' },
    @{ Ext = '.ai';    Name = 'Adobe Illustrator';         Thumb = '{72692306-8B4F-4A27-BACB-57F42248EA8C}'; Prev = '{656867F1-624A-4FA9-B8D9-74300DA50563}' },
    @{ Ext = '.eps';   Name = 'Encapsulated PostScript';   Thumb = '{06AD8141-16DD-40EB-B73F-E5A5E7663775}'; Prev = '{6FB3E55C-3D66-4445-B301-18146B2E94D0}' },
    @{ Ext = '.psd';   Name = 'Adobe Photoshop';           Thumb = '{C52E9C21-3A85-4E5B-9B54-383C7E55F7B1}'; Prev = '{C52E9C22-3A85-4E5B-9B54-383C7E55F7B2}' },
    @{ Ext = '.indd';  Name = 'Adobe InDesign';            Thumb = '{A31C2B10-7E54-4F3A-B921-3E8C45F6A1D0}'; Prev = '{A31C2B11-7E54-4F3A-B921-3E8C45F6A1D1}' },
    @{ Ext = '.idml';  Name = 'InDesign Markup';           Thumb = '{A31C2B12-7E54-4F3A-B921-3E8C45F6A1D2}'; Prev = '{A31C2B13-7E54-4F3A-B921-3E8C45F6A1D3}' },
    @{ Ext = '.cdr';   Name = 'CorelDRAW';                 Thumb = '{21048241-1A27-4D1F-95F8-2A9FFC39B9E6}'; Prev = '{D61CBB58-6DF2-425C-A400-6F2D2B306A65}' },
    @{ Ext = '.pdf';   Name = 'PDF Document';              Thumb = '{6CCFDBE0-1DF4-4BB2-B7D1-80151A1ED02C}'; Prev = '{F96BD513-E7BE-4E97-9D2E-DC032BDBBFF6}' },

    # CAD & Architecture
    @{ Ext = '.dxf';   Name = 'AutoCAD DXF';               Thumb = '{DF0258C2-2BFA-48B4-A3C2-36A7614F0B39}'; Prev = '{A0D229C6-0E8F-464D-B2B3-57654ABD8637}' },
    @{ Ext = '.dwg';   Name = 'AutoCAD DWG';               Thumb = '{AD021301-38A2-4FA4-8DA8-88D821001301}'; Prev = '{AD021302-38A2-4FA4-8DA8-88D821001302}' },
    @{ Ext = '.art';   Name = 'ArtCAM Model';              Thumb = '{B41D8B11-2F74-4C4A-9493-272B6E44E6A1}'; Prev = '{B41D8B12-2F74-4C4A-9493-272B6E44E6A2}' },
    @{ Ext = '.rlf';   Name = 'ArtCAM Relief';             Thumb = '{B41D8B11-2F74-4C4A-9493-272B6E44E6A1}'; Prev = '{B41D8B12-2F74-4C4A-9493-272B6E44E6A2}' },

    # 3D Meshes & Assets
    @{ Ext = '.obj';   Name = 'Wavefront 3D';              Thumb = '{1844373D-A616-4828-A22C-105ABBC871ED}'; Prev = '{B3EAA657-1FF2-45DD-8949-9C5336EDDF34}' },
    @{ Ext = '.fbx';   Name = 'Autodesk FBX';              Thumb = '{F55E565F-3EA5-4D48-B785-F8F7ADC46273}'; Prev = '{894E7E39-D946-421D-9E30-02261AF7B235}' },
    @{ Ext = '.glb';   Name = 'glTF Binary 3D';            Thumb = '{E5A4513B-A79B-4B39-8FE5-E938A5A43E61}'; Prev = '{E5A4513C-A79B-4B39-8FE5-E938A5A43E62}' },
    @{ Ext = '.gltf';  Name = 'glTF Model';                Thumb = '{B052859A-D156-4D31-AB13-AF4548A4B91D}'; Prev = '{B2B21A1D-98C1-487F-A9D4-4379D4AEDC78}' },
    @{ Ext = '.stl';   Name = '3D STL';                    Thumb = '{1392A54E-29B6-4E9A-A37F-4B44B363FE2B}'; Prev = '{36B52A7D-0C94-4F91-B7E2-65DC5E95593C}' },
    @{ Ext = '.ply';   Name = 'Stanford PLY';              Thumb = '{06A0F230-C449-4DC0-86E6-BF6F4605229F}'; Prev = '{D91B8519-5302-4D33-B26E-333CEB0F425E}' },
    @{ Ext = '.step';  Name = 'STEP 3D CAD';               Thumb = '{B5710E01-4A55-4CE3-9E77-71701330E001}'; Prev = '{B5710E02-4A55-4CE3-9E77-71701330E002}' },
    @{ Ext = '.stp';   Name = 'STEP 3D CAD';               Thumb = '{B5710E01-4A55-4CE3-9E77-71701330E001}'; Prev = '{B5710E02-4A55-4CE3-9E77-71701330E002}' },
    @{ Ext = '.igs';   Name = 'IGES CAD';                  Thumb = '{98B2C411-13D4-4E61-A79B-7C08B28EF111}'; Prev = '{98B2C412-13D4-4E61-A79B-7C08B28EF112}' },
    @{ Ext = '.iges';  Name = 'IGES CAD';                  Thumb = '{98B2C411-13D4-4E61-A79B-7C08B28EF111}'; Prev = '{98B2C412-13D4-4E61-A79B-7C08B28EF112}' },
    @{ Ext = '.dae';   Name = 'COLLADA 3D';                Thumb = '{F7F1BE91-B8E4-4689-872D-3255202BF7EB}'; Prev = '{E42117B1-47A1-43A3-9FC4-B3C09598A551}' },
    @{ Ext = '.3dm';   Name = 'Rhino 3D';                  Thumb = '{E8443D01-1F33-4D99-A64B-883A7E303D01}'; Prev = '{E8443D02-1F33-4D99-A64B-883A7E303D02}' },
    @{ Ext = '.c4d';   Name = 'Cinema 4D';                 Thumb = '{6F826ACD-ADB3-46D5-BDA3-EA1251BA38DD}'; Prev = '{DC4E45B9-1AD4-4517-AAD9-F70D5E9CA7BD}' },
    @{ Ext = '.usdz';  Name = 'USDZ 3D';                   Thumb = '{05CAA6AF-3E75-4A14-ABED-FA8D0B52FB90}'; Prev = '{D4451C4D-F397-41B5-9EAC-D6060E2893E1}' },
    @{ Ext = '.usd';   Name = 'USD 3D';                    Thumb = '{4B40B513-33C4-4061-9E9C-A8E891C8E5A1}'; Prev = '{4B40B514-33C4-4061-9E9C-A8E891C8E5A2}' },
    @{ Ext = '.3ds';   Name = 'Autodesk 3DS';              Thumb = '{46C4EB79-A418-4709-8115-8C97D5E79B17}'; Prev = '{F766A48A-3DB4-418B-BAE0-1F1CA14C5430}' },
    @{ Ext = '.skp';   Name = 'SketchUp 3D';               Thumb = '{FE2DA1CA-1B42-4BE4-9BBE-E23A44A3A710}'; Prev = '{5B2A3FAF-B4DC-4154-B9A2-B6D0CABDCBA5}' },
    @{ Ext = '.max';   Name = '3ds Max Scene';             Thumb = '{92A10715-B3EE-4EFA-A0FA-D2A75BE35F97}'; Prev = '{F90B69DC-CE29-4958-9455-E3253DB4363E}' },
    @{ Ext = '.blend'; Name = 'Blender Project';           Thumb = '{E88C7F01-72A4-4F91-BA63-74BBF0DE1001}'; Prev = '{E88C7F02-72A4-4F91-BA63-74BBF0DE1002}' },

    # Manufacturing & CNC
    @{ Ext = '.gcode';  Name = 'G-code Toolpath';          Thumb = '{58F766E4-1D58-4A7E-8233-B8612481902A}'; Prev = '{93B45E22-347C-4B78-9D46-C17259B34419}' },
    @{ Ext = '.bgcode'; Name = 'Prusa Binary G-code';      Thumb = '{301B39E4-7052-4347-909D-61E1B823B0AF}'; Prev = '{274169C1-46AB-498D-A12B-AAF053F53663}' },
    @{ Ext = '.nc';     Name = 'CNC Numerical Control';    Thumb = '{080A464B-0F5B-4EF1-95B4-EAB6F5B0CAEB}'; Prev = '{0652116B-B23B-4A29-9FF7-5FCC8A5CD6A6}' },
    @{ Ext = '.tap';    Name = 'CNC Toolpath';             Thumb = '{F86F5C18-3472-461F-82E8-4B40DA8DE259}'; Prev = '{B45712FA-744F-4A68-9A88-BDC2BA55B04D}' },
    @{ Ext = '.gco';    Name = 'G-code Numerical Control'; Thumb = '{6331130C-AB83-43CE-B0C9-F6B92EEA80FF}'; Prev = '{BB6055BF-45A6-43DB-AE50-3EBB81251E59}' },
    @{ Ext = '.ngc';    Name = 'CNC Numerical Control';    Thumb = '{4A7B8120-6B8E-4A82-9908-7241A08D0E31}'; Prev = '{71C63B19-1E32-4217-B459-F35C1590740E}' },

    # Media & Typography
    @{ Ext = '.qoi';   Name = 'Quite OK Image';            Thumb = '{4B1E8B20-5F11-464A-A91B-2F6B8E44E7A1}'; Prev = '{4B1E8B21-5F11-464A-A91B-2F6B8E44E7A2}' },
    @{ Ext = '.ttf';   Name = 'TrueType Font';             Thumb = '{F375C379-2EA4-457A-90D2-FF55166E4878}'; Prev = '{49E373EF-75D6-43B6-8ED4-12F9A1D508FA}' },
    @{ Ext = '.otf';   Name = 'OpenType Font';             Thumb = '{A41128A7-95BA-417C-8E93-C79E7395C2C7}'; Prev = '{A6D97E57-9B9C-47BF-8A92-EAEF4F7BB130}' },
    @{ Ext = '.gif';   Name = 'GIF Animation';             Thumb = '';                                         Prev = '{A0A66FE6-B90B-48FB-BDF1-EC8AA1B35C0B}' },

    # Markdown & Documentation
    @{ Ext = '.md';    Name = 'Markdown Document';         Thumb = '';                                         Prev = '{73EE184C-5E9C-409E-A2EB-574B44B31FD6}' },

    # Spreadsheets & Tabular Data (Preview ONLY - No Thumbnail)
    @{ Ext = '.csv';   Name = 'Comma-Separated Values';    Thumb = '';                                         Prev = '{49C481A1-7B42-45A0-9A21-D4A3E92B10C2}' },
    @{ Ext = '.tsv';   Name = 'Tab-Separated Values';      Thumb = '';                                         Prev = '{49C481A3-7B42-45A0-9A21-D4A3E92B10C4}' }
)

$count = 0
foreach ($f in $formats) {
    $ext = $f.Ext
    $name = $f.Name
    $tClsid = $f.Thumb
    $pClsid = $f.Prev

    # 1. Register Thumbnail CLSID
    if ($tClsid) {
        $cKey = $cu.CreateSubKey("Software\Classes\CLSID\$tClsid")
        $cKey.SetValue("", "ShellThumbs $name Thumbnail Provider")
        $inproc = $cKey.CreateSubKey("InprocServer32")
        $inproc.SetValue("", $DllPath)
        $inproc.SetValue("ThreadingModel", "Both")
        $inproc.Close()
        $cKey.Close()

        # Extension association
        $extT = $cu.CreateSubKey("Software\Classes\$ext\ShellEx\$ITHUMB")
        $extT.SetValue("", $tClsid)
        $extT.Close()

        # SystemFileAssociations
        $sfaT = $cu.CreateSubKey("Software\Classes\SystemFileAssociations\$ext\ShellEx\$ITHUMB")
        $sfaT.SetValue("", $tClsid)
        $sfaT.Close()
    }

    # 2. Register Preview CLSID
    if ($pClsid) {
        $prevTitle = "ShellThumbs $name Preview Handler"
        $cKey = $cu.CreateSubKey("Software\Classes\CLSID\$pClsid")
        $cKey.SetValue("", $prevTitle)
        $cKey.SetValue("DisplayName", $prevTitle)
        $cKey.SetValue("AppID", $APPID)
        $cKey.SetValue("DisableLowILProcessIsolation", 1, [Microsoft.Win32.RegistryValueKind]::DWord)
        $cKey.SetValue("AutomaticallyPreviewUntrustedFiles", 1, [Microsoft.Win32.RegistryValueKind]::DWord)

        $inproc = $cKey.CreateSubKey("InprocServer32")
        $inproc.SetValue("", $DllPath)
        $inproc.SetValue("ThreadingModel", "Both")
        $inproc.Close()
        $cKey.Close()

        # PreviewHandlers list
        $phKey.SetValue($pClsid, $prevTitle)

        # Extension association
        $extP = $cu.CreateSubKey("Software\Classes\$ext\ShellEx\$IPREV")
        $extP.SetValue("", $pClsid)
        $extP.Close()

        # SystemFileAssociations
        $sfaP = $cu.CreateSubKey("Software\Classes\SystemFileAssociations\$ext\ShellEx\$IPREV")
        $sfaP.SetValue("", $pClsid)
        $sfaP.Close()
    }

    $count++
}

# 3. Register Code Preview Handler
$codeClsid = '{643A221C-644D-4318-8703-0671D4D47C8F}'
$codePrevTitle = 'ShellThumbs Code Preview Handler'
$codeKey = $cu.CreateSubKey("Software\Classes\CLSID\$codeClsid")
$codeKey.SetValue("", $codePrevTitle)
$codeKey.SetValue("DisplayName", $codePrevTitle)
$codeKey.SetValue("AppID", $APPID)
$codeKey.SetValue("DisableLowILProcessIsolation", 1, [Microsoft.Win32.RegistryValueKind]::DWord)
$codeKey.SetValue("AutomaticallyPreviewUntrustedFiles", 1, [Microsoft.Win32.RegistryValueKind]::DWord)

$inproc = $codeKey.CreateSubKey("InprocServer32")
$inproc.SetValue("", $DllPath)
$inproc.SetValue("ThreadingModel", "Both")
$inproc.Close()
$codeKey.Close()

$phKey.SetValue($codeClsid, $codePrevTitle)

# Read all code extensions from CodeExtensions.h if available
$codeExtsHeader = Join-Path $PSScriptRoot "..\src\common\CodeExtensions.h"
if (-not (Test-Path $codeExtsHeader)) {
    $codeExtsHeader = Join-Path $PSScriptRoot "src\common\CodeExtensions.h"
}
$codeExtList = @()
if (Test-Path $codeExtsHeader) {
    $content = Get-Content $codeExtsHeader -Raw
    $matches = [regex]::Matches($content, 'L"(\.[^"]+)"')
    foreach ($m in $matches) {
        $codeExtList += $m.Groups[1].Value
    }
}
if ($codeExtList.Count -eq 0) {
    $codeExtList = @('.cpp','.c','.h','.hpp','.cs','.py','.js','.ts','.tsx','.jsx','.json','.xml','.html','.css','.rs','.go','.java','.sql','.yaml','.yml','.toml','.ini','.bat','.cmd','.ps1','.sh','.bash','.zsh','.xaml','.csproj','.sln')
}

foreach ($ce in $codeExtList) {
    $extP = $cu.CreateSubKey("Software\Classes\$ce\ShellEx\$IPREV")
    $extP.SetValue("", $codeClsid)
    $extP.Close()

    $sfaP = $cu.CreateSubKey("Software\Classes\SystemFileAssociations\$ce\ShellEx\$IPREV")
    $sfaP.SetValue("", $codeClsid)
    $sfaP.Close()
}

$phKey.Close()

# Flush Explorer association caches
$code = @"
using System;
using System.Runtime.InteropServices;
public class FinalShellApi {
    [DllImport("shell32.dll", SetLastError = true)]
    public static extern void SHChangeNotify(uint wEventId, uint uFlags, IntPtr dwItem1, IntPtr dwItem2);
}
"@
Add-Type -TypeDefinition $code -ErrorAction SilentlyContinue

[FinalShellApi]::SHChangeNotify(0x08000000, 0x1000, [IntPtr]::Zero, [IntPtr]::Zero)

Write-Host "Successfully registered $count primary formats and $($codeExtList.Count) code extensions!" -ForegroundColor Green
Write-Host "ShellThumbs shell extensions are active and fully operational." -ForegroundColor Cyan
