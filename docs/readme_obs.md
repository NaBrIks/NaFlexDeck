# OBS in NaFlexDeck

[Русский](readme_obs.ru.md)

ESP32-S3 and the Windows testbed share the same controller in `src/obs.cpp`. `NaWServer` WSClient is pinned at `4bca2e54f8a7d3bf4b0c3eae6753d23bdc4cb011`. The standard firmware environment is `s3-lcd7-idf61` on ESP-IDF 6.1 with server WebSocket and `CONFIG_NAWSERVER_WS_CLIENT=y` enabled. Direct connection targets `obs-websocket` 5.7.6 / RPC 1 with mandatory source UUIDs and `inputKindCaps`; missing metadata reports a protocol error.

## Configuration

Store `NAFLEXDECK_OBS_ADDRESS`, `NAFLEXDECK_OBS_PORT`, `NAFLEXDECK_OBS_PASSWORD`, and `NAFLEXDECK_OBS_STOP_CONFIRMATION_MS` in `../local/NaFlexDeck/include/NaFlexDeckPrivate/obs_secret.hpp` (from `src/obs_secret.example.hpp`). Keep Wi-Fi and agent token settings in sibling `wifi_secret.hpp` (from `src/wifi_secret.example.hpp`). On Windows, set the matching environment variables before launching `naflexdeck_panel.exe`. The OBS address is a numeric LAN IPv4 using `ws://` and subprotocol `obswebsocket.json` on a trusted LAN.

Direct OBS control works over Wi-Fi even with an empty agent token; the incoming agent WebSocket server starts when `NAFLEXDECK_TOKEN` is non-empty. Wi-Fi profiles belong to `NaWFstore`, separately from OBS settings.

LCD7 defines two OTA application slots; full-firmware OTA over the network is not yet implemented, while WebSocket/HTTP CBOR project uploads update the UI in RAM.

## Four Screens

`src/ui/project.json` opens Console and shares bottom tabs across four OBS-aware screens (`console`, `audio`, `details`, `fonts`):

| Screen | Contents |
| --- | --- |
| Console (`console`) | Studio tally (`ON AIR`/`REC`), recording duration, 4 transport keys, direct scenes 1–9 with Program/Preview, and up to 6 confirmed/declared audio strips |
| Audio (`audio`) | Full selected inventory: main/shadow faders, meters, gain, Mute, and 7 display toggles; unconfirmed inputs rendered grey |
| Info | Version, connection status, Ready/pending, errors, last file path, RX/TX/UI/RTT counters, and snapshot refresh button |
| Fonts | Comparison of pre-rasterized bitmaps, Roboto Mono TrueType, and built-in bitmap digits |

Returned recording paths appear in Info. Transport keys use Tabler `player-record`/`player-pause`/`player-play`/`player-stop` in a unified 272×56 px capsule (Record 80×56 px, others 64×56 px) using JSON `clip_corner`, `border_side`, and `bg_image_src`/recolor styles. Scenes 1–9 use an adaptive Flex grid with no pagination or banks.

