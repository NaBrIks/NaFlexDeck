# NaFlexDeck Architecture

[Русский](readme_architecture.ru.md)

Planned universal profiles, independent per-control driver bindings, and NaSeqMen integration are described in [`ADR_20261211_panel`](adr/ADR_20261211_panel_independent-bindings.md). The sections below describe the current implementation.

```text
Profile JSON + UI Project JSON
  → canonical NaCBORUIforLVGL codec → CBOR project
  → .NET ClientWebSocket → NaWServer → queue → ProjectService/LVGL
  ← .NET Agent ← CBOR event ← NaWServer ← dock.press action
```

On both the board and the Windows testbed, the shared `Dock` owns `ProjectService` and `DataRegistry`. Network handlers enqueue bounded, owned copies of commands. Rendering, profile activation, and button dispatch are serialized on the LVGL display loop. Bindings `dock.offline` and `dock.status` update buttons and the status line. Geometry, labels, and actions live in the UI project, while application launching is defined in the agent's local profile file.

Local settings and profiles live outside the repository in `../local/NaFlexDeck`: private headers in `include/NaFlexDeckPrivate`, agent profiles in `profiles`, and working sdkconfig in `sdkconfig.s3-lcd7-idf61`. PlatformIO, Windows, and .NET builds, temporary CBOR outputs, and validation logs live in `../local/builds/NaFlexDeck`. `src/ui/project.cbor` is the embedded product resource stored alongside its source JSON schema.

## WebSocket /ws

Single agent session. After upgrade, the server rejects any `Origin` header and checks the configured Bearer token, then sends a greeting. The agent starts work after receiving the greeting and profile confirmation. Every message is a binary WebSocket frame carrying a CBOR array `[1, operation, payload]`.

| Code | Direction | Payload |
| ---: | --- | --- |
| 0 | Panel → agent | Text `NaFlexDeck` |
| 1 | Agent → panel | Byte string with full preview CBOR project, up to 128 KiB |
| 2 | Agent → panel | Status string, up to 96 UTF-8 bytes |
| 3 | Panel → agent | Bool, project load result |
| 4 | Panel → agent | String button identifier, up to 63 bytes |
| 5 | Panel → agent | Format or queue-overflow error text |
| 6 | Panel → agent | Integer slider value 0–100 |
| 7 | Agent → panel | Level 0–100, or −1 for unavailable control |
| 8 | Diagnostics → panel | OBS or LVGL capture command string via the same display queue |
| 9 | Panel → diagnostics | Map of command result and current OBS snapshot |
| 10 | Panel → diagnostics | RGB565 chunk: `[offset, total, width, height, stride, bytes]` |
| 11 | Panel → diagnostics | `probe` result: element geometry, hardware counters, and gesture/level trace chunks |
| 12 | NaSeqMen → panel | Read active profile with `request` ID |
| 13 | NaSeqMen → panel | Select `profile` with expected `generation` and `request` ID |
| 14 | NaSeqMen → panel | Snapshot chunk `{request, profile, generation, channel: "notifications", offset, total, value}` (up to 10 entries `{id, title, state, source, model, reasoningEffort}` plus optional `context`, `detail`) or online sources `{request, profile, generation, channel: "sources", value}` |
| 15 | Panel → NaSeqMen | Request result, actual profile, revision, generation, color scheme `theme`, `profiles`, and `channels` (`request = 0` on local switch) |
| 16 | Panel → NaSeqMen | Active-profile action: `open` channel sends notification ID; `trigger` sends graph action name |
| 17 | NaSeqMen → panel | Select color scheme `{request, theme}` after reading state in the same session |

A failed project upload preserves the previous screen. WebSocket operation 1 opens a preview in a normal agent session; runtime project management is described below. Profiles `studio` and `desk` are available immediately at boot, persisted in NVS key `naflexdeck/profile`. After connecting, NaSeqMen reads the active profile and publishes a fresh notification snapshot. When connection drops, the panel clears notifications. Direct OBS control runs on a separate client.

