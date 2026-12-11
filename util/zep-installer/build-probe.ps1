$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
$Work = Join-Path $env:RUNNER_TEMP 'zep'
$Build = Join-Path $Work 'probe'
$Repo = (Resolve-Path (Join-Path $PSScriptRoot '../..')).Path
New-Item $Build -ItemType Directory -Force | Out-Null

function Get-HeaderInput([string]$Url, [string]$Path, [string]$Sha256) {
    $Folder = Split-Path -Parent $Path
    New-Item $Folder -ItemType Directory -Force | Out-Null
    Invoke-WebRequest $Url -OutFile $Path -MaximumRetryCount 3
    if ((Get-FileHash -LiteralPath $Path -Algorithm SHA256).Hash -ne $Sha256) {
        throw "Unexpected source checksum for $Url"
    }
}

$Archive = Join-Path $Build 'SDL-3.2.22.tar.gz'
Get-HeaderInput 'https://codeload.github.com/libsdl-org/SDL/tar.gz/refs/tags/release-3.2.22' $Archive '911c2d5c3d22efc29af9a2cef6cdfacba30d965242c383d997c93078e6474b01'
tar.exe -xzf $Archive -C $Build 'SDL-release-3.2.22/include'
if ($LASTEXITCODE) { throw 'Failed to extract SDL headers' }
Get-HeaderInput 'https://raw.githubusercontent.com/tobspr/FastDynamicCast/1bf5c0397cda076724da77d1284293f2e9985bec/fast_dynamic_cast.h' (Join-Path $Build 'include/fast_dynamic_cast/fast_dynamic_cast.hpp') 'c1c5d24ad25ec38abee7d315be2b218d21e564071d597af8c643095f791b58d9'
Get-HeaderInput 'https://raw.githubusercontent.com/Neargye/magic_enum/v0.9.3/include/magic_enum.hpp' (Join-Path $Build 'include/magic_enum/magic_enum.hpp') '57ab12ef27e84f3dce28011118f8804cdcdfcbf19a39609f04bb12ede0aa7db0'

$VsWhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio/Installer/vswhere.exe'
$VS = & $VsWhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if ($LASTEXITCODE -or !$VS) { throw 'Visual Studio C++ x64 toolchain unavailable' }
Import-Module (Join-Path $VS 'Common7/Tools/Microsoft.VisualStudio.DevShell.dll')
Enter-VsDevShell -VsInstallPath $VS -SkipAutomaticLocation -DevCmdArguments '-arch=x64 -host_arch=x64'

$Import = (Get-Item -LiteralPath (Join-Path $Work 'probe-libs/xrCore.lib')).FullName
Push-Location $Build
try {
    cl.exe /nologo /std:c++latest /EHsc /MD /DWIN32 /D_WINDOWS /D_UNICODE /DUNICODE /DNDEBUG /D_EDITOR /D_LEVEL_EDITOR /D_PP_EDITOR_ /D_CRT_SECURE_NO_WARNINGS `
        "/I$Repo/src" "/I$Repo/src/xrCore" "/I$Build/SDL-release-3.2.22/include" "/I$Build/include" `
        (Join-Path $PSScriptRoot 'shader_probe.cpp') /Fe:shader_probe.exe /link $Import kernel32.lib
    if ($LASTEXITCODE -or !(Test-Path -LiteralPath 'shader_probe.exe' -PathType Leaf)) { throw 'xrCore shader probe build failed' }
} finally { Pop-Location }
