# 게임컴 측정: 게임 FPS(PresentMon), CPU·GPU·메모리, ScreenRelay 기록을 모아 한 폴더에 담는다.
# 실행: measure.bat 더블클릭, 또는 powershell -ExecutionPolicy Bypass -File measure.ps1 -Label relay -Game ow2
param(
    [string]$Label = '',
    [int]$Seconds = 0,  # 0이면 Ctrl+Shift+F12를 누를 때까지 잰다
    [string]$Game = '',
    [switch]$NoAdmin,  # 송출컴에서 스크립트만 시험할 때 쓴다
    [switch]$Auto      # measure-relay.bat: 메뉴와 게임 이름 묻기 없이 ScreenRelay를 바로 잰다
)
$ErrorActionPreference = 'Stop'
$here = $PSScriptRoot

# PresentMon이 없으면 게임·출력 프레임을 못 재서 측정이 반쪽이 된다. 조용히 진행하지 말고 처음에 멈춘다
if (-not (Get-ChildItem $here -Filter 'PresentMon*.exe' | Select-Object -First 1)) {
    Write-Host ""
    Write-Host "PresentMon이 이 폴더에 없어서 측정을 시작하지 않습니다." -ForegroundColor Red
    Write-Host "측정 키트 폴더(ScreenRelay-measure)를 통째로 옮겨서, 그 안의 measure-relay.bat을 실행하세요."
    Write-Host "이 폴더: $here"
    Read-Host "Enter를 누르면 닫습니다"
    exit 1
}

if ($Auto -and -not $Label) {
    # GPU 우선순위를 켜고 끈 측정을 폴더 이름만 보고 구분할 수 있게 설정 파일에서 읽어 붙인다
    $gpu = '0'
    $config = Join-Path $env:APPDATA 'ScreenRelay\config.ini'
    if (Test-Path $config) {
        $line = Select-String -Path $config -Pattern '^gpupriority=(\d)' | Select-Object -First 1
        if ($line) { $gpu = $line.Matches[0].Groups[1].Value }
    }
    # 실행 중인 ScreenRelay의 버전도 붙여서, 버전을 바꿔 가며 잰 결과를 폴더 이름으로 구분한다
    $ver = 'unknown'
    $proc = Get-Process ScreenRelay -ErrorAction SilentlyContinue | Select-Object -First 1
    if ($proc -and $proc.Path) { $ver = (Get-Item $proc.Path).VersionInfo.FileVersion }
    $Label = "relay-v$ver-gpu$gpu"
}

if (-not $Label) {
    # 배치 파일은 한국어를 깨뜨리므로 메뉴는 여기서 보여 준다
    Write-Host "측정할 구성을 고르세요"
    Write-Host "  1 = OBS 프로젝터"
    Write-Host "  2 = 시험 프로그램 WGC"
    Write-Host "  3 = 시험 프로그램 DDA"
    Write-Host "  4 = ScreenRelay"
    $Label = @{ '1' = 'obs'; '2' = 'wgc'; '3' = 'dda'; '4' = 'relay' }[(Read-Host "번호를 입력하고 Enter").Trim()]
    if (-not $Label) { Write-Host "1, 2, 3, 4 중 하나를 입력하세요."; Read-Host "Enter를 누르면 종료합니다"; exit 1 }
    $Game = (Read-Host "테스트할 게임 이름 (영어나 숫자, 없으면 Enter)").Trim()
}

$isAdmin = ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
if (-not $isAdmin -and -not $NoAdmin) {
    # PresentMon이 다른 프로그램의 프레임을 보려면 관리자 권한이 필요하다
    Start-Process powershell -Verb RunAs -ArgumentList "-NoExit -ExecutionPolicy Bypass -File `"$PSCommandPath`" -Label $Label -Seconds $Seconds -Game `"$Game`""
    exit
}

$stamp = Get-Date -Format 'yyyyMMdd-HHmmss'
$safeGame = $Game -replace '[^\w-]', ''
$tag = if ($safeGame) { "$Label-$safeGame" } else { $Label }
$out = Join-Path $here "measure-$tag-$stamp"
New-Item -ItemType Directory $out | Out-Null
# 게임이 포커스를 잃으면 FPS를 낮추는 경우가 있어 게임 창으로 돌아갈 시간을 준다
for ($left = 10; $left -gt 0; $left--) { Write-Host "$left 초 뒤 측정 시작. 지금 게임 화면으로 돌아가 게임을 진행하세요."; Start-Sleep 1 }
if ($Seconds -gt 0) { Write-Host "[$tag] $Seconds 초 동안 측정합니다." }
else { Write-Host "[$tag] 측정 중입니다. 끝내려면 게임 안에서 Ctrl+Shift+F12를 누르세요. (이 창에서는 Enter)" }

