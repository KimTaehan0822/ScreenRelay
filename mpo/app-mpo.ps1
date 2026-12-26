# 크롬 계열 브라우저와 일렉트론 앱이 영상 MPO(하드웨어 오버레이)를 쓰지 않게 시작 옵션을 붙이거나 뗀다.
# 윈도우 MPO 설정은 건드리지 않는다. 바꾸는 곳: 바로가기, 윈도우 시작 시 자동 실행, 링크 열기 명령, WebView2 환경 변수.
param(
    [ValidateSet('Apply', 'Revert')][string]$Mode = 'Apply',
    [switch]$DryRun,   # 바꾸지 않고 무엇을 바꿀지만 보여 준다
    [switch]$SelfTest  # 문자열 처리만 시험하고 끝낸다
)
$ErrorActionPreference = 'Stop'
# 밑줄이 맞다. 크롬은 하이픈으로 쓴 이름을 모르는 옵션으로 보고 무시한다 (크롬 160 chrome://gpu 로 확인)
$FlagList = @('--disable_direct_composition_video_overlays', '--disable_direct_composition_sw_video_overlays')
$OldFlagList = @('--disable-direct-composition-video-overlays', '--disable-direct-composition-sw-video-overlays')  # 예전 키트가 붙인 효과 없는 옵션
$Flags = $FlagList -join ' '
$Add = $Mode -eq 'Apply'

# 대상 실행 파일 (소문자). 오페라는 launcher.exe로 켜지므로 경로로 따로 가린다
$Targets = @(
    'chrome.exe', 'msedge.exe', 'whale.exe', 'brave.exe', 'opera.exe',
    'discord.exe', 'spotify.exe', 'code.exe', 'slack.exe', 'teams.exe',
    'streamlabs obs.exe', 'notion.exe', 'obsidian.exe', 'figma.exe', 'claude.exe', 'chatgpt.exe'
)
function Test-Target([string]$exePath) {
    $leaf = [IO.Path]::GetFileName($exePath).ToLower()
    ($Targets -contains $leaf) -or ($leaf -eq 'launcher.exe' -and $exePath -match '\\Opera')
}

function Remove-List([string]$a, $list) {
    foreach ($f in $list) { $a = $a -replace ('\s*' + [regex]::Escape($f)), '' }
    $a.Trim()
}
function Add-Flags([string]$a) {
    $a = Remove-List $a $OldFlagList
    foreach ($f in $FlagList) { if (-not $a.Contains($f)) { $a = ($a + ' ' + $f).Trim() } }
    $a
}
function Remove-Flags([string]$a) { Remove-List $a ($FlagList + $OldFlagList) }

