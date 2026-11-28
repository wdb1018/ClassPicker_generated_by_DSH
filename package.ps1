$ErrorActionPreference = "Stop"

$root = Split-Path -Parent $MyInvocation.MyCommand.Path
$buildDir = Join-Path $root "build"
$binDir = Join-Path $root "bin"
$distRoot = Join-Path $root "dist"
$target = Join-Path $distRoot "ClassPicker"
$zipPath = Join-Path $distRoot "ClassPicker-v1.2.0-win64.zip"

Write-Host "==> Configuring Release build"
cmake -S $root -B $buildDir -G "Visual Studio 17 2022" -A x64 -DCLASSPICKER_CONSOLE=OFF -DCLASSPICKER_BUILD_TESTS=OFF | Out-Host
if ($LASTEXITCODE -ne 0) { throw "CMake configure failed" }

Write-Host "==> Building"
cmake --build $buildDir --config Release --target ClassPicker --parallel | Out-Host
if ($LASTEXITCODE -ne 0) { throw "Build failed" }

if (-not (Test-Path (Join-Path $binDir "ClassPicker.exe"))) {
    throw "ClassPicker.exe was not produced"
}

Write-Host "==> Assembling portable folder"
if (Test-Path $target) { Remove-Item -LiteralPath $target -Recurse -Force }
New-Item -ItemType Directory -Force -Path $target | Out-Null

Copy-Item -LiteralPath (Join-Path $binDir "ClassPicker.exe") -Destination $target
Get-ChildItem -LiteralPath $binDir -Filter "*.dll" -File | ForEach-Object {
    Copy-Item -LiteralPath $_.FullName -Destination $target
}

foreach ($folder in @("assets")) {
    $source = Join-Path $root $folder
    if (Test-Path $source) {
        Copy-Item -LiteralPath $source -Destination $target -Recurse
    }
}

$licensesSource = Join-Path $binDir "licenses"
if (-not (Test-Path $licensesSource)) {
    $licensesSource = Join-Path $root "third_party\licenses"
}
if (Test-Path $licensesSource) {
    Copy-Item -LiteralPath $licensesSource -Destination $target -Recurse
}
else {
    throw "License files not found"
}

foreach ($file in @("README.md", "BUILDING.md", "THIRD_PARTY_NOTICES.md", "LICENSE")) {
    $source = Join-Path $root $file
    if (Test-Path $source) {
        Copy-Item -LiteralPath $source -Destination $target
    }
}

$shots = Join-Path $root "docs\screenshots"
if (Test-Path $shots) {
    New-Item -ItemType Directory -Force -Path (Join-Path $target "docs\screenshots") | Out-Null
    Get-ChildItem -LiteralPath $shots -File | ForEach-Object {
        Copy-Item -LiteralPath $_.FullName -Destination (Join-Path $target "docs\screenshots")
    }
}

if (-not (Test-Path (Join-Path $target "licenses"))) {
    Write-Warning "licenses folder is missing from the package"
}

Write-Host "==> Creating zip"
if (Test-Path $zipPath) { Remove-Item -LiteralPath $zipPath -Force }
Compress-Archive -LiteralPath $target -DestinationPath $zipPath -CompressionLevel Optimal

$sizeMb = [math]::Round((Get-Item -LiteralPath $zipPath).Length / 1MB, 2)
Write-Host ""
Write-Host "Package ready:"
Write-Host "  Folder: $target"
Write-Host "  Zip:    $zipPath ($sizeMb MB)"
Write-Host "Run ClassPicker.exe in the folder. Data will be created in .\data on first launch."
