# Validates the compiled plugins inside a real AviSynth+ process.
#
# Every case in tests/avs is rendered through avshost.exe, which pulls frames so
# that the filters actually run. Cases that produce a Compare() log must show a
# deviation of zero (OpenCL output == CUDA output); cases without a log only have
# to render without an AviSynth error (they assert on their own).
#
#   pwsh -File scripts/test-avisynth.ps1
#   pwsh -File scripts/test-avisynth.ps1 -OpenCL build/Release/AvsCLVpp.dll -CUDA build-direct/AvsNVVpp.dll

param(
    [string]$HostExe = "build\Release\avshost.exe",
    [string]$OpenCL = "build\Release\AvsCLVpp.dll",
    [string]$CUDA = "build-direct\AvsNVVpp.dll",
    [string]$Avsi = "scripts\AviSynthVPPFilters.avsi",
    [string]$WorkDir = "build\avstest",
    [int]$Frames = 6
)

$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot

function Resolve-RepoPath([string]$path) {
    if ([System.IO.Path]::IsPathRooted($path)) { return $path }
    return (Join-Path $root $path)
}

function ToAvsPath([string]$path) { return ($path -replace "\\", "/") }

$hostExe = Resolve-RepoPath $HostExe
$openclDll = Resolve-RepoPath $OpenCL
$cudaDll = Resolve-RepoPath $CUDA
$avsiFile = Resolve-RepoPath $Avsi
$work = Resolve-RepoPath $WorkDir

foreach ($path in @($hostExe, $openclDll, $cudaDll, $avsiFile)) {
    if (-not (Test-Path $path)) { throw "missing file: $path (build the plugins and the avshost target first)" }
}
if (-not (Test-Path $work)) { New-Item -ItemType Directory -Path $work | Out-Null }

# The CUDA runtime has to be discoverable for AvsNVVpp.dll.
if ($env:PATH -notlike "*CUDA\v13.3\bin*") {
    $cudaBin = "C:\Program Files\NVIDIA GPU Computing Toolkit\CUDA\v13.3\bin"
    if (Test-Path $cudaBin) { $env:PATH = "$cudaBin;$env:PATH" }
}

$cases = Get-ChildItem (Join-Path $root "tests\avs") -Filter *.avs | Sort-Object Name
$results = @()
$failed = 0

foreach ($case in $cases) {
    $name = $case.BaseName
    $log = Join-Path $work "$name.log"
    $script = Join-Path $work "$name.avs"
    $outFile = Join-Path $work "$name.out"
    if (Test-Path $log) { Remove-Item $log -Force }

    $text = Get-Content $case.FullName -Raw
    $text = $text.Replace("@CL@", (ToAvsPath $openclDll))
    $text = $text.Replace("@NV@", (ToAvsPath $cudaDll))
    $text = $text.Replace("@AVSI@", (ToAvsPath $avsiFile))
    $text = $text.Replace("@LOG@", (ToAvsPath $log))
    Set-Content -Path $script -Value $text -Encoding ASCII

    cmd /c "`"$hostExe`" `"$script`" --frames $Frames > `"$outFile`" 2>&1"
    $rc = $LASTEXITCODE

    $status = "PASS"
    $detail = "rendered"
    if ($rc -ne 0) {
        $status = "FAIL"
        $errorLine = Get-Content $outFile | Select-String -Pattern "error" | Select-Object -First 1
        if ($errorLine) { $detail = $errorLine.Line.Trim() } else { $detail = "avshost exit code $rc" }
    } elseif (Test-Path $log) {
        $maxDev = 0
        $frameCount = 0
        foreach ($line in Get-Content $log) {
            if ($line -match "^\s*\d+\s+[-+\d.]+\s+[-+\d.]+\s+(-?\d+)\s+(-?\d+)") {
                $frameCount++
                foreach ($value in @($Matches[1], $Matches[2])) {
                    $dev = [Math]::Abs([int]$value)
                    if ($dev -gt $maxDev) { $maxDev = $dev }
                }
            }
        }
        if ($frameCount -eq 0) {
            $status = "FAIL"
            $detail = "Compare() log has no frame lines"
        } elseif ($maxDev -ne 0) {
            $status = "FAIL"
            $detail = "backends differ by up to $maxDev LSB over $frameCount frame(s)"
        } else {
            $detail = "identical in $frameCount frame(s)"
        }
    }

    if ($status -ne "PASS") { $failed++ }
    $results += [PSCustomObject]@{ Case = $name; Result = $status; Detail = $detail }
    "{0,-4} {1,-16} {2}" -f $status, $name, $detail
}

""
"$($results.Count - $failed)/$($results.Count) AviSynth cases passed"
if ($failed -gt 0) { exit 1 }
exit 0
