# NaFlexDeck Current Architecture

> **Authoritative (`STOP`):** Must accurately reflect the implemented codebase in `HEAD`. See [`readme_architecture.md`](../docs/readme_architecture.md), [`readme_obs.md`](../docs/readme_obs.md), and [`readme_audio_controls.md`](../docs/readme_audio_controls.md) for user- and developer-facing details.

## Runtime & Threading Model

- **Shared C++ core (`src/dock.*`, `src/dock_*.cpp`):** The same `Dock` runtime runs on Waveshare ESP32-S3-Touch-LCD-7 (`s3-lcd7-idf61`, ESP-IDF 6.1.0, LVGL 9.6.0, 800×480 RGB565 + GT911) and the Windows LVGL native testbed (`native/`).
- **Single-owner LVGL loop:** The serialized display loop owns LVGL, `ProjectService`, `DataRegistry`, `PanelPalette`, `PanelProbe`, and `ChatSnapshot` publication. Network callbacks (`NaWServer`), the direct `ObsController` worker, and the `NaWFstore` network polling task never call LVGL directly — they pass bounded, owned commands or atomic snapshots.
- **Custom native LVGL widgets (`WidgetRegistry`):** `audio:meter` (`src/audio_meter_widget.*`), `audio:fader` (`src/audio_fader_widget.*`), and `font:sample` (`src/font_sample_widget.*`). `tools/encode-screen.mjs` verifies that `src/ui/*.catalog.json` matches the runtime `R"catalog(...)catalog"` contracts verbatim.

## Protocols & Interfaces

- **WebSocket `/ws` (`src/dock.cpp`, `src/dock_panel.cpp`, `src/dock_capture.cpp`):**
  - Single authenticated session via `NaWServer` (`tcp_options`: `port = 8765`, `max_websocket_clients = 1`, `Origin` header rejected, optional `Authorization: Bearer <NAFLEXDECK_TOKEN>`).
  - Binary CBOR frames `[1, operation, payload]` for operations `0..17` (project preview upload up to 128 KiB, status text, button/gain actions, diagnostics/capture/probe, and `NaSeqMen` profile/theme/notification messages).
  - Built-in profiles `studio` (entry `console`) and `desk` (entry `desk`), persisted in NVS `naflexdeck/profile`; themes `dark`, `light`, `cream`, `emerald`, persisted in NVS `naflexdeck/theme`.
  - `NaSeqMen` integration uses session-tracked `panel_peer_`, `panel_epoch_` generation, `revision: 2`, `panel_message_bytes = 8192`, and channels `notifications`, `open`, `trigger`, `sources`, and `details` (`ChatSnapshot` in PSRAM, 10-row chunked fragments, `chat_view_slots = 12`, `chat_work_slots = 3`, sources `codex` / `antigravity` / `claude`, states `working` / `ready` / `attention` / `read`). Entries carry `model`, `reasoningEffort`, and optional `context`/`detail`; `Working` rows stay in the list alongside `chatWorkingRow` / `working.svg`, with `panel.filter` source filtering and `panel.chat_mode` compact (32 px) / extended (46 px) row layouts.
- **HTTP `/manage` & `/api/panel/*` (`src/panel_settings.*`, `src/ui/management_page.hpp`):**
  - Serves management HTML at `GET /manage`; authenticated `GET /api/panel/audio`, `POST /api/panel/audio`, `POST /api/panel/project` (RAM-only project + 4-theme palette + `[studioScreen, deskScreen]` package up to `max_project_package`, validated across all screens on an offscreen display before activation), and `GET /api/panel/status?ticket=...`.
- **Direct OBS controller (`src/obs.*`, `src/dock_obs.cpp`, `src/gain_scale.hpp`):**
  - Independent `NaWServer` WSClient connection (`obs-websocket` 5.7.6 / RPC 1) enabled/persisted via `naflexdeck/obs_enabled`. Requires source/scene UUIDs and `inputKindCaps`.
  - Classifies inputs with `ObsAudioEvidence` (`0` Unconfirmed, `1` Declared, `2` Configured, `3` Observed), supports desired/confirmed dual-track gain faders, Record/Pause/Resume/Stop (with configurable confirmation), and scenes 1–9 + Studio Mode transition.

## Dependencies, Storage & Hardware Constraints

- **Pinned firmware dependencies (`src/idf_component.yml`, `dependencies.lock`):** `NaCBORUIforLVGL`, `NaWServer`, `NaWFstore`, `espressif/cbor` (`0.6.1~4`), `lvgl/lvgl` (`9.6.0`), `espressif/esp_lcd_touch`, `espressif/esp_lcd_touch_gt911`. Zero cross-repo `../` source paths or `<ProjectReference>` coupling across public repositories.
- **Flash & NVS safety (`partitions.csv`, `src/network.cpp`):**
  - Shared LCD7 layout: NVS `0x9000 / 0x6000` (24 KiB), two OTA app slots (`ota_0`, `ota_1`), and final 4 MiB SPIFFS `project` (`0xC00000 / 0x400000`). Preserve NVS and `project` on shared hardware; never run full-flash erase or uncoordinated uploads.
  - Wi-Fi uses `NaWFstore` (`nawfstore` namespace, `cfg0/cfg1` `NWF1`, `NAWFSTORE_MAX_PROFILES=5`, `StartupPolicy::application`).
  - Keep credentials, private headers (`../local/NaFlexDeck/include/NaFlexDeckPrivate/`), local profiles, `sdkconfig.s3-lcd7-idf61`, and disposable builds (`../local/builds/NaFlexDeck/`) outside Git.

## .NET 11 Desktop Tools & Plugins

- `configuration/` (`NaFlexDeck.Configuration`): `Profile`, `Actions`, and `NaFlexDeckPalette` (`0x01xxxx` role tokens and RGB565 WCAG contrast evaluation).
- `agent/` (`NaFlexDeck.Agent`): .NET 11 WebSocket client uploading CBOR preview projects and handling local actions or `obs-agent` mode.
- `editor/` (`NaFlexDeck.Editor`): WinForms profile editor (`net11.0-windows`).
- `plugins/NaFlexDeck.DesignerPlugin/` & `tests/NaFlexDeck.DesignerPlugin.Tests/`: plugin for `NaCBORUIDesigner` providing Razor inspector/profile tabs, Flex/Grid control presets, and MCP tools.
