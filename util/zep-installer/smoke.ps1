$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
$Work = Join-Path $env:RUNNER_TEMP 'zep'
$Package = Join-Path $Work 'publish/IXRay_SDK_ZEP_Setup_x64.exe'
$Payload = Join-Path $Work 'setup/payload'
$Smoke = Join-Path $Work 'smoke'
$Install = Join-Path $Smoke 'SDK with spaces'
$Occupied = Join-Path $Smoke 'occupied'

function Run-QuietSetup([string]$Destination) {
    # NSIS /D must be the final argument; its path can contain spaces.
    $Process = Start-Process -FilePath $Package -ArgumentList "/S /D=$Destination" -PassThru
    try {
        if (-not $Process.WaitForExit(300000)) { $Process.Kill(); throw 'Silent installation timed out' }
        return $Process.ExitCode
    } finally { $Process.Dispose() }
}

function Assert-Shortcut([string]$Path, [string]$Target, [string]$Cwd, [string]$Arguments) {
    if (-not (Test-Path -LiteralPath $Path -PathType Leaf)) { throw "Shortcut missing: $Path" }
    $Link = $Shell.CreateShortcut($Path)
    if ($Link.TargetPath -ne $Target -or $Link.WorkingDirectory.TrimEnd('\') -ne $Cwd.TrimEnd('\') -or $Link.Arguments -ne $Arguments) {
        throw "Shortcut differs: $Path => $($Link.TargetPath) $($Link.Arguments), cwd=$($Link.WorkingDirectory)"
    }
}

New-Item $Occupied -ItemType Directory -Force | Out-Null
$Sentinel = Join-Path $Occupied 'existing-project.data'
[IO.File]::WriteAllText($Sentinel, 'keep this project')
$Before = (Get-FileHash -LiteralPath $Sentinel).Hash
$Rejected = Run-QuietSetup $Occupied
if ($Rejected -eq 0) { throw 'Installer reported success for an occupied destination' }
if ((Get-FileHash -LiteralPath $Sentinel).Hash -ne $Before -or @(Get-ChildItem -LiteralPath $Occupied -Force).Count -ne 1) {
    throw 'Occupied destination was modified'
}

# The old installer automatically selected this path if fs.ltx existed. Use a disposable runner.
$Legacy = 'D:\ixray\sdk-develop'
if (Test-Path -LiteralPath $Legacy) { throw 'Legacy path already exists before the CI fixture is created' }
New-Item $Legacy -ItemType Directory -Force | Out-Null
$LegacyFS = Join-Path $Legacy 'fs.ltx'
[IO.File]::WriteAllText($LegacyFS, '; this legacy project must remain untouched')
$LegacyHash = (Get-FileHash -LiteralPath $LegacyFS).Hash
if ((Run-QuietSetup $Install) -ne 0) { throw 'Silent installation in an empty location failed' }
$Count = 0
foreach ($File in (Get-ChildItem -LiteralPath $Payload -Recurse -File -Force)) {
    $Relative = [IO.Path]::GetRelativePath($Payload, $File.FullName)
    $Installed = Join-Path $Install $Relative
    if ((Get-FileHash -LiteralPath $Installed).Hash -ne (Get-FileHash -LiteralPath $File.FullName).Hash) {
        throw "Installed bytes differ: $Relative"
    }
    $Count++
}
$Layout = Get-Content -LiteralPath (Join-Path $Install 'rawdata/level_imgui_default.ini') -Raw
foreach ($Section in '[Window][Render##0]', '[Window][Outliner]', '[Docking][Data]') {
    if (!$Layout.Contains($Section)) { throw "First-run workspace is missing $Section" }
}
$Editor = Join-Path $Install 'bin\LevelEditor.exe'
$Shell = New-Object -ComObject WScript.Shell
$Programs = Join-Path ($Shell.SpecialFolders.Item('Programs')) 'IX-Ray SDK ZEP Standalone'
$Builder = Join-Path $Install 'utilities\bin\xrLevelBuilder.exe'
foreach ($Menu in $Install, $Programs) {
    Assert-Shortcut (Join-Path $Menu 'Level Editor.lnk') $Editor $Install ''
    Assert-Shortcut (Join-Path $Menu 'Level Builder.lnk') $Builder $Install '-fsltx fs.ltx'
}
Assert-Shortcut (Join-Path $Programs 'Level Editor - Placement Timings.lnk') $Editor $Install '-le_add_timings'

function Invoke-InstalledCommand([string]$Program, [string]$Project, [string]$CommandLine, [int]$Expected) {
    $Start = @{ FilePath = $Program; WorkingDirectory = $Project; PassThru = $true; NoNewWindow = $true }
    if ($CommandLine) { $Start.ArgumentList = $CommandLine }
    $App = Start-Process @Start
    try {
        if (-not $App.WaitForExit(60000)) { $App.Kill(); throw "Timed out: $Program $CommandLine" }
        if ($App.ExitCode -ne $Expected) {
            throw "$Program $CommandLine in $Project exited with $($App.ExitCode); expected $Expected"
        }
    } finally { $App.Dispose() }
}

if (-not (Test-Path "$env:SystemRoot/System32/vulkan-1.dll")) {
    $Runtime = Get-Item -LiteralPath (Join-Path $Work 'vulkan/VulkanRT-X64-1.4.363.0-Components/x64/vulkan-1.dll')
    $env:PATH = "$($Runtime.Directory.FullName);$env:PATH"
}
$Standalone = $Shell.CreateShortcut((Join-Path $Install 'Level Editor.lnk'))
Invoke-InstalledCommand $Standalone.TargetPath $Standalone.WorkingDirectory '--run-sdk-macro' 2
$BuiltProbe = Join-Path $Work 'probe/shader_probe.exe'
$Probe = Join-Path $Install 'bin/shader_probe.exe'
Copy-Item -LiteralPath $BuiltProbe -Destination $Probe
Invoke-InstalledCommand $Probe $Standalone.WorkingDirectory $Standalone.Arguments 0

# Negative control using an independent local fixture. TinyXML accepts a comment-only
# document as XML, and the renderer used to dereference its missing root.
$Rootless = Join-Path $Smoke 'rootless fixture'
$BadShaders = Join-Path $Rootless 'gamedata/shaders/d3d11'
New-Item $BadShaders -ItemType Directory -Force | Out-Null
Copy-Item -LiteralPath (Join-Path $Install 'fs.ltx') -Destination (Join-Path $Rootless 'fs.ltx')
[IO.File]::WriteAllText((Join-Path $BadShaders 'stub_default.xml'), '<!-- Legacy document with no shader root -->')
Invoke-InstalledCommand $Probe $Rootless '' 3

# Exercise the documented Explorer workflow: keep existing SDK files and add
# missing original game assets, then place the location sources in this installation.
$Incoming = Join-Path $Smoke 'Original CoP sample'
$Collisions = @('gamedata/shaders/d3d11/stub_default.xml', 'gamedata/shaders/d3d11/stub_default.ps.hlsl')
$Config = 'gamedata/configs/zep-ci-location.ltx'
$Contents = @{}
foreach ($Path in $Collisions) { $Contents[$Path] = 'older game version' }
$Contents[$Config] = '[zep-ci-location]'
foreach ($Path in $Contents.Keys) {
    $Source = Join-Path $Incoming $Path
    New-Item (Split-Path -Parent $Source) -ItemType Directory -Force | Out-Null
    [IO.File]::WriteAllText($Source, $Contents[$Path])
}
foreach ($File in (Get-ChildItem -LiteralPath $Incoming -Recurse -File)) {
    $Relative = [IO.Path]::GetRelativePath($Incoming, $File.FullName)
    $Installed = Join-Path $Install $Relative
    if (!(Test-Path -LiteralPath $Installed)) {
        New-Item (Split-Path -Parent $Installed) -ItemType Directory -Force | Out-Null
        Copy-Item -LiteralPath $File.FullName -Destination $Installed
    }
}
foreach ($Path in $Collisions) {
    if ((Get-FileHash -LiteralPath (Join-Path $Install $Path)).Hash -ne (Get-FileHash -LiteralPath (Join-Path $Payload $Path)).Hash) { throw "SDK shader overwritten during merge: $Path" }
}
if ([IO.File]::ReadAllText((Join-Path $Install $Config)) -ne $Contents[$Config]) { throw 'Missing merged game data file' }
foreach ($Path in 'rawdata/objects/zep-ci-location.object', 'rawdata/levels/zep-ci-location.level') {
    $Source = Join-Path $Install $Path
    New-Item (Split-Path -Parent $Source) -ItemType Directory -Force | Out-Null
    [IO.File]::WriteAllText($Source, 'SDK location fixture')
}
Invoke-InstalledCommand $Probe $Standalone.WorkingDirectory '--expect-local-assets' 0
if ((Get-FileHash -LiteralPath $LegacyFS).Hash -ne $LegacyHash -or @(Get-ChildItem -LiteralPath $Legacy -Recurse -Force).Count -ne 1) {
    throw 'The unrelated legacy SDK was modified'
}
$EditorHash = (Get-FileHash -LiteralPath $Editor -Algorithm SHA256).Hash
$SetupHash = (Get-FileHash -LiteralPath $Package -Algorithm SHA256).Hash
$Summary = "Verified $Count installed file hashes, all five local shortcuts despite a legacy SDK on drive D, occupied-folder protection and the installed editor loader. Real xrCore CXml/VFS loaded the fallback XML and both HLSL sources before and after the skip-existing merge, resolved game configs, objects and maps in the local SDK and rejected the independent rootless XML (exit 3). Editor SHA256 $EditorHash. Installer SHA256 $SetupHash."
Write-Host $Summary
$Summary >> $env:GITHUB_STEP_SUMMARY
