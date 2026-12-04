# PDF Ninja - corresponding-source archive for a Windows build (LGPL-3.0 section 4 d 0, GPL-3.0 section 6).
#
#   pwsh scripts/make-source-archive.ps1 -OutDir out -Pdf4QtDir <checkout> -VcpkgRoot <vcpkg> [-Version 1.1.0-dev]
#
# Produces <OutDir>/PDF-Ninja-<Version>-corresponding-source.zip with
#   pdf-ninja/            the source of PDF Ninja at HEAD (plus the CI workflow),
#   pdf4qt/               the part of the PDF4QT engine at the pinned commit that PDF Ninja builds (see $Pdf4QtPaths),
#   qt/                   the unmodified Qt source archives (qtbase, qtsvg) named in the vcpkg ports, SHA-512 checked,
#   vcpkg/                the vcpkg port files and patches of qtbase and qtsvg, the PDF4QT overlay ports, the baseline,
#   SOURCE.txt            what the archive is and how to rebuild,
# and appends its SHA-256 to <OutDir>/SHA256SUMS.txt.
param(
    [Parameter(Mandatory = $true)][string]$OutDir,
    [Parameter(Mandatory = $true)][string]$Pdf4QtDir,
    [Parameter(Mandatory = $true)][string]$VcpkgRoot,
    [string]$Version = '1.1.0-dev'
)
$ErrorActionPreference = 'Stop'
$source = Split-Path -Parent $PSScriptRoot             # pdf-ninja/
$repo = Split-Path -Parent $source                      # repository root
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
$OutDir = (Resolve-Path $OutDir).Path
$stage = Join-Path ([System.IO.Path]::GetTempPath()) "pdf-ninja-source-$([guid]::NewGuid().ToString('N').Substring(0, 8))"
New-Item -ItemType Directory -Force -Path $stage | Out-Null

function Expand-GitArchive([string]$GitDir, [string]$Destination, [string[]]$Paths) {
    $zip = "$Destination.zip"
    & git -C $GitDir archive --format=zip -o $zip HEAD @Paths
    if ($LASTEXITCODE -ne 0) { throw "git archive failed in $GitDir" }
    Expand-Archive -Path $zip -DestinationPath $Destination
    Remove-Item $zip
}

# What PDF Ninja builds or reads from PDF4QT: the core library (Pdf4QtLibCore, with its fonts, CMaps and their licenses),
# config.h.cmake, the licence file and the vcpkg overlay ports. Everything else of the upstream tree (applications,
# plugins, installer, unit tests, OCR models, CI files, notes) is not part of the executable and is left out; it is
# public at the commit named in SOURCE.txt.
$Pdf4QtPaths = @('LICENSE', 'config.h.cmake', 'Pdf4QtLibCore', 'vcpkg/overlays/general')

# 1. PDF Ninja and PDF4QT at the commits of the build
Expand-GitArchive $repo (Join-Path $stage 'pdf-ninja-repo') @('pdf-ninja', '.github/workflows/pdf-ninja-windows.yml')
Move-Item (Join-Path $stage 'pdf-ninja-repo/pdf-ninja') (Join-Path $stage 'pdf-ninja')
New-Item -ItemType Directory -Force -Path (Join-Path $stage 'pdf-ninja/ci') | Out-Null
Move-Item (Join-Path $stage 'pdf-ninja-repo/.github/workflows/pdf-ninja-windows.yml') (Join-Path $stage 'pdf-ninja/ci/')
Remove-Item -Recurse -Force (Join-Path $stage 'pdf-ninja-repo')
Expand-GitArchive $Pdf4QtDir (Join-Path $stage 'pdf4qt') $Pdf4QtPaths

