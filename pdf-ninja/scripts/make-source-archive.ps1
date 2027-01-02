# PDF Ninja - corresponding-source archive for a Windows build (LGPL-3.0 section 4 d 0, GPL-3.0 section 6).
#
#   pwsh scripts/make-source-archive.ps1 -OutDir out -Pdf4QtDir <checkout> -VcpkgRoot <vcpkg> [-Version 1.4.0-rc.1]
#
# Produces <OutDir>/PDF-Ninja-<Version>-corresponding-source.zip with
#   pdf-ninja/            the source of PDF Ninja at HEAD (plus the CI workflow),
#   pdf4qt/               the part of the PDF4QT engine at the pinned commit that PDF Ninja builds (see $Pdf4QtPaths),
#   qt/                   the unmodified Qt source archives (qtbase, qtsvg) named in the vcpkg ports, SHA-512 checked,
#   vcpkg/                the vcpkg port files and patches of qtbase and qtsvg, the PDF4QT overlay ports, the baseline,
#   SOURCE.txt            what the archive is, what the build fetches in addition and how to verify it, and how to
#                         rebuild with a modified Qt,
# and appends its SHA-256 to <OutDir>/SHA256SUMS.txt.
param(
    [Parameter(Mandatory = $true)][string]$OutDir,
    [Parameter(Mandatory = $true)][string]$Pdf4QtDir,
    [Parameter(Mandatory = $true)][string]$VcpkgRoot,
    [string]$Version = '1.4.0-rc.1'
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

# What the build fetches in addition (review finding M4 of the OCR review: the archive is not self-contained).
$overlayDir = Join-Path $Pdf4QtDir 'vcpkg/overlays/general'
$manifestJson = Get-Content -Raw (Join-Path $source 'vcpkg.json') | ConvertFrom-Json
$portLines = foreach ($dependency in $manifestJson.dependencies) {
    $port = if ($dependency -is [string]) { $dependency } else { $dependency.name }
    $overlay = Join-Path $overlayDir "$port/vcpkg.json"
    $portJson = if (Test-Path $overlay) { $overlay } else { Join-Path $VcpkgRoot "ports/$port/vcpkg.json" }
    $data = Get-Content -Raw $portJson | ConvertFrom-Json
    $portVersion = @($data.version, $data.'version-semver', $data.'version-date', $data.'version-string') | Where-Object { $_ } | Select-Object -First 1
    $origin = if (Test-Path $overlay) { 'PDF4QT overlay port, in this archive' } elseif ($port -in @('qtbase', 'qtsvg')) { 'source in qt/, port in vcpkg/ports' } else { 'vcpkg port at the baseline' }
    '       {0,-14} {1,-12} ({2})' -f $port, $portVersion, $origin
}
$ocrCmake = Get-Content -Raw (Join-Path $source 'cmake/OcrModels.cmake')
$ocrRevision = [regex]::Match($ocrCmake, 'set\(_ocr_revision ([0-9a-f]+)\)').Groups[1].Value
$ocrModels = [regex]::Matches($ocrCmake, 'pdf_ninja_ocr_model\((\S+) ([0-9a-f]{64})\)')
if (-not $ocrRevision -or $ocrModels.Count -lt 3) { throw 'Cannot read the pinned OCR models from cmake/OcrModels.cmake' }
$modelLines = ($ocrModels | ForEach-Object {
    "       $($_.Groups[1].Value)`n         SHA-256 $($_.Groups[2].Value)`n         https://raw.githubusercontent.com/tesseract-ocr/tessdata_fast/$ocrRevision/$($_.Groups[1].Value)"
}) -join "`n"

@"
PDF Ninja $Version - corresponding source

This archive belongs to PDF-Ninja.exe $Version (GNU LGPL-3.0, section 4 d 0). It contains the source of PDF Ninja,
the part of the PDF4QT engine that is built, the Qt sources and the build recipes applied to Qt. It is NOT
self-contained: the build fetches further inputs at pinned versions (list below), so a rebuild needs network access
or these inputs prepared in advance. Each of them is checked against a fixed checksum during the build.

Contents

  pdf-ninja/   PDF Ninja source, MIT (commit $pdfNinjaCommit of https://github.com/sscheidl/joomex);
               build instructions: pdf-ninja/docs/BUILD_WINDOWS.md; CI workflow: pdf-ninja/ci/
  pdf4qt/      the part of the PDF4QT engine that PDF Ninja builds, MIT: $($Pdf4QtPaths -join ', ')
               (commit $pdf4qtCommit of https://github.com/JakubMelka/PDF4QT; the rest of that tree is not part of
               the executable). The files are unmodified; the build applies the patches in pdf-ninja/patches/pdf4qt
               to copies of them (pdf-ninja/docs/UPSTREAM.md).
$qtList
  vcpkg/       vcpkg port files and patches of qtbase and qtsvg as applied to the Qt sources above, the PDF4QT overlay
               ports, and the vcpkg baseline commit (BASELINE.txt)

Fetched by the build, not in this archive

  1. vcpkg itself at commit $vcpkgCommit (https://github.com/microsoft/vcpkg; the
     tool binary that bootstrap-vcpkg.bat downloads is fixed by that commit).
  2. The source archives of the other libraries, through the vcpkg ports at that commit. Direct dependencies
     (pdf-ninja/vcpkg.json; versions at the baseline):
$($portLines -join "`n")
     plus their own dependencies, among them Leptonica (for Tesseract), giflib, libwebp, LibTIFF and liblzma.
     The complete list with versions and features is "dependencies" in build-manifest.json of the same build.
     Verification: vcpkg compares every download with the SHA-512 written in the port file at the baseline commit
     (ports/<name>/portfile.cmake in the vcpkg repository) and stops on a mismatch.
  3. The German and English OCR models and their licence, from tesseract-ocr/tessdata_fast at revision
     ${ocrRevision}:
$modelLines
     Verification: CMake checks the SHA-256 above (pdf-ninja/cmake/OcrModels.cmake) on every configure and stops on
     a mismatch. Offline: put the three files into a folder and configure with -DPDF_NINJA_OCR_MODELS_DIR=<folder>.
     The licence text of tessdata_best (base of the science model) is fetched the same way and SHA-256 checked:
     https://raw.githubusercontent.com/tesseract-ocr/tessdata_best/e12c65a915945e4c28e237a9b52bc4a8f39a0cec/LICENSE
     (put it into that folder as tessdata-best-LICENSE when configuring offline). The science model itself,
     pdf-ninja/ocr-models/sci.traineddata, is part of this archive (pinned in cmake/OcrModels.cmake).

Rebuilding with a modified Qt

  0. Unpack this archive into a short path without spaces, for example D:\pdfn: the build creates long paths, and
     the linker cannot open files whose full path is longer than 260 characters.
  1. Clone vcpkg, check out the commit above and run bootstrap-vcpkg.bat.
  2. Copy vcpkg/ports/qtbase (and qtsvg, if changed) from this archive into a folder of your own, for example
     D:\my-ports. Put your change to the Qt source into a patch file in that port folder and add its name to the
     patch list at the top of portfile.cmake (set(`${PORT}_PATCHES ...)).
     The unmodified Qt archive is qt/ above; vcpkg takes it from the URL in port.data.cmake, or from its downloads
     folder if you copy it there.
  3. Configure with the PDF4QT overlay ports and your ports, your ports first:
       `$env:PDF4QT_SOURCE_DIR = '<this archive>\pdf4qt'
       `$env:VCPKG_ROOT = '<vcpkg checkout>'
       cmake --preset windows-release -DVCPKG_OVERLAY_PORTS="D:/my-ports;<this archive>/pdf4qt/vcpkg/overlays/general"
       cmake --build --preset windows-release
     from pdf-ninja/ in the Visual Studio x64 developer environment. vcpkg rebuilds the changed Qt ports and what
     depends on them; the result, build\windows-release\src\app\PDF-Ninja.exe, is linked statically with the
     modified Qt. Details: pdf-ninja/docs/BUILD_WINDOWS.md, section D.
"@ | Set-Content -Encoding utf8 (Join-Path $stage 'SOURCE.txt')

$name = "PDF-Ninja-$Version-corresponding-source.zip"
$archive = Join-Path $OutDir $name
if (Test-Path $archive) { Remove-Item $archive }
Compress-Archive -Path (Join-Path $stage '*') -DestinationPath $archive -CompressionLevel Optimal
Remove-Item -Recurse -Force $stage
$sha = (Get-FileHash $archive -Algorithm SHA256).Hash.ToLowerInvariant()
"$sha  $name" | Add-Content -Encoding ascii (Join-Path $OutDir 'SHA256SUMS.txt')
Write-Host "$name : $((Get-Item $archive).Length) bytes, sha256 $sha"
