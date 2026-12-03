# PDF Ninja - local Windows build with the same steps as the CI workflow (.github/workflows/pdf-ninja-windows.yml).
# For a development PC with Visual Studio 2022 (C++ workload), CMake >= 3.24, Ninja, Git and Python 3.
# Not needed on school computers.
#
#   pwsh scripts/build-windows.ps1 [-WorkDir C:\pdf-ninja-deps] [-SkipTests]
#
# The script fetches PDF4QT and vcpkg at the pinned commits into -WorkDir, configures with the preset
# "windows-release" (vcpkg builds static Qt and all libraries - the first run takes one to two hours), builds,
# runs the tests and the packaging checks. The result is in out/: runtime/PDF-Ninja.exe, SHA256SUMS.txt,
# build-manifest.json, reports/, licenses/.
param(
    [string]$WorkDir = (Join-Path $env:LOCALAPPDATA 'pdf-ninja-build'),
    [switch]$SkipTests
)
$ErrorActionPreference = 'Stop'
$source = Split-Path -Parent $PSScriptRoot
$pdf4qtCommit = 'ad154731d1a92c4c0c626ec813b7fa8d69d09e7c'
$vcpkgCommit = '84297877a7c1a155661ea562462f1b72fab080d1'

function Get-Pinned([string]$Dir, [string]$Url, [string]$Commit) {
    if (-not (Test-Path (Join-Path $Dir '.git'))) {
        git init -q $Dir
    }
    if ((git -C $Dir rev-parse HEAD 2>$null) -ne $Commit) {
        git -C $Dir fetch -q --depth 1 $Url $Commit
        git -C $Dir checkout -q FETCH_HEAD
    }
    $head = git -C $Dir rev-parse HEAD
    if ($head -ne $Commit) { throw "$Url is at $head, expected $Commit" }
}

# Visual Studio developer environment (x64), unless already active. It comes first: vcvars64.bat sets VCPKG_ROOT to
# the vcpkg bundled with Visual Studio, which would replace the pinned checkout below. The bundled vcpkg also builds
# inside the project's build folder, and a path with spaces there breaks the meson ports (harfbuzz: LNK1181).
if (-not (Get-Command cl.exe -ErrorAction SilentlyContinue)) {
    $vs = & "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    cmd /c "`"$vs\VC\Auxiliary\Build\vcvars64.bat`" >nul && set" | ForEach-Object {
        $i = $_.IndexOf('=')
        if ($i -gt 0) { [Environment]::SetEnvironmentVariable($_.Substring(0, $i), $_.Substring($i + 1)) }
    }
}

New-Item -ItemType Directory -Force -Path $WorkDir | Out-Null
$env:PDF4QT_SOURCE_DIR = Join-Path $WorkDir 'pdf4qt'
$env:VCPKG_ROOT = Join-Path $WorkDir 'vcpkg'
$env:VCPKG_DISABLE_METRICS = '1'
Get-Pinned $env:PDF4QT_SOURCE_DIR 'https://github.com/JakubMelka/PDF4QT.git' $pdf4qtCommit
Get-Pinned $env:VCPKG_ROOT 'https://github.com/microsoft/vcpkg.git' $vcpkgCommit
if (-not (Test-Path (Join-Path $env:VCPKG_ROOT 'vcpkg.exe'))) {
    & (Join-Path $env:VCPKG_ROOT 'bootstrap-vcpkg.bat') -disableMetrics
}

# From here on a failing cmake, ctest or test run stops the script (before, a failed configure went on to the build
# and the packaging and ended with a misleading "Missing PDF-Ninja.exe").
$PSNativeCommandUseErrorActionPreference = $true
Push-Location $source
try {
    cmake --preset windows-release
    cmake --build --preset windows-release --parallel
    if (-not $SkipTests) {
        ctest --preset windows-release
        python tests/run_export_tests.py build/windows-release/tests/pdf-ninja-testtool.exe --report out/reports/export-tests-local.json
    }
    pwsh scripts/ci-package.ps1 -BuildDir build/windows-release -OutDir out -Pdf4QtDir $env:PDF4QT_SOURCE_DIR -VcpkgRoot $env:VCPKG_ROOT
} finally {
    Pop-Location
}
