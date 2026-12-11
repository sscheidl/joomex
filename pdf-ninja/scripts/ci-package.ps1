# PDF Ninja - checks and packaging of a Windows build (used by the CI workflow and by scripts/build-windows.ps1).
#
#   pwsh scripts/ci-package.ps1 -BuildDir build/windows-release -OutDir out -Pdf4QtDir <checkout> [-VcpkgRoot <vcpkg>]
#
# 1. PE imports of PDF-Ninja.exe (normal and delay-load) against an allow-list of Windows system DLLs.
# 2. Smoke test from a folder that contains only the EXE, made read-only, started with another working directory and
#    a PDF in a folder with umlauts and spaces; the process reports every loaded module (must all be system DLLs).
# 3. The same start through a UNC path (\\localhost\C$\...), when the administrative share is reachable.
# 4. SHA-256, build manifest, license folder.
# Exit code 0 only when the import check and the isolated smoke test pass.
param(
    [Parameter(Mandatory = $true)][string]$BuildDir,
    [Parameter(Mandatory = $true)][string]$OutDir,
    [Parameter(Mandatory = $true)][string]$Pdf4QtDir,
    [string]$VcpkgRoot = $env:VCPKG_ROOT,
    [string]$Version = '1.2.0-rc.1'
)
$ErrorActionPreference = 'Stop'
$source = Split-Path -Parent $PSScriptRoot
$exe = Join-Path $BuildDir 'src/app/PDF-Ninja.exe'
if (-not (Test-Path $exe)) { throw "Missing $exe" }
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
# Absolute paths: the smoke tests start the EXE with another working directory.
$OutDir = (Resolve-Path $OutDir).Path
$BuildDir = (Resolve-Path $BuildDir).Path
$exe = (Resolve-Path $exe).Path
$runtime = Join-Path $OutDir 'runtime'
$reports = Join-Path $OutDir 'reports'
New-Item -ItemType Directory -Force -Path $runtime, $reports | Out-Null
Copy-Item $exe $runtime
$failures = @()

# ---- 1. PE imports ----
$dumpbin = (Get-Command dumpbin.exe -ErrorAction SilentlyContinue).Source
$imports = @()
if ($dumpbin) {
    $text = & $dumpbin /nologo /dependents $exe
    $text | Set-Content (Join-Path $reports 'pe-dependents.txt')
    $imports = $text | Where-Object { $_ -match '^\s+(\S+\.dll)\s*$' } | ForEach-Object { $Matches[1].ToLowerInvariant() } | Sort-Object -Unique
    # Windows system DLLs (present on every Windows 10/11 installation). Anything else would have to ship next to the EXE.
    $allowed = @('kernel32.dll','user32.dll','gdi32.dll','advapi32.dll','shell32.dll','ole32.dll','oleaut32.dll','comdlg32.dll',
                 'comctl32.dll','uxtheme.dll','dwmapi.dll','imm32.dll','winmm.dll','ws2_32.dll','crypt32.dll','secur32.dll',
                 'mscms.dll','version.dll','netapi32.dll','userenv.dll','shlwapi.dll','setupapi.dll','d3d9.dll','d3d11.dll',
                 'd3d12.dll','dxgi.dll','dwrite.dll','d2d1.dll','wtsapi32.dll','authz.dll','ncrypt.dll','bcrypt.dll',
                 'iphlpapi.dll','dnsapi.dll','psapi.dll','mpr.dll','shcore.dll','cfgmgr32.dll','dcomp.dll','winhttp.dll',
                 'wininet.dll','rpcrt4.dll','normaliz.dll','usp10.dll','msimg32.dll','opengl32.dll','propsys.dll',
                 'powrprof.dll','userenv.dll','ntdll.dll','combase.dll','sspicli.dll','wldap32.dll',
                 # Windows system DLLs as well: UI Automation (accessibility) and the ICU of Windows 10 1703+ (Qt winsdkicu)
                 'uiautomationcore.dll','icuuc.dll','icuin.dll','icu.dll')
    $foreign = $imports | Where-Object { $_ -notin $allowed -and $_ -notlike 'api-ms-win-*' -and $_ -notlike 'ext-ms-win-*' }
    if ($foreign) { $failures += "Non-system DLL imports: $($foreign -join ', ')" }
} else {
    $failures += 'dumpbin.exe not found (run in a Visual Studio developer shell)'
}