$presentMon = Get-ChildItem $here -Filter 'PresentMon*.exe' | Select-Object -First 1
$pm = $null
if ($presentMon) {
    $pmArgs = "--output_file `"$out\presentmon.csv`" --v1_metrics --session_name ScreenRelayMeasure --stop_existing_session --no_console_stats"
    $pm = Start-Process $presentMon.FullName -ArgumentList $pmArgs -WindowStyle Hidden -PassThru
} else {
    Write-Host "PresentMon*.exe가 이 폴더에 없어 게임 FPS는 재지 않습니다."
}

Add-Type -Namespace Win32 -Name Keys -MemberDefinition '[DllImport("user32.dll")] public static extern short GetAsyncKeyState(int key);'
# 게임이 전체 화면이어도 눌림을 알 수 있게 키보드 상태를 직접 본다 (Ctrl=0x11, Shift=0x10, F12=0x7B)
function Test-StopKey {
    $held = { param($k) ([Win32.Keys]::GetAsyncKeyState($k) -band 0x8000) -ne 0 }
    if ((& $held 0x11) -and (& $held 0x10) -and (& $held 0x7B)) { return $true }
    try { if ([Console]::KeyAvailable -and [Console]::ReadKey($true).Key -eq 'Enter') { return $true } } catch {}
    return $false
}

$cores = [Environment]::ProcessorCount
$watch = 'obs64', 'spike', 'ScreenRelay'
$previous = @{}
$rows = New-Object System.Collections.Generic.List[string]
$rows.Add('time,cpu_total,gpu_3d,obs_cpu,obs_mem_mb,spike_cpu,spike_mem_mb,relay_cpu,relay_mem_mb')
$clock = [Diagnostics.Stopwatch]::StartNew()
$stop = $false
for ($i = 0; -not $stop -and ($Seconds -le 0 -or $i -lt $Seconds); $i++) {
    # 1초마다 기록하고, 그 사이에는 0.05초마다 종료 키를 본다
    $next = ($i + 1) * 1000
    while ($clock.ElapsedMilliseconds -lt $next) {
        if (Test-StopKey) { $stop = $true; break }
        Start-Sleep -Milliseconds 50
    }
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
[console]::beep(880, 200)
Write-Host "측정을 끝내는 중입니다... ($([math]::Round($clock.Elapsed.TotalSeconds))초 측정)"

if ($pm) {
    # 세션을 멈추면 PresentMon이 남은 기록을 파일에 쓰고 스스로 끝난다
    Start-Process $presentMon.FullName -ArgumentList '--session_name ScreenRelayMeasure --terminate_existing_session' -WindowStyle Hidden -Wait
    if (-not $pm.WaitForExit(15000)) { $pm.Kill() }
}

# 게임 이름을 묻지 않았으면, 프레임을 가장 많이 낸 프로그램을 게임으로 보고 폴더 이름에 붙인다
$csv = Join-Path $out 'presentmon.csv'
if (-not $safeGame -and (Test-Path $csv)) {
    $skip = 'dwm', 'obs64', 'spike', 'screenrelay', 'presentmon', 'wallpaper', 'discord'  # 배경 화면·메신저도 프레임을 많이 낸다
    $top = Import-Csv $csv | Group-Object Application | Sort-Object Count -Descending |
           Where-Object { $name = [IO.Path]::GetFileNameWithoutExtension($_.Name).ToLower(); $name -and -not ($skip | Where-Object { $name.StartsWith($_) }) } |
           Select-Object -First 1
    if ($top) {
        $detected = [IO.Path]::GetFileNameWithoutExtension($top.Name) -replace '[^\w-]', ''
        $renamed = Join-Path $here "measure-$Label-$detected-$stamp"
        Rename-Item $out $renamed
        $out = $renamed
    }
}

# 프로그램이 실행 중이면 로그를 쓰고 있어서 Copy-Item이 실패하므로, 쓰기를 허용한 채로 읽는다
function Copy-SharedLog($path, $name) {
    if (-not (Test-Path $path)) { return }
    try {
        $source = [IO.File]::Open($path, 'Open', 'Read', 'ReadWrite')
        try {
            $target = [IO.File]::Create((Join-Path $out $name))
            try { $source.CopyTo($target) } finally { $target.Dispose() }
        } finally { $source.Dispose() }
    } catch {
        Write-Host "  $name 복사 실패: $($_.Exception.Message) (나중에 직접 복사하세요)"
    }
}
Copy-SharedLog (Join-Path $here 'spike.log') 'spike.log'
Copy-SharedLog (Join-Path $env:APPDATA 'ScreenRelay\stats.log') 'stats.log'

Write-Host "측정 끝. 결과 폴더: $out"
Write-Host "이 폴더를 통째로 송출컴의 hdr-share\uploads 로 옮겨 주세요."
explorer.exe "/select,$out"
Write-Host "완료. 이 창은 닫아도 됩니다."
