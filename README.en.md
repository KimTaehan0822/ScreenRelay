# ScreenRelay

[한국어](README.md) | **English** | [日本語](README.ja.md)

ScreenRelay is a Windows screen mirroring program that sends your game monitor's picture to the display that feeds your capture card. It is made for two-PC streaming setups as a replacement for the OBS projector. It is a small standalone program, lighter than OBS, and built to keep the output smooth.

With Windows HDR on, the "Duplicate" display mode is not available, so the usual workaround is "Extend" mode plus an OBS projector. ScreenRelay does that job instead. HDR pictures are converted to SDR the same way as OBS's **Force SDR** option.

## Download

Get `ScreenRelay-v<version>.zip` from the [latest release](https://github.com/KimTaehan0822/ScreenRelay/releases/latest) page and unzip it. This document and the PDF manuals describe **v1.0.2**. The zip contains:

- `ScreenRelay.exe`: the program (no installation needed)
- `MPO` folder: a registry file that turns MPO back on, batch files that stop browsers and apps from freezing, and `MPO 설명서.txt` (Korean guide). See the MPO items in "Good to know" below.
- PDF manuals, one per language
  - `ScreenRelay 사용설명서.pdf`: Korean
  - `ScreenRelay Manual (English).pdf`: English
  - `ScreenRelay 取扱説明書 (日本語).pdf`: Japanese
- `LICENSE.txt`: the license of this program (MIT)
- `THIRD-PARTY-NOTICES.txt`: notices for the open-source code it uses

## Requirements

- **Windows 11.** 24H2 or later is recommended. On older Windows, capture may be limited to about 60 frames per second even at 120Hz output. Windows 10 has not been tested.
- **"Extend" display mode.** The game monitor and the capture card display must both be active.
- **One graphics card.** The game monitor and the capture card display must be connected to the same graphics card.

## The program's screens are in Korean

The settings window and the tray menu are in Korean only for now. Use this table to find each item.

| On screen | Meaning |
|---|---|
| ScreenRelay 설정 | ScreenRelay settings (window title) |
| 캡처할 게임 모니터 | Game monitor to capture |
| 내보낼 캡처보드 쪽 디스플레이 | Capture card display to send to |
| 출력 주사율 | Output refresh rate |
| HDR 출력 밝기 | HDR output brightness |
| 하이라이트 부드럽게 (톤 매핑) | Soften highlights (tone mapping) |
| 기준 흰색 ○니트 | Reference white ○ nits |
| GPU 우선순위 최고 (실험적) | Highest GPU priority (experimental) |
| Windows 시작 시 자동 실행 | Start with Windows |
| 적용 / 닫기 | Apply / Close |
| 유지 / 되돌리기 | Keep / Revert |
| 설정 열기 / 종료 | Open settings / Exit (tray menu) |
| 새 버전 ○ 받기 | Get new version ○ |
| MPO: 켜짐 / 꺼짐 / 알 수 없음 | MPO: on / off / unknown |
| 겹칠 수 있는 화면 수: 게임 모니터 ○, 캡처보드 쪽 ○ | Planes it can overlay: game monitor ○, capture card display ○ |
| 레지스트리: MPO 끄기 있음 / 없음, 최소 프레임 ○ | Registry: MPO-off value present / absent, minimum frame rate ○ |
| MPO가 뭔가요? (설명 보기) / MPO 설명 접기 | What is MPO? (show explanation) / Hide MPO explanation |
| 캡처 / 출력 / 연결됨 / 연결 끊김 | Capture / Output / Connected / Disconnected (tooltip) |

## How to use

1. Put `ScreenRelay.exe` in any folder and run it. Administrator rights are not needed.
2. On the first run the **ScreenRelay 설정** (settings) window opens. Choose the following and press **적용** (Apply).
   - **캡처할 게임 모니터** (game monitor to capture)
   - **내보낼 캡처보드 쪽 디스플레이** (capture card display)
   - **출력 주사율** (output refresh rate): 60Hz or 120Hz. A rate the capture card display can't use at its current resolution is greyed out.
   - **HDR 출력 밝기** (HDR output brightness): only available when HDR is on for the game monitor. See "Good to know" below.
   - **하이라이트 부드럽게 (톤 매핑)** (soften highlights)
   - **GPU 우선순위 최고 (실험적)** (highest GPU priority, experimental): off by default. See "Good to know" below.
   - **Windows 시작 시 자동 실행** (start with Windows)
3. If the refresh rate changes, press **유지** (Keep) within 15 seconds. Otherwise the previous rate comes back. This protects you if the capture card display goes blank.
4. From then on, ScreenRelay starts when you sign in to Windows and sends the picture with the saved settings. The settings window does not open again.

To change settings, left-click a ScreenRelay tray icon, or right-click it and choose **설정 열기** (Open settings). Running `ScreenRelay.exe` again while it is already running also opens the settings window.

## Tray FPS icons

Two number icons appear at the right end of the taskbar.

| Icon | Meaning |
|---|---|
| White number on a colored background | Captures per second |
| Colored number on a dark background | Frames sent per second |

Green means at least 95% of the target refresh rate, orange means less, and red `--` means ScreenRelay is waiting for a display. Hover over an icon to see the details.

Only new frames drawn by the game are counted as captures. If the game draws 90 frames per second, a capture count near 90 is normal.

Windows 11 puts new icons in the hidden area (^). To keep them visible, turn on both `ScreenRelay` entries in **Settings → Personalization → Taskbar → Other system tray icons**.

## Good to know

- **HDR conversion:** When HDR is on for the game monitor, ScreenRelay uses **SDR content brightness** in Windows **Settings → System → Display → HDR** as the white level when converting to SDR, the same way as OBS's Force SDR. SDR content such as the desktop, browsers, and regular games looks the same whatever this value is. Only HDR games and HDR video get brighter or darker with it. Changes apply within one second.
  - **HDR 출력 밝기 (HDR output brightness, settings window):** changes only the output brightness and leaves your own monitor alone. It goes from 50% to 200%, and 100% follows the Windows value. The nits in parentheses are the HDR level that becomes white in the output, for example `100% (기준 흰색 480니트)` means 480 nits. Match it to the game's reference white (paper white). Changes apply and save immediately.
  - **하이라이트 부드럽게 (톤 매핑) (soften highlights, settings window):** when checked, areas brighter than the reference white are compressed smoothly instead of clipped, so fewer parts blow out. White in normal content gets slightly darker. Off by default.
  - **If an HDR game looks too dark or blown out in the output:** set the game's reference white (paper white, UI brightness, and so on) close to the SDR content brightness value. A lower reference white makes the output dark, and a higher one blows out bright areas.
  - **Areas brighter than SDR white:** the sun, explosions, and bright skies are clipped to white.
  - **Auto HDR and RTX Video HDR:** Windows Auto HDR or NVIDIA RTX Video HDR turns regular games and video into HDR, so their bright areas can be blown out too.
- **Capture card display:** ScreenRelay covers this display with a full-screen window, so don't keep other windows there. It's best to keep HDR off on the capture card display.
- **Automatic recovery:** ScreenRelay reconnects by itself after sleep, screen lock, resolution changes, a disconnected capture card, or a graphics driver restart.
- **RivaTuner (RTSS):** The RivaTuner FPS overlay does not attach to ScreenRelay's output. It may still attach if you turn on `ForceHooking` in RivaTuner yourself.
- **GPU 우선순위 최고 (실험적) (highest GPU priority, experimental):** when checked, the graphics card handles ScreenRelay's output work first. A warning dialog appears when you turn it on. In testing it actually made performance worse. It may help only when the graphics card is at 100%, so turn it off if stutter increases. It applies and saves immediately.
- **MPO status (bottom of the settings window):** shows whether Windows MPO (multiplane overlay) is actually on right now, plus its registry values. MPO is on when a monitor's "겹칠 수 있는 화면 수" (number of planes it can overlay) is 2 or more. If you turned MPO off in the registry but haven't restarted yet, it says "재부팅해야 꺼집니다" (restart needed). Click **MPO가 뭔가요? (설명 보기)** to expand an explanation.
- **When MPO is off:** with MPO off, the output goes through Windows composition and some frames can be dropped. If you turned MPO off because Chrome or YouTube froze, we recommend the `MPO` folder in the zip. Its guide, `MPO\MPO 설명서.txt`, is in Korean, and so is the batch files' output. Edit the registry with care.
  1. Run `MPO_켜기.reg` to turn MPO back on, then restart.
  2. If freezes come back, run `앱_MPO옵션_적용.bat`. It adds a startup option so that only browsers and apps such as Chrome, Edge, and Discord stop using MPO for video. `앱_MPO옵션_되돌리기.bat` undoes it. To check it, open `chrome://gpu` and look for `Supports overlays`: `false` means it is applied. Up to v1.0.1 the option name was wrong and had no effect, so run the file again if you already used it. It has no effect on Discord Phoenix (the new client).
  
  Setting only the MPO minimum frame rate (`OverlayMinFPS` = 0) did not stop the freezes in testing, so we don't recommend it.
- **When the graphics card is at 100%:** If a game uses the whole graphics card, the output can stutter now and then. Lowering the game's FPS limit or graphics settings a little helps.
- **New-version notice:** once a day ScreenRelay checks GitHub for a new release. When there is one, "새 버전 ○ 받기" (get new version) appears at the top of the tray menu, in the icon tooltip, and in the settings window; it opens the release page. Nothing pops up over the game. Without internet, mirroring is not affected.
- **Settings and logs:** They are in `%APPDATA%\ScreenRelay`. `config.ini` holds the settings, and `stats.log` records capture and output speed every minute. `stats.log` is deleted on the next start once it is larger than 1MB.

## Uninstall

1. Right-click a tray icon and uncheck **Windows 시작 시 자동 실행** (Start with Windows).
2. Choose **종료** (Exit) in the same menu.
3. Delete `ScreenRelay.exe` and the `%APPDATA%\ScreenRelay` folder.

## Building from source

You need Visual Studio 2022 Build Tools (C++), the Windows SDK, and CMake.

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release
ctest --test-dir build -C Release
```

The result is `build\Release\ScreenRelay.exe`. The sources of the PDF manuals are in `docs/manual`.

## License

This program is released under the MIT License (see the `LICENSE` file). Licenses of the open-source code it uses are in `THIRD-PARTY-NOTICES.txt`.

OBS, NVIDIA, RivaTuner, and Windows are trademarks of their respective owners. ScreenRelay is an unofficial project and is not affiliated with them.
