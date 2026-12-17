# NaFlexDeck

English | [Русский](README.ru.md)

Touch deck on ESP32-S3, `NaCBORUIforLVGL`, and `NaWServer`. Controls OBS Studio recording, scenes, and audio directly over WebSocket. For PC actions, the .NET agent uploads a UI screen, handles button presses, and updates panel state; buttons can launch executables defined in the agent's local profile, while the demo profile logs pressed button captions.

## Building for ESP32-S3

Current target board: Waveshare ESP32-S3-Touch-LCD-7, 800×480 RGB, GT911 touch, 16 MiB flash, and 8 MiB Octal PSRAM. The Windows testbed uses the same 800×480 geometry; a different physical display requires its own board driver and pinout.

The build uses ESP-IDF 6.1.0, CMake 3.30.2, Ninja 1.12.1, and Espressif GCC 15.2.0+20251204. Your shared PlatformIO packages directory must provide `framework-espidf-v6.1` and `tool-ninja-1.12.1`. ESP-IDF Component Manager fetches pinned dependencies from `src/idf_component.yml` and `dependencies.lock`, including `NaWFstore`.

Run commands from the `NaFlexDeck` root. PlatformIO writes build outputs to `../local/builds/NaFlexDeck/firmware` and reads working sdkconfig from `../local/NaFlexDeck/sdkconfig.s3-lcd7-idf61`. Persistent local settings stay in `../local/NaFlexDeck`, and disposable builds/logs stay in `../local/builds/NaFlexDeck`. Embedded `src/ui/project.cbor` remains a versioned UI asset.

```powershell
pio run -e s3-lcd7-idf61
```

Once all seven components are downloaded into `managed_components`, offline rebuilds run with:

```powershell
$env:IDF_COMPONENT_MANAGER = '0'
pio run -e s3-lcd7-idf61
Remove-Item Env:IDF_COMPONENT_MANAGER
```

For incoming WebSocket sessions, set a unique `NAFLEXDECK_TOKEN` in `../local/NaFlexDeck/include/NaFlexDeckPrivate/wifi_secret.hpp` (copied from `src/wifi_secret.example.hpp` outside the repo). Without a token, the incoming agent server stays disabled while direct OBS control can still operate independently. `NaWFstore` reads stored NVS profiles from `nawfstore/cfg0,cfg1` (`NWF1` format) with priorities and automatic reconnect; on first boot without stored profiles, initial SSID/password may be set in the same private header (5-profile add limit; up to 8 legacy profiles preserved).

After acquiring an IPv4 address, the panel starts its WebSocket server and prints an address like `ws://192.0.2.20:8765/ws`. Use a trusted LAN because the Bearer token travels over unencrypted WebSocket.

The shared LCD7 `partitions.csv` defines two OTA slots, NVS `0x9000 / 0x6000` (24 KiB), and SPIFFS `project` `0xC00000 / 0x400000`. On shared hardware, verify chip, MAC, installed partition table, and active OTA slot first, flashing only the app binary into the coordinated slot; standard `pio run -t upload` writes system areas and is intended only for a dedicated board.

## Running on Windows

First fetch components with the ESP32-S3 build above so the native testbed and CBOR compiler share the exact pinned dependencies. Windows requires Visual Studio C++ tools with Windows SDK, CMake, Ninja, and .NET 11 (run from Developer PowerShell for Visual Studio at the `NaFlexDeck` root):

```powershell
npm ci --prefix managed_components/nacboruiforlvgl --ignore-scripts
node tools/encode-screen.mjs
New-Item -ItemType Directory -Force ../local/builds/NaFlexDeck/ui | Out-Null
node tools/encode-screen.mjs src/ui/demo.json ../local/builds/NaFlexDeck/ui/demo.cbor profiles/demo.json
cmake -S native -B ../local/builds/NaFlexDeck/native -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build ../local/builds/NaFlexDeck/native
..\local\builds\NaFlexDeck\native\naflexdeck_panel.exe ../local/builds/NaFlexDeck/ui/demo.cbor
```