Across the six built-in screens, bottom tabs occupy fixed positions. The `studio` profile opens the OBS Console (`console`), while `desk` opens Chats (`desk`). Audio, Info, Fonts, and Settings tabs are reachable from both profiles. Standard `ui.screen` opens a named screen in the active project. The "OBS Version (PC)" button on Info sends `obs.version` to the graph (handled by the PC OBS node in `NaSeqMen/examples/naflexdeck-studio.workspace.json`).

In each entry, `id` and `title` are non-empty UTF-8 strings up to 96 bytes with no control characters, and `id` is unique across the snapshot. `source` is mandatory (`codex`, `antigravity`, or `claude`) and `state` is `working`, `ready`, `attention`, or `read`. `model` (up to 48 bytes), `reasoningEffort` (up to 16 bytes), and optional `context` (up to 64 bytes) and `detail` (up to 32 bytes) populate row metadata; the `sources` channel publishes active online sources for `panel.filter`, and `panel.chat_mode` toggles compact (32 px) vs extended (46 px) rows.

`offset = 0` starts a new snapshot; subsequent chunks must match expected `offset` and `total`, and the complete list appears after the final chunk. An empty snapshot is sent as one chunk with `offset = total = 0` and an empty `value`. Any chunk error discards the draft and keeps the previous list; profile switches and disconnects discard the draft.

Outline glyphs indicate chat `source`. Ready unread replies carry a green left bar, and attention-required chats show an amber question mark between source and title while keeping titles aligned. Working chats appear in the cyan header area and also remain in the list with the `working.svg` icon and `chatWorkingRow` tint, while read rows render neutrally. Tapping sends the event ID to the graph; re-opening read items works even when different sources share identical titles.

The PSRAM list scrolls continuously via standard LVGL scrolling. Twelve row slots bind to the active scroll window regardless of snapshot length, while counters summarize the full (or source-filtered) snapshot. Row order and positions stay frozen during an active touch gesture; tapping an item removed after full delivery is rejected safely. Out-of-memory conditions report rejection cleanly.

The right-side scrollbar indicates visible position and proportion: dragging the thumb scrolls the list, tapping above/below scrolls by one page, and tapping the "New" counter jumps back to the first row (even at zero).

## Color Schemes

`light`, `cream`, `emerald`, and `dark` are available in Settings and via `[1, 17, {request, theme}]`. Firmware persists the selection in NVS key `naflexdeck/theme` independently from the active profile. On connect, NaSeqMen receives the active theme via request 12. Switching themes preserves the active screen, component IDs, profile generation, and chat list.

Role names in `src/ui/project.json` reference `src/ui/palette.json`. The encoder maps each role name to a deterministic LVGL filter key, and the project table resolves keys per active scheme across the same widget tree and bindings. Meter zone colors stay invariant across schemes, and `src/ui/obs.json` resolves dark colors for offline authoring tools.

To tune chat appearance, edit `chatRead`, `chatReady`, `chatWorking`, `chatAttention` and row backgrounds `chatRow`, `chatReadyRow`, `chatWorkingRow`, `chatAttentionRow` in `palette.json`. The LVGL testbed verifies text and mark contrast against normal and pressed backgrounds after RGB565 quantization, mark shapes, and title alignment. See [rationale and acceptance results](adr/ADR_20261211-2_ui_chat-status-colors.md).

## Runtime Project & HTTP Settings

`/manage` shares the panel's address and port `8765`, displayed on the Settings tab. A runtime package bundles the CBOR project, four color tables, and two profile entry screen names (defaulting to `console` and `desk`), including bottom tab layouts and actions:

```powershell
$env:NAFLEXDECK_PACKAGE = "../local/NaFlexDeck/panel.cbor"
node tools/encode-screen.mjs
Remove-Item Env:NAFLEXDECK_PACKAGE
```

Encoder CLI arguments override input JSON and output CBOR paths; `NAFLEXDECK_PALETTE` overrides palette JSON, and `NAFLEXDECK_STUDIO_SCREEN` / `NAFLEXDECK_DESK_SCREEN` override entry screens.

