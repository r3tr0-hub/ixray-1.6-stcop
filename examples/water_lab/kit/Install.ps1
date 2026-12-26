param([string]$Stock, [switch]$GameOnly, [string]$Loose, [switch]$StockDepth)
$ErrorActionPreference = 'Stop'
Set-Location -LiteralPath $PSScriptRoot
function Copy-WaterFiles([string]$Source, [string]$Target, [string]$Filter = '*') {
    & robocopy.exe $Source $Target $Filter /E /XJ /R:1 /W:1 /NFL /NDL /NJH /NJS /NP /XF Thumbs.db desktop.ini
    if ($LASTEXITCODE -ge 8) { throw "Copy failed at $Source ($LASTEXITCODE)" }
}
if (!$Stock) {
    Add-Type -AssemblyName System.Windows.Forms
    $dialog = New-Object System.Windows.Forms.FolderBrowserDialog
    $dialog.Description = 'Select the original Call of Pripyat folder containing levels and resources'
    $dialog.ShowNewFolderButton = $false
    if ($dialog.ShowDialog() -ne 'OK') {exit 1}
    $Stock = $dialog.SelectedPath
}
$Stock = (Resolve-Path -LiteralPath $Stock).Path
$base = Join-Path $PSScriptRoot 'Base'
$game = Join-Path $PSScriptRoot 'Play'
$sdk = Join-Path $PSScriptRoot 'SDK'
$deep = Join-Path $PSScriptRoot 'DeepZaton'
foreach ($folder in @($game, $sdk, $deep)) {
    if (Test-Path -LiteralPath $folder) {throw "Folder already exists. Extract the kit to a fresh folder. $folder"}
}
if (!(Test-Path -LiteralPath "$base\bin\xrSound.dll")) { throw 'Private IX-Ray build is missing xrSound.dll.' }
foreach ($folder in @('levels','resources','localization')) {
    if (!(Get-ChildItem -LiteralPath "$Stock\$folder" -Filter '*.db*' -File -Recurse | Select-Object -First 1)) {
        throw "No retail archives found in $folder"
    }
}
if ($Loose) {
    $Loose = (Resolve-Path -LiteralPath $Loose).Path
    if (!(Test-Path -LiteralPath "$Loose\gamemtl.xr")) {throw 'Expected a loose gamedata folder.'}
}
Write-Host 'Copying original archives into Play. No writes to the original game.'
New-Item -ItemType Directory -Path $game | Out-Null
foreach ($folder in @('levels','resources','localization','patches','mp')) {
    if (Test-Path -LiteralPath "$Stock\$folder") {
        Copy-WaterFiles "$Stock\$folder" "$game\$folder" '*.db*'
    }
}
Copy-Item -LiteralPath "$base\fsgame.ltx" -Destination $game
Copy-WaterFiles "$base\bin" "$game\bin"
if (!$GameOnly) {
    Write-Host 'Preparing Level Editor in SDK.'
    New-Item -ItemType Directory -Path $sdk | Out-Null
    if ($Loose) {
        Copy-WaterFiles $Loose "$sdk\gamedata"
    } else {
        $params = '-unpack "' + $game + '\fsgame.ltx" "' + $sdk + '\gamedata"'
        $proc = Start-Process -FilePath "$game\bin\xrCompress.exe" -WorkingDirectory "$game\bin" -ArgumentList $params -WindowStyle Hidden -Wait -PassThru -RedirectStandardOutput "$sdk\unpack.log" -RedirectStandardError "$sdk\unpack.err"
        if ($proc.ExitCode -ne 0) {throw "xrCompress failed. See SDK\unpack.log ($($proc.ExitCode))"}
    }
    foreach ($asset in @('gamemtl.xr','particles.xr','shaders.xr','shaders_xrlc.xr','textures','meshes','configs\system.ltx')) {
        if (!(Test-Path -LiteralPath "$sdk\gamedata\$asset")) {throw "Missing $asset. Use -Loose with unpacked stock gamedata."}
    }
    if (!$StockDepth) {
        Write-Host 'Checking for the matching retail Zaton geometry.'
        & "$PSScriptRoot\Tools\deepen_zaton.exe" "$sdk\gamedata\levels\zaton" $deep
        $patchOK = $LASTEXITCODE -eq 0
        if (!$patchOK) {Write-Warning 'Different Zaton revision. Keeping the stock depth. Water Lab is still available.'}
    }
    Copy-WaterFiles $base $sdk
}
Copy-WaterFiles "$base\gamedata" "$game\gamedata"
if ($patchOK) {Copy-WaterFiles $deep "$game\gamedata\levels\zaton"}
Write-Host 'Ready. Start 02-WaterLab.cmd or 03-Zaton.cmd.'
exit 0