In a second terminal, launch the .NET agent (passing `NAFLEXDECK_TOKEN` if set on the panel, or replacing loopback with the board address):

```powershell
dotnet run --project agent -c Release --artifacts-path ../local/builds/NaFlexDeck/dotnet -- ws://127.0.0.1:8765/ws ../local/builds/NaFlexDeck/ui/demo.cbor profiles/demo.json
```

Tap any button: the agent prints its label and the panel shows the status line response. To launch programs, copy the profile to `../local/NaFlexDeck/profiles`, add `executable` and optional `arguments` to a button, re-encode CBOR from that profile, and restart the agent. Edit `src/ui/project.json` to customize layouts. Build the WinForms editor via `dotnet build editor -c Release --artifacts-path ../local/builds/NaFlexDeck/dotnet`.

## Connecting the Panel to NaSeqMen

In the NaSeqMen web editor, open a graph containing the NaFlexDeck node, set the panel **WebSocket endpoint** to `ws://<board-IP>:8765/ws` (board IP is shown in the top bar), and click **Deploy**. In this firmware, the panel listens on TCP port `8765`, whereas the web editor port belongs to the PC and direct OBS connects to OBS WebSocket (default `4455`).

If Chats shows "No connection to NaSeqMen", verify TCP reachability from Windows (`Test-NetConnection <board-IP> -Port 8765`), full `/ws` path, expected device ID, and token configuration.

## Customizing UI & Settings