The shared 30 px top bar holds a 58×26 px OBS status pill (green on valid snapshot, red otherwise), IPv4 without prefix, RSSI in dBm, and compact recording status/duration on non-Console pages. Audio has 7 left-side display toggles (`faders`, `meters`, `mute`, `gain`, `numbers`, bitmap scale `×1/×2/×3`, fader max `0/+6 dB`) driven by JSON `events.write` into `ui.audio` (`src/dock_ui_state.cpp`) with no per-button C++ handlers. See [readme_audio_controls.md](readme_audio_controls.md#standard-json-bindings-and-local-ui-state).

## Studio Tally and Recording Timer

`console-record` is a read-only JSON label driven by confirmed OBS state:

| Condition | Label |
| --- | --- |
| No active OBS connection | `OFF` |
| Confirmed `streaming` | `ON AIR` |
| Not streaming, recording confirmed `REC` | `REC` |
| Recording confirmed `PAUSED` | `PAUSED` |
| Recording confirmed `STOPPED` | `READY` |
| Recording state unknown | `OFF` |
| Other transitional states | `WAIT` |

Red highlight activates only with an active connection and confirmed streaming, `REC`, `STOPPING`, or `PAUSING`. The adjacent timer under the static `REC` label always reads `outputDuration` from OBS recording status (including while `ON AIR`).

## State and Commands

A dedicated network owner runs connect/send/receive/close (16 KiB FreeRTOS task on ESP32; thread on Windows), keeping LVGL and `ProjectService` on the display loop. Up to 4 owned commands queue; one request executes at a time, duplicate control commands during pending are rejected, and gain keeps only the latest unsent target. Reconnect uses 0.5–8 s backoff and re-reads recording, Studio Mode, scenes, and inputs without replaying Start/Stop.

Limits: WS RX 65535 bytes, JSON workspace 32768 bytes, handshake/masked TX scratch 2048 bytes each, up to 64 scenes and 16 audio inputs. Latest L/R meter samples are retained and published to UI at most 30 times/s; samples older than 500 ms become unknown. Subscriptions include scenes, inputs, output, Studio Mode, `InputActiveStateChanged` (`1 << 17`), `InputShowStateChanged` (`1 << 18`), plus `InputVolumeMeters` (`1 << 16`) on Console and Audio. Peak values convert via `20 * log10(multiplier)` on a −60…0 dBFS meter scale.

## Audio Input Selection and Activity

`GetInputList.inputKindCaps & 2` (`AUDIO`) indicates capability rather than active capture: built-in `window_capture` and `game_capture` keep `AUDIO` capability even with `capture_audio` off. The controller merges `GetInputSettings` over `GetInputDefaultSettings` (treating missing booleans in defaults as `false`) and excludes confirmed-off built-in captures without filtering arbitrary third-party inputs by name or silence. References: [OBS 33.0.1 window capture](https://github.com/obsproject/obs-studio/blob/33.0.1/plugins/win-capture/window-capture.c#L193-L215), [audio helpers](https://github.com/obsproject/obs-studio/blob/33.0.1/plugins/win-capture/audio-helpers.c#L22-L64).

`ObsInput.active_known`, `active`, `showing` mirror `GetSourceActive.videoActive`/`videoShowing` (diagnostic video state, not audio activity). [GetSourceActive](https://github.com/obsproject/obs-websocket/blob/5.7.6/src/requesthandler/RequestHandler_Sources.cpp#L102-L134).

`obs.inputs[].audio_evidence` classifies each source:

| Value | Meaning |
| --- | --- |
| `0` / Unconfirmed | Mixed video/audio source without confirmed audio yet |
| `1` / Declared | Audio source without `VIDEO` capability |
| `2` / Configured | Audio capture explicitly enabled in settings |
| `3` / Observed | Valid meter channels received in `InputVolumeMeters` (including zero-level channels) |

Console hides `!exists || audio_evidence == 0`; Audio hides only `!exists` and styles unconfirmed inputs grey while keeping fader/Mute usable for staging. `Observed` survives silence, Mute, stale meters, and Refresh, and resets on `InputSettingsChanged`, removal, or reconnect. Standard `obs-websocket` does not expose OBS frontend `mixer_hidden`/`mixer_pinned` or custom frontend mixer order (`mixer_visible_known` stays `false`). [OBS 33.0.1 AudioMixer](https://github.com/obsproject/obs-studio/blob/33.0.1/frontend/widgets/AudioMixer.cpp#L445-L501).

## Verification Commands

Run from the `NaFlexDeck` root after building Windows native (`..\local\builds\NaFlexDeck\native\naflexdeck_panel.exe`; frames go to `..\local\builds\NaFlexDeck\native-proof\obs-*.ppm`):

| Command | Purpose |
| --- | --- |
| `..\local\builds\NaFlexDeck\native\naflexdeck_panel.exe --obs-check` | Snapshot, Studio Mode setter with current value, live meter events |
| `..\local\builds\NaFlexDeck\native\naflexdeck_panel.exe --obs-test` | Short recording, pause if supported, scene, mute/gain, and baseline restore |
| `..\local\builds\NaFlexDeck\native\naflexdeck_panel.exe --ui-check src/ui/project.cbor` | Real LVGL button events, navigation, Stop confirmation, pending/error geometry, and LVGL frames |

The last two commands mutate an idle OBS (returning exit code 2 or skipping recording if OBS is already busy).

## Panel Frame Capture

Incoming `/ws` uses `NAFLEXDECK_TOKEN` and allows one peer at a time. With `websockets==15.0.1` and `cbor2==5.6.5` installed:

```powershell
python tools/panel-check.py --address 192.0.2.10 --output ../local/builds/NaFlexDeck/panel-check
```

Add `--exercise` to test Start/Pause/Resume/double-Stop, scene, mute, and gain on an idle OBS with restore verification. Capture uses `lv_snapshot_take` (~768 KiB RGB565) chunked in 4096-byte `capture-next:<offset>` frames with a 5 s inactivity timeout. `native/obs_mock_test.py` runs `naflexdeck_obs_state_test.exe` against a loopback peer to verify auth, fragmented delayed Hello, meter events, setter errors, duplicate-Start suppression, and disconnect/reconnect semantics.

## Verification History

Dated pre-publication verification (`2026-12-04`) and LCD7 hardware validation logs (`2026-11-22..23`, v9 and v10) are archived as immutable snapshots:

- [REVIEW_20261204_obs_hardware-validation](reviews/REVIEW_20261204_obs_hardware-validation.md) — 2026-12-04 pre-publication audit and LCD7 OBS console validation logs.
- [REVIEW_20261204-2_ui_audio-controls-acceptance](reviews/REVIEW_20261204-2_ui_audio-controls-acceptance.md) — hardware acceptance for audio meters, faders, and multi-screen layouts.

Protocol references: [obs-websocket protocol](https://github.com/obsproject/obs-websocket/blob/master/docs/generated/protocol.md) and [OBS Audio Mixer Guide](https://obsproject.com/kb/audio-mixer-guide).
