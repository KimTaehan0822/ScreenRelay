# 게임컴 측정: 게임 FPS(PresentMon), CPU·GPU·메모리를 재고 결과를 송출컴 공유 페이지로 올린다.
# 실행: measure.bat 더블클릭, 또는 powershell -ExecutionPolicy Bypass -File measure.ps1 -Label wgc
param(
    [string]$Label = '',
    [int]$Seconds = 60,
    [string]$Server = "http://172.30.1.5:8000",
    [switch]$NoAdmin  # 송출컴에서 스크립트만 시험할 때 쓴다
)
$ErrorActionPreference = 'Stop'
$here = $PSScriptRoot

if (-not $Label) {
    # 배치 파일은 한국어를 깨뜨리므로 메뉴는 여기서 보여 준다
    Write-Host "측정할 구성을 고르세요"
    Write-Host "  1 = OBS 프로젝터"
    Write-Host "  2 = 시험 프로그램 WGC"
    Write-Host "  3 = 시험 프로그램 DDA"
    $Label = @{ '1' = 'obs'; '2' = 'wgc'; '3' = 'dda' }[(Read-Host "번호를 입력하고 Enter").Trim()]
    if (-not $Label) { Write-Host "1, 2, 3 중 하나를 입력하세요."; Read-Host "Enter를 누르면 종료합니다"; exit 1 }
}

$isAdmin = ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
if (-not $isAdmin -and -not $NoAdmin) {
    # PresentMon이 다른 프로그램의 프레임을 보려면 관리자 권한이 필요하다
    Start-Process powershell -Verb RunAs -ArgumentList "-NoExit -ExecutionPolicy Bypass -File `"$PSCommandPath`" -Label $Label -Seconds $Seconds -Server $Server"
    exit
}

$stamp = Get-Date -Format 'yyyyMMdd-HHmmss'
$out = Join-Path $here "measure-$Label-$stamp"
New-Item -ItemType Directory $out | Out-Null
# 게임이 포커스를 잃으면 FPS를 낮추는 경우가 있어 게임 창으로 돌아갈 시간을 준다
for ($left = 10; $left -gt 0; $left--) { Write-Host "$left 초 뒤 측정 시작. 지금 게임 화면으로 돌아가 게임을 진행하세요."; Start-Sleep 1 }
Write-Host "[$Label] $Seconds 초 동안 측정합니다. 게임 화면을 그대로 두세요."

$presentMon = Get-ChildItem $here -Filter 'PresentMon*.exe' | Select-Object -First 1
$pm = $null
if ($presentMon) {
    $pmArgs = "--output_file `"$out\presentmon.csv`" --v1_metrics --timed $Seconds --terminate_after_timed --stop_existing_session --no_console_stats"
    $pm = Start-Process $presentMon.FullName -ArgumentList $pmArgs -WindowStyle Hidden -PassThru
} else {
    Write-Host "PresentMon*.exe가 이 폴더에 없어 게임 FPS는 재지 않습니다."
}

$cores = [Environment]::ProcessorCount
$watch = 'obs64', 'spike'
$previous = @{}
$rows = New-Object System.Collections.Generic.List[string]
$rows.Add('time,cpu_total,gpu_3d,obs_cpu,obs_mem_mb,spike_cpu,spike_mem_mb')
$clock = [Diagnostics.Stopwatch]::StartNew()
for ($i = 0; $i -lt $Seconds; $i++) {
    Start-Sleep -Milliseconds (1000 - ($clock.ElapsedMilliseconds % 1000))
    $now = $clock.Elapsed.TotalSeconds
    $cpu = (Get-CimInstance Win32_PerfFormattedData_PerfOS_Processor -Filter "Name='_Total'").PercentProcessorTime
    # WMI 클래스 이름은 윈도우 언어와 상관없이 같아서 성능 카운터 대신 쓴다
    $gpu = (Get-CimInstance Win32_PerfFormattedData_GPUPerformanceCounters_GPUEngine -ErrorAction SilentlyContinue |
            Where-Object Name -like '*engtype_3D' | Measure-Object UtilizationPercentage -Sum).Sum
    $cells = @([math]::Round($now, 1), $cpu, $gpu)
    foreach ($name in $watch) {
        $procs = @(Get-Process -Name $name -ErrorAction SilentlyContinue)
        if ($procs.Count -eq 0) { $cells += '', ''; $previous.Remove($name); continue }
        $total = 0.0
        foreach ($p in $procs) { $total += $p.TotalProcessorTime.TotalSeconds }  # 5.1의 Measure-Object는 계산식을 받지 못한다
        $mem = [math]::Round((($procs | Measure-Object WorkingSet64 -Sum).Sum) / 1MB, 1)
        $usage = ''
        if ($previous.ContainsKey($name)) {
            $usage = [math]::Round(($total - $previous[$name].cpu) / ($now - $previous[$name].time) / $cores * 100, 2)
        }
        $previous[$name] = @{ cpu = $total; time = $now }
        $cells += $usage, $mem
    }
    $rows.Add(($cells -join ','))
}
$rows | Set-Content -Encoding UTF8 (Join-Path $out 'samples.csv')

if ($pm) { $pm.WaitForExit(15000) | Out-Null }
$spikeLog = Join-Path $here 'spike.log'
if (Test-Path $spikeLog) {
    # spike.exe가 실행 중이면 로그를 쓰고 있어서 Copy-Item이 실패하므로, 쓰기를 허용한 채로 읽는다
    try {
        $source = [IO.File]::Open($spikeLog, 'Open', 'Read', 'ReadWrite')
        try {
            $target = [IO.File]::Create((Join-Path $out 'spike.log'))
            try { $source.CopyTo($target) } finally { $target.Dispose() }
        } finally { $source.Dispose() }
    } catch {
        Write-Host "  spike.log 복사 실패: $($_.Exception.Message) (나중에 spike를 끄고 직접 복사하세요)"
    }
}

Write-Host "측정 끝. 송출컴으로 올립니다..."
foreach ($file in Get-ChildItem $out -File) {
    $name = [uri]::EscapeDataString("$Label-$stamp-$($file.Name)")
    try {
        Invoke-WebRequest -UseBasicParsing -Method Post -InFile $file.FullName -Uri "$Server/upload?name=$name" | Out-Null
        Write-Host "  올림: $($file.Name)"
    } catch {
        Write-Host "  실패: $($file.Name) - $($_.Exception.Message)  (파일은 $out 에 남아 있습니다)"
    }
}
Write-Host "완료. 이 창은 닫아도 됩니다."