Open the gear tab to switch color schemes and toggle the direct OBS module; the tab also displays the `/manage` URL. Using the panel token on `/manage`, you can adjust audio display toggles and upload a runtime CBOR package (screens, bottom tabs, and palettes apply in RAM without reboot). Package format and build command are documented in [Architecture](docs/readme_architecture.md#runtime-project--http-settings).

On the Chats screen, a green left bar marks a ready unread reply, an amber question mark marks attention-needed items, working chats appear in the cyan header bar, and read items use neutral styling. Outline icons identify chat sources and keep meaning across all four themes. [Why these colors and shapes were chosen](docs/adr/ADR_20261211-2_ui_chat-status-colors.md)

## OBS Control from the Panel

The built-in project includes Console, Audio, Chats, Info, Fonts, and Settings. Console combines recording, scenes, and audio strips via direct `NaWServer` WSClient. On hardware, copy `src/obs_secret.example.hpp` to `../local/NaFlexDeck/include/NaFlexDeckPrivate/obs_secret.hpp` and set numeric LAN IPv4, port, and optional password (Wi-Fi profiles stay in `NaWFstore`, and incoming agent token is configured separately).

On the Windows testbed, set `NAFLEXDECK_OBS_ADDRESS`, optional `NAFLEXDECK_OBS_PORT` (default `4455`), and `NAFLEXDECK_OBS_PASSWORD`, then run `naflexdeck_panel.exe src/ui/project.cbor`. Hardware and Windows share one OBS controller and identical CBOR screens.

The Console tally shows `ON AIR` during confirmed streaming, `REC` while recording, and muted `READY`/`PAUSED`/`OFF` or `WAIT` (dropping to `OFF` on disconnect while clearing queued commands from the dropped session). The adjacent timer under `REC` tracks recording duration even while `ON AIR`. Four dedicated transport buttons handle Record/Pause/Resume/Stop (Stop requires a second tap within 4 s, configurable via `NAFLEXDECK_OBS_STOP_CONFIRMATION_MS`, `0` disables). Returned recording file paths appear in Info.

Transport keys form a 272×56 px capsule with rounded outer ends and separators (Record 80 px wide, others 64 px; Record in red; Stop pending second tap highlights orange inside the rounded edge without outer border). Scenes 1–9 appear directly in an adaptive grid with large numbers and titles (Program/Preview colored; Studio Mode transition button shows Preview name).

Console shows up to six inputs with audio evidence (declared audio source, enabled audio capture, or observed meter channels), while Audio retains the full selected inventory (coloring unconfirmed cameras grey with staging controls enabled). L/R meters use dBFS and gain uses dB; Console puts the numeric scale at the right edge while Audio centers it. Up to 64 scenes and 16 audio inputs are read; full names, file paths, and counters live in Info.

Configuration, threading, and commands are detailed in [docs/readme_obs.md](docs/readme_obs.md). A separate .NET-agent-driven OBS project lives in `src/ui/obs-agent.json`.

The main gain knob tracks finger input while the shadow slider shows OBS confirmation. Standalone `audio:meter` renders color zones, smooth decay, peak hold, and clipping with orientation and scale configured independently from fader/Mute; Audio offers seven display toggles. See [Audio Meter and Controls](docs/readme_audio_controls.md).

2026-11-23 v10 validation summary: Windows native UI — 330 PASS, 0 FAIL; core/loopback — 66 PASS, 0 FAIL; ESP-IDF 6.1 build clean; LCD7 verified four tabs, 3/5 inputs on Console/Audio, key/scale geometry, 0/+6/0 range, ×1/×2/×3/×1 bitmaps, live Start/Pause/Resume/double-Stop, scene selection, Mute, and fader convergence with baseline restore and intact flash/NVS/`project`. Detailed metrics and bounds live in [REVIEW_20261204_obs_hardware-validation](docs/reviews/REVIEW_20261204_obs_hardware-validation.md#verified-for-v10-model-2026-11-23).

## OBS Layout via .NET Agent

In OBS Studio, open Tools → WebSocket Server Settings and enable the server (`obs-websocket` 5.7.6 / RPC 1). Export `NAFLEXDECK_OBS_PASSWORD` in the agent terminal:

```powershell
New-Item -ItemType Directory -Force ../local/NaFlexDeck/profiles | Out-Null
New-Item -ItemType Directory -Force ../local/builds/NaFlexDeck/ui | Out-Null
Copy-Item profiles/obs.json ../local/NaFlexDeck/profiles/obs.json
node tools/encode-screen.mjs src/ui/obs-agent.json ../local/builds/NaFlexDeck/ui/obs.cbor ../local/NaFlexDeck/profiles/obs.json
dotnet run --project agent -c Release --artifacts-path ../local/builds/NaFlexDeck/dotnet -- ws://127.0.0.1:8765/ws ../local/builds/NaFlexDeck/ui/obs.cbor ../local/NaFlexDeck/profiles/obs.json
```

Update `scene` names in `../local/NaFlexDeck/profiles/obs.json` before encoding (leave `microphone` / `desktopAudio` empty for global Mic/Aux and Desktop Audio, or set manual mixer source names). Re-encode CBOR if `label` captions change. The slider sends linear OBS microphone gain (`100%` = `1.0` / `0 dB`), and Sync re-reads OBS gain.

Icons come from Tabler Icons at a pinned upstream commit (`src/ui/tabler`); rebuild generated icons with `python tools/build-icons.py` (CairoSVG + Pillow required).

Next milestones include per-key feedback states, multi-page switching, system API integrations, and USB CDC/HID (noting that ESP32-S3 USB-OTG and USB-Serial-JTAG share one internal PHY: [Espressif USB Docs](https://docs.espressif.com/projects/esp-usb/en/latest/esp32s3/usb_device.html)).

[Documentation Index](docs/README.md) · [Architecture & Protocol](docs/readme_architecture.md) · [License (PolyForm-Noncommercial-1.0.0)](LICENSE) · [Solo Creator Exception & Trademarks](ADDITIONAL_PERMISSIONS.md) · [LCD7 Adapter Provenance](docs/readme_architecture.md#lcd7)

> **License:** **NaFlexDeck** is licensed under [PolyForm Noncommercial License 1.0.0](LICENSE) — free for personal, noncommercial, and hobby use, with an [additional permission for solo creators and personal streams](ADDITIONAL_PERMISSIONS.md). Selling pre-flashed hardware or commercial deployment without a separate license is prohibited. Underlying libraries (`NaWServer`, `NaCBORUIforLVGL`, `NaWFstore`, LVGL) retain their respective open-source licenses.