# ---- 2. Isolated smoke test ----
function Invoke-Smoke([string]$ExePath, [string]$Pdf, [string]$Out, [string]$WorkDir, [string[]]$Extra = @()) {
    New-Item -ItemType Directory -Force -Path $Out | Out-Null
    $watch = [System.Diagnostics.Stopwatch]::StartNew()
    $result = [ordered]@{ exitCode = $null; wallMs = $null; report = $null; error = $null }
    try {
        $arguments = @('--smoke-test', "`"$Pdf`"", "`"$Out`"") + @($Extra | ForEach-Object { "`"$_`"" })
        $p = Start-Process -FilePath $ExePath -ArgumentList $arguments -WorkingDirectory $WorkDir -PassThru
        if (-not $p.WaitForExit(300000)) { $p.Kill(); $result.error = 'no exit within 300 s' }
        $result.exitCode = $p.ExitCode
    } catch {
        $result.error = $_.Exception.Message
    }
    $watch.Stop()
    $result.wallMs = $watch.ElapsedMilliseconds
    $json = Join-Path $Out 'smoke.json'
    if (Test-Path $json) { $result.report = Get-Content $json -Raw | ConvertFrom-Json }
    return $result
}

$isolated = Join-Path ([System.IO.Path]::GetTempPath()) "pdf-ninja-isolated-$([guid]::NewGuid().ToString('N').Substring(0, 8))"
New-Item -ItemType Directory -Force -Path $isolated | Out-Null
Copy-Item $exe $isolated
$dataDir = Join-Path ([System.IO.Path]::GetTempPath()) 'PDF Ninja Prüfung äöü ß'
New-Item -ItemType Directory -Force -Path $dataDir | Out-Null
& python (Join-Path $source 'tests/fixtures/make_fixtures.py') (Join-Path $dataDir 'fixtures') | Out-Null
$pdf = Join-Path $dataDir 'Klassenarbeit Muster ä.pdf'
Copy-Item (Join-Path $dataDir 'fixtures/scan-ocr.pdf') $pdf
# Searchable export through the main window (review findings L2 and M2): page 1 of the scan with the name redacted,
# page 2 below a digital header of 41 characters, recognized after the question about skipped pages.
$ocrPdf = Join-Path $dataDir 'Arbeitsblatt Scan ü.pdf'
Copy-Item (Join-Path $dataDir 'fixtures/ocr-ui.pdf') $ocrPdf
$ocrFixture = (Get-Content (Join-Path $dataDir 'fixtures/fixtures.json') -Raw | ConvertFrom-Json).'ocr-ui.pdf'
$ocrMask = ($ocrFixture.pages[0].markers.TEST_NAME_9A_XYZ | ForEach-Object { $_.ToString([cultureinfo]::InvariantCulture) }) -join ','
# Read-only program folder: deny writing and deleting for the current user (also for an administrator account).
# Only specific rights: the simple right "W" also contains SYNCHRONIZE and READ_CONTROL, and denying those makes the
# EXE impossible to start.
& icacls $isolated /deny "$($env:USERNAME):(OI)(CI)(WD,AD,WEA,WA,DE,DC)" | Out-Null
$smoke = Invoke-Smoke (Join-Path $isolated 'PDF-Ninja.exe') $pdf (Join-Path $reports 'smoke-isolated') $dataDir @($ocrPdf, $ocrMask)
& icacls $isolated /remove:d "$($env:USERNAME)" | Out-Null
$extra = Get-ChildItem -Force $isolated | Where-Object { $_.Name -ne 'PDF-Ninja.exe' }
if ($smoke.exitCode -ne 0 -or -not $smoke.report -or -not $smoke.report.rendered) { $failures += "Isolated smoke test failed (exit $($smoke.exitCode); $($smoke.error))" }
if ($extra) { $failures += "Files created next to the EXE: $($extra.Name -join ', ')" }
$ocr = if ($smoke.report) { $smoke.report.searchableSave } else { $null }
$ocrProblems = @()
if (-not $ocr -or -not $ocr.saved) {
    $ocrProblems += 'not saved'
} else {
    $exports = @($ocr.exports)
    $offered = @($ocr.offeredPages)
    $text = @($ocr.text)
    if ($exports.Count -ne 2 -or -not $exports[0].ok -or -not $exports[1].ok) { $ocrProblems += "exports: $($exports | ConvertTo-Json -Compress -Depth 4)" }
    elseif ($exports[0].rasterized -ne 1 -or "$(@($exports[0].ocrPages))" -ne '0' -or "$(@($exports[1].ocrPages))" -ne '1') { $ocrProblems += "pages: $($exports | ConvertTo-Json -Compress -Depth 4)" }
    if ($offered.Count -ne 1 -or $offered[0].page -ne 1 -or $offered[0].visibleCharacters -ne 41) { $ocrProblems += "skipped pages offered: $($offered | ConvertTo-Json -Compress)" }
    if ($text.Count -ne 2) { $ocrProblems += "$($text.Count) pages read back" }
    else {
        if (-not ($text[0].Contains('MITOCHONDRIEN') -and $text[0].Contains('RIBOSOMEN'))) { $ocrProblems += 'page 1 not searchable' }
        if ($text[0].Contains('TEST_NAME') -or $text[0].Contains('XYZ')) { $ocrProblems += 'redacted name found on page 1' }
        if (-not $text[1].Contains('CHLOROPHYLL')) { $ocrProblems += 'skipped page 2 not recognized after the question' }
        if (([regex]::Matches($text[1], 'Arbeitsblatt')).Count -ne 1) { $ocrProblems += 'header of page 2 not exactly once' }
    }
}
if ($ocrProblems) { $failures += "Searchable save through the window failed: $($ocrProblems -join '; ')" }
# Profile "Science & Technology" (advanced OCR): the same window saves the file again with the bundled science model
# and replaces the PDF Ninja layers it has just written. The redacted name stays out, no text is doubled.
$sci = if ($ocr) { $ocr.science } else { $null }
$sciProblems = @()
if (-not $sci -or -not $sci.saved -or -not $sci.ok) {
    $sciProblems += "not saved: $($sci | ConvertTo-Json -Compress -Depth 3)"
} else {
    if ($sci.replacedLayers -ne 2 -or $sci.ocrPages -ne 2 -or $sci.currentLayers -ne 0) { $sciProblems += "layers: replaced $($sci.replacedLayers), OCR pages $($sci.ocrPages), kept $($sci.currentLayers)" }
    $t = @($sci.text)
    if ($t.Count -ne 2) { $sciProblems += "$($t.Count) pages read back" }
    else {
        # The fixture is a coarse bitmap font: reading quality is measured by the benchmark, not here.
        if (([regex]::Matches($t[0], 'BIOLOGIE')).Count -ne 1) { $sciProblems += 'page 1 text not exactly once' }
        if ($t[0].Contains('TEST_NAME') -or $t[0].Contains('XYZ')) { $sciProblems += 'redacted name found on page 1' }
        if (([regex]::Matches($t[0], 'RIBOSOMEN')).Count -gt 1 -or ([regex]::Matches($t[1], 'CHLOROPHYLL')).Count -gt 1) { $sciProblems += 'text doubled' }
        if (([regex]::Matches($t[1], 'Arbeitsblatt')).Count -ne 1) { $sciProblems += 'header of page 2 not exactly once' }
    }
}
if ($sciProblems) { $failures += "Science profile save through the window failed: $($sciProblems -join '; ')" }
$exeFull = (Resolve-Path (Join-Path $isolated 'PDF-Ninja.exe')).Path
$windir = $env:WINDIR.TrimEnd('\') + '\'
$nonSystem = @()
if ($smoke.report) {
    $nonSystem = $smoke.report.modules | Where-Object { $_ -ne $exeFull -and -not $_.StartsWith($windir, [System.StringComparison]::OrdinalIgnoreCase) }
    if ($nonSystem) { $failures += "Loaded non-system modules: $($nonSystem -join ', ')" }
}

# ---- 3. UNC path ----
$unc = $null
$drive = $isolated.Substring(0, 1)
$uncExe = "\\localhost\$drive`$" + $isolated.Substring(2) + '\PDF-Ninja.exe'
if (Test-Path $uncExe) {
    $unc = Invoke-Smoke $uncExe $pdf (Join-Path $reports 'smoke-unc') $dataDir
} else {
    $unc = @{ exitCode = $null; note = "UNC path $uncExe not reachable on this machine - NOT RUN" }
}

# ---- 4. Hashes, manifest, licenses ----
$hash = (Get-FileHash (Join-Path $runtime 'PDF-Ninja.exe') -Algorithm SHA256).Hash.ToLowerInvariant()
"$hash  PDF-Ninja.exe" | Set-Content -Encoding ascii (Join-Path $OutDir 'SHA256SUMS.txt')

$cache = Get-Content (Join-Path $BuildDir 'CMakeCache.txt')
function CacheValue([string]$name) { ($cache | Where-Object { $_ -like "${name}:*" } | Select-Object -First 1) -replace '^[^=]*=', '' }
$compiler = (& cl.exe 2>&1 | Select-Object -First 1) -as [string]
# Installed packages of the build (review finding A3-M1: the inventory must be complete, or packaging fails).
$vcpkgList = @()
if ($VcpkgRoot) {
    $installRoot = Join-Path $BuildDir 'vcpkg_installed'
    $listOutput = & (Join-Path $VcpkgRoot 'vcpkg.exe') list "--x-install-root=$installRoot" --x-json 2>$null
    if ($LASTEXITCODE -ne 0) {
        $failures += "vcpkg list failed (exit $LASTEXITCODE)"
    } else {
        try {
            $installed = ($listOutput -join "`n") | ConvertFrom-Json
            $vcpkgList = @($installed.PSObject.Properties | ForEach-Object {
                $v = $_.Value
                [ordered]@{ package = $v.package_name; triplet = $v.triplet; version = $v.version; portVersion = $v.port_version; features = @($v.features) }
            } | Sort-Object { $_.package })
        } catch {
            $failures += "vcpkg list output is not JSON: $($_.Exception.Message)"
        }
        $names = @($vcpkgList | ForEach-Object { $_.package })
        $missing = @('qtbase', 'qtsvg', 'openssl', 'freetype', 'harfbuzz', 'lcms', 'openjpeg', 'libjpeg-turbo', 'libpng', 'zlib', 'blend2d', 'clipper2', 'tesseract', 'leptonica') |
            Where-Object { $_ -notin $names }
        if ($missing) { $failures += "Dependency inventory incomplete, missing: $($missing -join ', ')" }
        $noLicense = @($names | Where-Object { -not (Test-Path (Join-Path $installRoot "x64-windows-static-release/share/$_/copyright")) })
        if ($noLicense) { $failures += "No license file for: $($noLicense -join ', ')" }
        # Every installed port must be named in THIRD_PARTY_NOTICES.md (review finding L1 of the OCR build: four
        # libraries linked for Leptonica were missing). Not part of the executable: build helpers, header-only
        # registries, the system OpenGL port and libspng (comes with libjpeg-turbo, not linked; see the notices).
        $notices = Get-Content (Join-Path $source 'THIRD_PARTY_NOTICES.md') -Raw
        $notLinked = @('egl-registry', 'opengl-registry', 'opengl', 'libspng')
        $unnamed = @($names | Where-Object { $_ -notlike 'vcpkg-*' -and $_ -notin $notLinked -and
                                               $notices.IndexOf($_, [StringComparison]::OrdinalIgnoreCase) -lt 0 })
        if ($unnamed) { $failures += "Not named in THIRD_PARTY_NOTICES.md: $($unnamed -join ', ')" }
    }
} else {
    $failures += 'VcpkgRoot not given: no dependency inventory'
}
$manifest = [ordered]@{
    product = 'PDF Ninja'; version = $Version; status = $(if ($Version -match '-') { 'internal test build - not released' } else { 'stable release build' })
    commit = (& git -C $source rev-parse HEAD); pdf4qtCommit = (& git -C $Pdf4QtDir rev-parse HEAD)
    vcpkgCommit = if ($VcpkgRoot) { & git -C $VcpkgRoot rev-parse HEAD } else { $null }
    compiler = $compiler; cmake = (& cmake --version | Select-Object -First 1)
    cxxFlagsRelease = CacheValue 'CMAKE_CXX_FLAGS_RELEASE'; exeLinkerFlags = CacheValue 'CMAKE_EXE_LINKER_FLAGS'
    msvcRuntime = 'MultiThreaded (static, /MT)'; triplet = CacheValue 'VCPKG_TARGET_TRIPLET'
    exe = [ordered]@{ name = 'PDF-Ninja.exe'; bytes = (Get-Item (Join-Path $runtime 'PDF-Ninja.exe')).Length; sha256 = $hash }
    peImports = $imports; dependencies = $vcpkgList
    smokeIsolated = $smoke; smokeUnc = $unc
    runner = [ordered]@{ os = $env:ImageOS; image = $env:ImageVersion; processor = $env:PROCESSOR_IDENTIFIER; cpus = $env:NUMBER_OF_PROCESSORS }
    checks = [ordered]@{ failures = $failures }
}
$manifest | ConvertTo-Json -Depth 8 | Set-Content -Encoding utf8 (Join-Path $OutDir 'build-manifest.json')

$licenses = Join-Path $OutDir 'licenses'
New-Item -ItemType Directory -Force -Path $licenses | Out-Null
Copy-Item (Join-Path $source 'THIRD_PARTY_NOTICES.md') $licenses
Copy-Item (Join-Path $source 'LICENSE') (Join-Path $licenses 'PDF-Ninja-LICENSE.txt')
Copy-Item (Join-Path $source 'licenses/*') $licenses   # LGPL/GPL texts, Qt third-party notices, SOURCE.txt
Copy-Item (Join-Path (CacheValue 'PDF_NINJA_OCR_MODELS_DIR') 'LICENSE') (Join-Path $licenses 'tessdata-fast-LICENSE.txt')
Copy-Item (Join-Path (CacheValue 'PDF_NINJA_OCR_MODELS_DIR') 'tessdata-best-LICENSE') (Join-Path $licenses 'tessdata-best-LICENSE.txt')
Copy-Item (Join-Path $Pdf4QtDir 'LICENSE') (Join-Path $licenses 'PDF4QT-LICENSE.txt')
Copy-Item (Join-Path $Pdf4QtDir 'Pdf4QtLibCore/cmaps/LICENSE.txt') (Join-Path $licenses 'Adobe-CMap-resources-LICENSE.txt')
Copy-Item (Join-Path $Pdf4QtDir 'Pdf4QtLibCore/liberation-fonts-ttf/LICENSE') (Join-Path $licenses 'Liberation-fonts-LICENSE.txt')
$share = Join-Path $BuildDir 'vcpkg_installed/x64-windows-static-release/share'
if (Test-Path $share) {
    Get-ChildItem $share -Directory | ForEach-Object {
        $c = Join-Path $_.FullName 'copyright'
        if (Test-Path $c) { Copy-Item $c (Join-Path $licenses "vcpkg-$($_.Name).txt") }
    }
}

Write-Host "PDF-Ninja.exe: $((Get-Item (Join-Path $runtime 'PDF-Ninja.exe')).Length) bytes, sha256 $hash"
Write-Host "Imports: $($imports -join ', ')"
Write-Host "Dependencies ($(@($vcpkgList).Count)): $((@($vcpkgList) | ForEach-Object { "$($_.package) $($_.version)" }) -join ', ')"
foreach ($run in @(@{ name = 'isolated'; r = $smoke }, @{ name = 'UNC'; r = $unc })) {
    $r = $run.r
    if ($r.report) {
        Write-Host "Smoke $($run.name): exit $($r.exitCode), opened=$($r.report.opened) rendered=$($r.report.rendered) windowIcon=$($r.report.windowIcon) wall=$($r.wallMs) ms firstPage=$($r.report.firstPageMs) ms peak=$($r.report.peakWorkingSetMB) MB, $(@($r.report.modules).Count) modules, application $($r.report.applicationPath), working directory $($r.report.workingDirectory)"
        if ($r.report.searchableSave) {
            $o = $r.report.searchableSave
            Write-Host "  Searchable save: saved=$($o.saved) in $($o.milliseconds) ms, exports $((@($o.exports) | ForEach-Object { "ok=$($_.ok) OCR pages [$(@($_.ocrPages) -join ',')]" }) -join ' / '), skipped pages offered $(@($o.offeredPages).Count)"
            if ($o.science) { Write-Host "  Science profile save: saved=$($o.science.saved) in $($o.science.milliseconds) ms, OCR pages $($o.science.ocrPages), replaced layers $($o.science.replacedLayers)" }
        }
    } else {
        Write-Host "Smoke $($run.name): exit $($r.exitCode), no report; $($r.error) $($r.note)"
    }
}
if ($smoke.report) {
    Write-Host 'Modules loaded by the isolated start:'
    $smoke.report.modules | ForEach-Object { Write-Host "  $_" }
}
if ($failures) {
    $failures | ForEach-Object { Write-Host "FAIL: $_" }
    exit 1
}
Write-Host 'All packaging checks passed.'
