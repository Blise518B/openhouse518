# openhouse518: builds the lighthouse driver from upstream's source at one commit plus the patches in this folder,
# in a Linux container with the compiler upstream's own build server uses (build-in-container.sh says how), so the
# driver differs from upstream's build of that commit only by the patches.
#   powershell -ExecutionPolicy Bypass -File driver-518\build-driver-518.ps1 [-Commit <upstream commit>] [-Tag 518]
# Needs Docker Desktop running and the commit fetched (git fetch upstream). The first run downloads the tools and
# builds the libraries (Ceres takes most of it); later runs reuse them from the Docker volume
# openhouse518-driver-cache. Out comes build-deps\driver-out\: driver_lighthouse.dll, VERSION.txt, BUILD.txt and
# the test programs. Nothing is installed: SpaceCalibrator518's tools\lighthouse-driver.ps1 does that, from a
# package folder that holds this driver.
param(
    [string]$Commit = 'd201a57e761451e24a73ff6aa55d73c3abfd1a7f',
    [string]$Tag = '518',
    [int]$Jobs = 12
)
$ErrorActionPreference = 'Stop'
$repo = Split-Path $PSScriptRoot -Parent
$out = Join-Path $repo 'build-deps\driver-out'
New-Item -ItemType Directory -Force -Path $out | Out-Null
git -C $repo cat-file -e "$Commit^{commit}" 2>$null
if ($LASTEXITCODE) { throw "Commit $Commit is not in this repository: git fetch upstream first." }
docker info --format '{{.ServerVersion}}' 1>$null 2>$null
if ($LASTEXITCODE) { throw 'Docker is not running: start Docker Desktop first.' }
docker run --rm --cpus $Jobs -e "VCPKG_MAX_CONCURRENCY=$Jobs" `
    -v "$repo\.git:/src.git:ro" -v "${PSScriptRoot}:/patches:ro" -v 'openhouse518-driver-cache:/cache' -v "${out}:/out" `
    ubuntu:24.04 bash /patches/build-in-container.sh $Commit $Tag
if ($LASTEXITCODE) { throw "The build failed (exit $LASTEXITCODE)." }
Write-Host "Built: $out"
