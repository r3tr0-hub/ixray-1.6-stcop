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
$Editor = Join-Path $Install 'bin\LevelEditor.exe'
$Builder = Join-Path $Install 'utilities\bin\xrLevelBuilder.exe'
$Shell = New-Object -ComObject WScript.Shell
$Programs = Join-Path ($Shell.SpecialFolders.Item('Programs')) 'IX-Ray SDK ZEP'
$Project = if (Test-Path -LiteralPath 'D:\ixray\sdk-develop\fs.ltx') { 'D:\ixray\sdk-develop' } else { $Install }
Assert-Shortcut (Join-Path $Install 'Level Editor.lnk') $Editor $Project ''
Assert-Shortcut (Join-Path $Install 'Level Builder.lnk') $Builder $Project '-fsltx fs.ltx'
Assert-Shortcut (Join-Path $Programs 'Level Editor.lnk') $Editor $Project ''
Assert-Shortcut (Join-Path $Programs 'Level Editor - замеры расстановки.lnk') $Editor $Project '-le_add_timings'
Assert-Shortcut (Join-Path $Programs 'Level Builder.lnk') $Builder $Project '-fsltx fs.ltx'

if (-not (Test-Path "$env:SystemRoot/System32/vulkan-1.dll")) {
    $Runtime = Get-Item -LiteralPath (Join-Path $Work 'vulkan/VulkanRT-X64-1.4.363.0-Components/x64/vulkan-1.dll')
    $env:PATH = "$($Runtime.Directory.FullName);$env:PATH"
}
$App = Start-Process -FilePath $Editor -ArgumentList '--run-sdk-macro' -WorkingDirectory $Project -PassThru
try {
    if (-not $App.WaitForExit(30000)) { $App.Kill(); throw 'Installed editor loader smoke timed out' }
    if ($App.ExitCode -ne 2) { throw "Installed editor did not reach SDK argument validation: exit $($App.ExitCode)" }
} finally { $App.Dispose() }
$EditorHash = (Get-FileHash -LiteralPath $Editor -Algorithm SHA256).Hash
$SetupHash = (Get-FileHash -LiteralPath $Package -Algorithm SHA256).Hash
$Summary = "Verified $Count installed file hashes, 5 shortcuts, working directories, nonempty-folder protection and installed native loader (exit 2). Editor SHA256 $EditorHash. Installer SHA256 $SetupHash."
Write-Host $Summary
$Summary >> $env:GITHUB_STEP_SUMMARY