# 2. Qt source archives as referenced by the vcpkg ports of the baseline, verified with their SHA-512
$qtDir = Join-Path $stage 'qt'
New-Item -ItemType Directory -Force -Path $qtDir | Out-Null
$qtFiles = @()
foreach ($port in @('qtbase', 'qtsvg')) {
    $data = Get-Content -Raw (Join-Path $VcpkgRoot "ports/$port/port.data.cmake")
    $hash = [regex]::Match($data, "${port}_HASH `"([0-9a-f]+)`"").Groups[1].Value
    $urls = [regex]::Match($data, "${port}_URL `"([^`"]+)`"").Groups[1].Value -split ';'
    $file = [regex]::Match($data, "${port}_FILENAME `"([^`"]+)`"").Groups[1].Value
    if (-not $hash -or -not $file -or -not $urls) { throw "Cannot read the download data of $port" }
    $target = Join-Path $qtDir $file
    $cached = Join-Path $VcpkgRoot "downloads/$file"
    if (Test-Path $cached) { Copy-Item $cached $target }
    else {
        foreach ($url in $urls) {
            try { Invoke-WebRequest -Uri $url -OutFile $target -UseBasicParsing; break } catch { Write-Host "Download failed: $url" }
        }
    }
    if (-not (Test-Path $target)) { throw "Could not obtain $file" }
    $actual = (Get-FileHash $target -Algorithm SHA512).Hash.ToLowerInvariant()
    if ($actual -ne $hash) { throw "SHA-512 of $file does not match the vcpkg port ($actual)" }
    $qtFiles += [ordered]@{ file = $file; sha512 = $hash; url = $urls[0] }
}

# 3. vcpkg build recipes that were applied to Qt, overlay ports, baseline
$vcpkgDir = Join-Path $stage 'vcpkg'
New-Item -ItemType Directory -Force -Path (Join-Path $vcpkgDir 'ports'), (Join-Path $vcpkgDir 'overlay-ports') | Out-Null
foreach ($port in @('qtbase', 'qtsvg')) { Copy-Item -Recurse (Join-Path $VcpkgRoot "ports/$port") (Join-Path $vcpkgDir 'ports') }
Copy-Item -Recurse (Join-Path $Pdf4QtDir 'vcpkg/overlays/general/*') (Join-Path $vcpkgDir 'overlay-ports')
$vcpkgCommit = (& git -C $VcpkgRoot rev-parse HEAD)
"vcpkg commit (= builtin-baseline of pdf-ninja/vcpkg.json): $vcpkgCommit`nRepository: https://github.com/microsoft/vcpkg`n" |
    Set-Content -Encoding utf8 (Join-Path $vcpkgDir 'BASELINE.txt')

# 4. Explanation
$pdfNinjaCommit = (& git -C $repo rev-parse HEAD)
$pdf4qtCommit = (& git -C $Pdf4QtDir rev-parse HEAD)
$qtList = ($qtFiles | ForEach-Object { "  qt/$($_.file)`n    SHA-512 $($_.sha512)`n    from $($_.url)" }) -join "`n"
@"
PDF Ninja $Version - corresponding source

This archive belongs to PDF-Ninja.exe $Version. It contains everything needed to rebuild the executable, also with a
modified Qt (GNU LGPL-3.0, section 4 d 0):

  pdf-ninja/   PDF Ninja source, MIT (commit $pdfNinjaCommit of https://github.com/sscheidl/joomex);
               build instructions: pdf-ninja/docs/BUILD_WINDOWS.md; CI workflow: pdf-ninja/ci/
  pdf4qt/      the part of the PDF4QT engine that PDF Ninja builds, MIT: $($Pdf4QtPaths -join ', ')
               (commit $pdf4qtCommit of https://github.com/JakubMelka/PDF4QT; the rest of that tree is not part of
               the executable)
$qtList
  vcpkg/       vcpkg port files and patches of qtbase and qtsvg as applied to the Qt sources above, the PDF4QT overlay
               ports, and the vcpkg baseline commit

To build with a modified Qt: put the modified Qt source into a vcpkg overlay port (or use your own Qt build as
CMAKE_PREFIX_PATH with the same static configuration) and follow pdf-ninja/docs/BUILD_WINDOWS.md.
"@ | Set-Content -Encoding utf8 (Join-Path $stage 'SOURCE.txt')

$name = "PDF-Ninja-$Version-corresponding-source.zip"
$archive = Join-Path $OutDir $name
if (Test-Path $archive) { Remove-Item $archive }
Compress-Archive -Path (Join-Path $stage '*') -DestinationPath $archive -CompressionLevel Optimal
Remove-Item -Recurse -Force $stage
$sha = (Get-FileHash $archive -Algorithm SHA256).Hash.ToLowerInvariant()
"$sha  $name" | Add-Content -Encoding ascii (Join-Path $OutDir 'SHA256SUMS.txt')
Write-Host "$name : $((Get-Item $archive).Length) bytes, sha256 $sha"
