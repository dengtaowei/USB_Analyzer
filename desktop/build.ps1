[CmdletBinding()]
param(
    [string]$QtBin = 'D:\Qt\Qt5.14.2\5.14.2\mingw73_64\bin',
    [string]$MingwBin = 'D:\Qt\Qt5.14.2\Tools\mingw730_64\bin',
    [string]$Output = 'UsbScope',
    [switch]$PackageOnly
)
$ErrorActionPreference = 'Stop'
if ($Output -notmatch '^[a-zA-Z0-9_-]+$') { throw 'Invalid packaging folder' }
$root = (Resolve-Path "$PSScriptRoot\..").Path
$build = "$root\build\qt\app"
$dest = "$root\build\qt\$Output"
$originalPath = $env:Path
New-Item -ItemType Directory -Force -Path $build,"$dest\platforms","$dest\licenses" | Out-Null
Push-Location $build
try {
    $env:Path = "$QtBin;$MingwBin;$originalPath"
    if (-not $PackageOnly) {
        & "$QtBin\qmake.exe" "$PSScriptRoot\UsbScope.pro" -spec win32-g++ 'CONFIG+=release'
        if ($LASTEXITCODE) { throw 'qmake failed' }
        & "$MingwBin\mingw32-make.exe" -j6 -f Makefile.Release
        if ($LASTEXITCODE) { throw 'Build failed' }
        & "$QtBin\qmake.exe" -o Makefile.engine "$PSScriptRoot\UsbScopeEngine.pro" -spec win32-g++ 'CONFIG+=release' 'CONFIG-=debug_and_release'
        if ($LASTEXITCODE) { throw 'Engine qmake failed' }
        & "$MingwBin\mingw32-make.exe" -j6 -f Makefile.engine
        if ($LASTEXITCODE) { throw 'Engine build failed' }
    }
    Copy-Item -LiteralPath "bin\UsbScopeEngine.exe","$PSScriptRoot\analyzer_mcp.py","bin\UsbScope.exe","$PSScriptRoot\Invoke-UsbScope.ps1","$PSScriptRoot\scope_mcp.py","$PSScriptRoot\scope_channel.py" -Destination $dest -Force
    foreach ($name in 'Qt5Core','Qt5Gui','Qt5Widgets','Qt5Network','Qt5Concurrent') {
        Copy-Item -LiteralPath "$QtBin\$name.dll" -Destination $dest -Force
    }
    if (Test-Path "$QtBin\Qt5Multimedia.dll") {
        Copy-Item -LiteralPath "$QtBin\Qt5Multimedia.dll" -Destination $dest -Force
        New-Item -ItemType Directory -Force -Path "$dest\audio" | Out-Null
        Copy-Item -LiteralPath "$QtBin\..\plugins\audio\qtaudio_windows.dll" -Destination "$dest\audio" -Force
    }
    foreach ($name in 'libgcc_s_seh-1','libstdc++-6','libwinpthread-1') {
        Copy-Item -LiteralPath "$MingwBin\$name.dll" -Destination $dest -Force
    }
    Copy-Item -LiteralPath "$QtBin\..\plugins\platforms\qwindows.dll" -Destination "$dest\platforms" -Force
    Set-Content -LiteralPath "$dest\qt.conf" -Encoding ASCII -Value @('[Paths]','Prefix=.','Plugins=.')
    Copy-Item -LiteralPath "$root\LICENSE" -Destination "$dest\licenses\UsbScope.txt" -Force
    if (Test-Path "$MingwBin\..\licenses\gcc") {
        Copy-Item -Path "$MingwBin\..\licenses\gcc\COPYING*" -Destination "$dest\licenses" -Force
    }
    if (Test-Path "$QtBin\..\..\..\Licenses\LICENSE") {
        Copy-Item -LiteralPath "$QtBin\..\..\..\Licenses\LICENSE" -Destination "$dest\licenses\Qt.txt" -Force
    }
    if (Test-Path "$PSScriptRoot\README.md") {
        Copy-Item -LiteralPath "$PSScriptRoot\README.md" -Destination $dest -Force
    }
    Write-Output "$dest\UsbScope.exe"
} finally {
    $env:Path = $originalPath
    Pop-Location
}
