param([string]$Platform)
$ErrorActionPreference = 'Stop'
function Check-Native { if ($LASTEXITCODE -ne 0) { throw "Native command failed: $LASTEXITCODE" } }
# Baseline and candidate built on the same runner/compiler.
git worktree add --detach baseline 8621dec59813c1956e7d8a60ca98af51a6332aa9
Check-Native
Copy-Item tests/qualification/scan_benchmark.cpp baseline/tests/scan_benchmark.cpp
Add-Content baseline/CMakeLists.txt @'

add_executable(dff_scan_benchmark tests/scan_benchmark.cpp)
target_link_libraries(dff_scan_benchmark PRIVATE dff_core)
'@
cmake -S baseline -B build-baseline -A $Platform
Check-Native
cmake --build build-baseline --config Release --target dff_scan_benchmark DublicateFileFinder --parallel
Check-Native
cmake -S . -B build-ipo -A $Platform -DCMAKE_INTERPROCEDURAL_OPTIMIZATION_RELEASE=ON
Check-Native
cmake --build build-ipo --config Release --parallel
Check-Native
$variants = [ordered]@{baseline='build-baseline';normal='build';ipo='build-ipo'}
foreach ($v in $variants.Keys) {
    $exe = Get-Item (Join-Path $variants[$v] 'Release/Dublicate File Finder.exe')
    Write-Host "SIZE $v $($exe.Length)"
}
$fixture=Join-Path $env:RUNNER_TEMP 'dff-comparison-fixture'
& 'build/Release/dff_scan_benchmark.exe' $fixture prepare
Check-Native
function Measure-Scan($variant,$workers) {
    $exe=Join-Path $variants[$variant] 'Release/dff_scan_benchmark.exe'
    $value=& $exe $fixture $workers
    Check-Native
    return [double]::Parse(($value | Select-Object -Last 1),[Globalization.CultureInfo]::InvariantCulture)
}
function Median($values) { $sorted=@($values | Sort-Object); return $sorted[[int][Math]::Floor($sorted.Count/2)] }
$report=@()
foreach ($workers in 1,8,128) {
    foreach ($v in $variants.Keys) { $null=Measure-Scan $v $workers }
    $ratiosNormal=@();$ratiosIpo=@()
    for ($round=0;$round -lt 5;$round++) {
        $order=@('baseline','normal','ipo')
        if ($round % 3 -eq 1) {$order=@('normal','ipo','baseline')}
        if ($round % 3 -eq 2) {$order=@('ipo','baseline','normal')}
        $samples=@{}
        foreach ($v in $order) { $samples[$v]=Measure-Scan $v $workers }
        $ratiosNormal+=($samples.normal/$samples.baseline)
        $ratiosIpo+=($samples.ipo/$samples.baseline)
        $report += [pscustomobject]@{workers=$workers;round=$round;baseline_ms=$samples.baseline;normal_ms=$samples.normal;ipo_ms=$samples.ipo}
        Write-Host "SCAN workers=$workers round=$round baseline=$($samples.baseline) normal=$($samples.normal) ipo=$($samples.ipo)"
    }
    Write-Host "MEDIAN workers=$workers normal_ratio=$(Median $ratiosNormal) ipo_ratio=$(Median $ratiosIpo)"
}
$report | Export-Csv -NoTypeInformation build/scan-comparison.csv
Remove-Item $fixture -Recurse -Force
# The report is evidence, not a flaky hosted-runner timing gate.
ctest --test-dir build-ipo -C Release --output-on-failure
Check-Native