`POST /api/panel/project` accepts `[1, bstr(project), [[role, dark, light, cream, emerald], …], studioScreen, deskScreen]` with the panel Bearer token (max 128 KiB project). `202` returns a ticket polled via `GET /api/panel/status?ticket=…`. The display task validates every screen offscreen and applies the package atomically after touch release while keeping the NaSeqMen session, profile, theme, and chat snapshot intact in RAM (reboot restores the embedded base project).

Audio display toggles on `/manage` update bindings immediately. The direct OBS enable toggle lives on LCD7 (`naflexdeck/obs_enabled`) and controls only the panel's network connection without affecting OBS itself.

`NaWFstore` handles ESP-IDF Wi-Fi events and reconnects; the display loop polls the manager and starts the WebSocket server once IPv4 is acquired. LCD7 uses the shared OTA partition layout and NVS `NWF1` profiles.

## OBS

The embedded `src/ui/project.json` contains six screens (`console`, `desk`, `audio`, `details`, `fonts`, and `settings`). Console combines the studio tally, four transport keys, direct scene selection 1–9 with large numbers and two-line titles, and up to six audio strips with declared or confirmed audio capability. A Flex grid adapts to scene count without pagination; Program/Preview use card colors, and the Studio Mode transition button displays the Preview scene name. Audio shows the full inventory with seven display toggles and centered numeric scale (right-aligned on Console). Compact Cyrillic labels use pre-rasterized Roboto Mono 14 px; large scene numbers and studio tally use `obs_digits_32` (`0x20…0x5a`); icons use standard `bg_image_src`/recolor in JSON.

The four transport keys form a single 272×56 px capsule (Record 80×56 px; Pause/Resume/Stop 64×56 px each) with rounded outer ends and separators (`clip_corner`, `border_side`, and palette styles in JSON; C++ command/pending/Stop-confirmation logic unchanged).

The tally shows `ON AIR` on confirmed streaming and `REC` on recording (or `READY`/`PAUSED`/`OFF`/`WAIT`), dropping to `OFF` on disconnect. The adjacent timer always tracks recording duration under a static `REC` caption.

`ObsController` owns the direct WSClient connection, command queue, and snapshot; `Dock` publishes `DataRegistry` sources on the display loop at bounded rate. Local `ui.audio` (8 fields) and `ui.fonts` (3 fields) are served by `dock_ui_state.cpp` using standard JSON `events.write`, expressions, and bindings.

The direct OBS contract targets `obs-websocket` 5.7.6 / RPC 1 with mandatory source/scene UUIDs and `inputKindCaps`. Audio inventory selection respects `AUDIO` capability and effective `capture_audio` on built-in `window_capture`/`game_capture`, publishing `audio_evidence` (`0` Unconfirmed, `1` Declared, `2` Configured, `3` Observed). Console hides missing inputs and `audio_evidence == 0`, while Audio shows all selected inputs (grey palette for unconfirmed cameras with preparation controls enabled). See [readme_obs.md](readme_obs.md#audio-input-selection-and-activity).

Startup always opens `manifest.entry` (`load_screen` with empty ID). Validation metrics and LCD7 limits live in [REVIEW_20261204_obs_hardware-validation](reviews/REVIEW_20261204_obs_hardware-validation.md#verified-for-v10-model-2026-11-23). `src/ui/obs.json` shares the authoring schema of `src/ui/project.json`; `src/ui/obs-agent.json` and `src/ui/demo.json` remain separate projects.

## LCD7

`src/boards/lcd7/board.cpp` and `board.hpp` originate from `ESP32-BLETPMS-and-more` at `de88eb1`, using the ESP-IDF 6.1 I²C master bus and RGB565 panel APIs while retaining MIT, CC0-1.0, and 2022 Espressif notices. Initial RGB/GT911 sequences derive from the [Waveshare example](https://github.com/waveshareteam/ESP32-S3-Touch-LCD-7/blob/b30c6be50d3d60b9426f84439cd368fe0499dbeb/examples/ESP-IDF/08_lvgl_v8_demo/components/waveshare_rgb_lcd_port.c). Full text: [CC0-1.0](CC0-1.0.txt).
