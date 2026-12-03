# PDF Ninja - start probe for the CI: starts each built program with a time limit and shows its output.
# When a program does not end in time, the Windows debugger (cdb.exe of the Windows SDK, if installed) prints the
# stacks of all threads before the process is stopped. Only for diagnosis; the result does not decide the build.
#
#   pwsh scripts/ci-hang-probe.ps1 -BuildDir build/windows-release -Fixtures <folder with scan.pdf>
param(
    [Parameter(Mandatory = $true)][string]$BuildDir,
    [Parameter(Mandatory = $true)][string]$Fixtures,
    [int]$Seconds = 60
)
$ErrorActionPreference = 'Continue'
$cdb = @("${env:ProgramFiles(x86)}\Windows Kits\10\Debuggers\x64\cdb.exe",
         "${env:ProgramFiles}\Windows Kits\10\Debuggers\x64\cdb.exe") | Where-Object { Test-Path $_ } | Select-Object -First 1
Write-Host "cdb: $cdb"

function Invoke-Probe([string]$Name, [string]$Exe, [string[]]$Arguments, [hashtable]$Environment) {
    Write-Host "::group::$Name"
    $psi = [System.Diagnostics.ProcessStartInfo]::new((Resolve-Path $Exe).Path)
    foreach ($a in $Arguments) { $psi.ArgumentList.Add($a) }
    $psi.UseShellExecute = $false
    $psi.RedirectStandardOutput = $true
    $psi.RedirectStandardError = $true
    $psi.WorkingDirectory = (Split-Path -Parent (Resolve-Path $Exe).Path)
    foreach ($k in $Environment.Keys) { $psi.Environment[$k] = $Environment[$k] }
    $watch = [System.Diagnostics.Stopwatch]::StartNew()
    $p = [System.Diagnostics.Process]::Start($psi)
    $out = $p.StandardOutput.ReadToEndAsync()
    $err = $p.StandardError.ReadToEndAsync()
    $status = 'ended'
    if (-not $p.WaitForExit($Seconds * 1000)) {
        $status = "NO EXIT after $Seconds s"
        if ($cdb) {
            $symbols = "$(Split-Path -Parent $psi.FileName)"
            & $cdb -pv -p $p.Id -y $symbols -lines -c '.reload; ~*kn 60; qd' 2>&1 | Select-Object -Last 600 | ForEach-Object { Write-Host $_ }
        }
        $p.Kill($true)
        $p.WaitForExit()
    }
    $watch.Stop()
    Write-Host "--- $Name : $status, exit code $($p.ExitCode), $($watch.ElapsedMilliseconds) ms"
    Write-Host '--- stdout (last 80 lines)'
    ($out.Result -split "`n") | Select-Object -Last 80 | ForEach-Object { Write-Host $_ }
    Write-Host '--- stderr (last 120 lines)'
    ($err.Result -split "`n") | Select-Object -Last 120 | ForEach-Object { Write-Host $_ }
    Write-Host '::endgroup::'
    Write-Host "RESULT $Name : $status"
}

$verbose = @{ QT_FORCE_STDERR_LOGGING = '1'; QT_DEBUG_PLUGINS = '1'; QT_LOGGING_RULES = 'qt.qpa.*=true;qt.text.font.*=true' }
$core = Join-Path $BuildDir 'tests/pdf-ninja-coretests.exe'
$tool = Join-Path $BuildDir 'tests/pdf-ninja-testtool.exe'
$app = Join-Path $BuildDir 'src/app/PDF-Ninja.exe'
$pdf = Join-Path $Fixtures 'scan.pdf'

Invoke-Probe 'core tests, offscreen' $core @('quarterNormalization') ($verbose + @{ QT_QPA_PLATFORM = 'offscreen' })
Invoke-Probe 'core tests, windows platform' $core @('quarterNormalization') ($verbose + @{ QT_QPA_PLATFORM = 'windows' })
Invoke-Probe 'test tool info, offscreen' $tool @('info', $pdf) ($verbose + @{ QT_QPA_PLATFORM = 'offscreen' })
$smokeOut = Join-Path $env:RUNNER_TEMP 'probe-smoke'
New-Item -ItemType Directory -Force -Path $smokeOut | Out-Null
Invoke-Probe 'PDF-Ninja.exe smoke test' $app @('--smoke-test', $pdf, $smokeOut) $verbose
exit 0