# 실행 인자에 옵션을 붙이거나 뗀다. 대상이 아니면 $null
function Edit-Arguments([string]$exePath, [string]$a) {
    $a = [string]$a
    if ($a -match '--processStart\s+"?([^"\s]+)"?') {
        # 디스코드·슬랙·옛 팀즈: 업데이트 프로그램이 실제 앱을 켜므로 앱에 넘길 인자(--process-start-args) 안에 넣는다
        if (-not ((Test-Target $Matches[1]) -or (Test-Target $exePath))) { return $null }
        $pattern = '(--process-start-args\s+")([^"]*)(")'
        if ($a -match $pattern) {
            $inner = if ($Add) { Add-Flags $Matches[2] } else { Remove-Flags $Matches[2] }
            if (-not $Add -and $inner -eq '') { return ($a -replace ('\s*' + $pattern), '').Trim() }
            return ($a -replace $pattern, ('${1}' + $inner.Replace('$', '$$') + '${3}'))
        }
        if ($Add) { return "$a --process-start-args `"$Flags`"".Trim() }
        return $a
    }
    if (-not (Test-Target $exePath)) { return $null }
    if ($Add) { Add-Flags $a } else { Remove-Flags $a }
}

# 레지스트리의 명령줄을 실행 파일과 인자로 나눈다
function Split-Command([string]$cmd) {
    if ($cmd -match '^\s*"([^"]+)"\s*(.*)$') { return @($Matches[1], $Matches[2], $true) }
    if ($cmd -match '^\s*(.+?\.exe)\s*(.*)$') { return @($Matches[1], $Matches[2], $false) }
    $null
}
function Join-Command($exe, [string]$a, $quoted) {
    $head = if ($quoted) { "`"$exe`"" } else { $exe }
    "$head $a".Trim()
}

# 링크 열기 명령: --single-argument %1 은 맨 끝에 있어야 해서 그 앞에 넣는다
function Add-FlagsBeforeUrl([string]$a) {
    $a = Remove-List $a $OldFlagList
    if ($a.Contains($FlagList[0])) { return $a }
    if ($a -match '--single-argument') { return ($a -replace '--single-argument', "$Flags --single-argument") }
    if ($a -match '"?%1"?') { return ($a -replace '("?%1"?)', "$Flags `$1") }
    "$a $Flags".Trim()
}

if ($SelfTest) {
    $script:Add = $true
    $cases = @(
        @('C:\x\chrome.exe', '--profile-directory="Default"'),
        @('C:\x\Discord\Update.exe', '--processStart Discord.exe'),
        @('C:\x\Discord\Discord.exe', '--processStart Discord.exe --process-start-args "--start-inactive"'),
        @('C:\x\Spotify.exe', '--autostart --minimized'),
        @('C:\x\Opera\launcher.exe', ''),
        @('C:\x\KakaoTalk.exe', '-bystartup')
    )
    $ok = $true
    foreach ($c in $cases) {
        $script:Add = $true; $added = Edit-Arguments $c[0] $c[1]
        if ($null -eq $added) { Write-Host "대상 아님: $($c[0])"; continue }
        $twice = Edit-Arguments $c[0] $added
        $script:Add = $false; $back = Edit-Arguments $c[0] $added
        $pass = ($back -eq $c[1]) -and ($twice -eq $added) -and $added.Contains($FlagList[0])
        if (-not $pass) { $ok = $false }
        Write-Host "$(if ($pass) {'통과'} else {'실패'}): [$($c[1])] -> [$added] -> [$back]"
    }
    $u = Add-FlagsBeforeUrl '--single-argument %1'
    $uPass = $u -eq "$Flags --single-argument %1" -and (Add-FlagsBeforeUrl $u) -eq $u
    if (-not $uPass) { $ok = $false }
    Write-Host "$(if ($uPass) {'통과'} else {'실패'}): 링크 열기 [$u]"
    # 예전 키트의 하이픈 옵션이 새 옵션으로 바뀌고, 되돌리면 둘 다 없어지는지
    $old = $OldFlagList -join ' '
    foreach ($c in @(
        @('C:\x\chrome.exe', "--profile-directory=Default $old", "--profile-directory=Default $Flags", '--profile-directory=Default'),
        @('C:\x\Discord\Update.exe', "--processStart Discord.exe --process-start-args `"$old`"", "--processStart Discord.exe --process-start-args `"$Flags`"", '--processStart Discord.exe')
    )) {
        $script:Add = $true; $new = Edit-Arguments $c[0] $c[1]
        $script:Add = $false; $back = Edit-Arguments $c[0] $c[1]
        $pass = $new -eq $c[2] -and $back -eq $c[3]
        if (-not $pass) { $ok = $false }
        Write-Host "$(if ($pass) {'통과'} else {'실패'}): 옛 옵션 교체 [$new] / 되돌리기 [$back]"
    }
    $uOld = Add-FlagsBeforeUrl "$old --single-argument %1"
    $uOldPass = $uOld -eq "$Flags --single-argument %1"
    if (-not $uOldPass) { $ok = $false }
    Write-Host "$(if ($uOldPass) {'통과'} else {'실패'}): 링크 열기 옛 옵션 교체 [$uOld]"
    if (-not $ok) { exit 1 }
    exit 0
}

$prefix = if ($DryRun) { '[미리보기] ' } else { '' }
$changed = 0
function Report([string]$what) { Write-Host "$prefix$what"; $script:changed++ }

# 1. 바로가기 (작업 표시줄 고정, 시작 메뉴, 시작프로그램 폴더, 바탕화면)
Write-Host '스크립트 버전: 2026-12-27 (옵션 이름을 밑줄로 고침)'
Write-Host '== 바로가기'
$shell = New-Object -ComObject WScript.Shell
$dirs = @(
    "$env:APPDATA\Microsoft\Internet Explorer\Quick Launch",
    "$env:APPDATA\Microsoft\Windows\Start Menu\Programs",
    "$env:ProgramData\Microsoft\Windows\Start Menu\Programs",
    [Environment]::GetFolderPath('Desktop'),
    "$env:PUBLIC\Desktop"
) | Where-Object { Test-Path $_ }
foreach ($file in Get-ChildItem $dirs -Filter *.lnk -Recurse -Force -ErrorAction SilentlyContinue) {
    try { $lnk = $shell.CreateShortcut($file.FullName) } catch { continue }
    if (-not $lnk.TargetPath) { continue }
    $new = Edit-Arguments $lnk.TargetPath $lnk.Arguments
    if ($null -eq $new -or $new -eq $lnk.Arguments) { continue }
    if (-not $DryRun) {
        try { $lnk.Arguments = $new; $lnk.Save() }
        catch { Write-Host "  실패: $($file.FullName) ($($_.Exception.Message))" -ForegroundColor Red; continue }
    }
    Report $file.FullName
}

# 2. 윈도우 시작 시 자동 실행 (값의 종류를 그대로 지키려고 .NET으로 읽고 쓴다)
Write-Host '== 윈도우 시작 시 자동 실행'
$runKeys = @(
    @([Microsoft.Win32.Registry]::CurrentUser, 'Software\Microsoft\Windows\CurrentVersion\Run'),
    @([Microsoft.Win32.Registry]::LocalMachine, 'Software\Microsoft\Windows\CurrentVersion\Run'),
    @([Microsoft.Win32.Registry]::LocalMachine, 'Software\WOW6432Node\Microsoft\Windows\CurrentVersion\Run')
)
foreach ($rk in $runKeys) {
    $key = $rk[0].OpenSubKey($rk[1], -not $DryRun)
    if (-not $key) { continue }
    foreach ($name in $key.GetValueNames()) {
        $kind = $key.GetValueKind($name)
        if ($kind -ne 'String' -and $kind -ne 'ExpandString') { continue }
        $cmd = [string]$key.GetValue($name, '', 'DoNotExpandEnvironmentNames')
        $parts = Split-Command $cmd
        if (-not $parts) { continue }
        $new = Edit-Arguments $parts[0] $parts[1]
        if ($null -eq $new -or $new -eq $parts[1]) { continue }
        if (-not $DryRun) { $key.SetValue($name, (Join-Command $parts[0] $new $parts[2]), $kind) }
        Report "$($rk[0].Name)\$($rk[1]) : $name"
    }
    $key.Close()
}

# 3. 다른 프로그램에서 링크를 열 때 브라우저를 켜는 명령 (사용자 쪽 레지스트리에 덮어쓴다)
Write-Host '== 링크 열기 명령'
$progIds = foreach ($root in 'HKLM:\SOFTWARE\Clients\StartMenuInternet', 'HKCU:\SOFTWARE\Clients\StartMenuInternet') {
    Get-ChildItem $root -ErrorAction SilentlyContinue | ForEach-Object {
        $assoc = Get-ItemProperty "$($_.PSPath)\Capabilities\URLAssociations" -ErrorAction SilentlyContinue
        if ($assoc) { $assoc.http; $assoc.https }
    }
}
foreach ($progId in $progIds | Where-Object { $_ } | Sort-Object -Unique) {
    $userKey = "HKCU:\Software\Classes\$progId\shell\open\command"
    $userExists = Test-Path $userKey
    $userCmd = if ($userExists) { (Get-ItemProperty $userKey).'(default)' } else { $null }
    if ($Add) {
        $cmd = if ($userCmd) { $userCmd } else { (Get-ItemProperty "Registry::HKEY_LOCAL_MACHINE\Software\Classes\$progId\shell\open\command" -ErrorAction SilentlyContinue).'(default)' }
        $parts = if ($cmd) { Split-Command $cmd } else { $null }
        if (-not $parts -or -not (Test-Target $parts[0])) { continue }
        $newArgs = Add-FlagsBeforeUrl $parts[1]
        if ($newArgs -eq $parts[1]) { continue }
        if (-not $DryRun) {
            if (-not $userExists) { New-Item $userKey -Force | Out-Null }  # 이미 있는 키에 쓰면 되돌리기 표시가 지워진다
            Set-ItemProperty $userKey -Name '(default)' -Value (Join-Command $parts[0] $newArgs $parts[2])
            if (-not $userExists) { Set-ItemProperty $userKey -Name ScreenRelayCreated -Value 1 -Type DWord }
        }
        Report $progId
    } elseif ($userExists) {
        if ((Get-ItemProperty $userKey).ScreenRelayCreated -eq 1) {
            if (-not $DryRun) { Remove-Item $userKey -Force }
            Report "$progId (이 스크립트가 만든 값 지움)"
        } elseif ($userCmd -and (Remove-Flags $userCmd) -ne $userCmd) {
            if (-not $DryRun) { Set-ItemProperty $userKey -Name '(default)' -Value (Remove-Flags $userCmd) }
            Report $progId
        }
    }
}

# 4. WebView2를 쓰는 앱 (새 팀즈, 새 아웃룩 등): 사용자 환경 변수 하나로 전부 적용된다
Write-Host '== WebView2 앱 (새 팀즈 등)'
$envName = 'WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS'
$envValue = [string][Environment]::GetEnvironmentVariable($envName, 'User')
$envNew = if ($Add) { Add-Flags $envValue } else { Remove-Flags $envValue }
if ($envNew -ne $envValue) {
    if (-not $DryRun) { [Environment]::SetEnvironmentVariable($envName, $(if ($envNew) { $envNew } else { $null }), 'User') }
    Report "환경 변수 $envName"
}

# 5. 스토어에서 설치한 앱은 실행 인자를 바꿀 수 없다
$store = Get-AppxPackage -ErrorAction SilentlyContinue | Where-Object { $_.Name -match 'Spotify|Slack|Discord|Notion|Claude|ChatGPT|OpenAI|Figma|Obsidian|Brave|Opera' }
foreach ($p in $store) { Write-Host "참고: 스토어 버전이라 바꿀 수 없음 - $($p.Name)" -ForegroundColor Yellow }

Write-Host ''
Write-Host "${prefix}바뀐 곳: $changed 개"
if (-not $DryRun) {
    $running = Get-Process -ErrorAction SilentlyContinue | Where-Object { $_.Path -and (Test-Target $_.Path) } |
        ForEach-Object { $_.ProcessName } | Sort-Object -Unique
    if ($running) {
        Write-Host "켜져 있는 프로그램은 트레이까지 완전히 종료한 뒤 다시 켜야 적용됩니다: $($running -join ', ')" -ForegroundColor Yellow
    }
    Write-Host 'WebView2 앱(새 팀즈 등)은 로그아웃 후 다시 로그인하면 확실히 적용됩니다.'
}
