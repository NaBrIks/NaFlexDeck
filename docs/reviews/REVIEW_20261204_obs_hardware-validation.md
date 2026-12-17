# REVIEW_20261204_obs: OBS Console Verification & LCD7 Hardware Validation

[Русский](REVIEW_20261204_obs_hardware-validation.ru.md)

Point-in-time verification snapshot extracted from the [living OBS guide](../readme_obs.md). Detailed audio-component acceptance logs live in [REVIEW_20261204-2_ui_audio-controls-acceptance](REVIEW_20261204-2_ui_audio-controls-acceptance.md). Historical `local/...` paths below preserve original evidence identifiers; the former directory was moved outside the repository to `../local/NaFlexDeck/archive/repository-local-2026-12-04/` along with unique artifacts and backups and is not tracked in Git.

## Pre-Publication Check, 2026-12-04

| Area | Result |
| --- | --- |
| Windows native UI | 341 PASS, 0 FAIL; five removed screen commands rejected without changing page, queue, or Stop confirmation |
| Core / loopback | 97 PASS, 0 FAIL; includes ten negative cases for mandatory input metadata and event UUIDs |
| Meters | 23 PASS, 0 FAIL: frame-rate-independent decay, peak hold, and staleness |
| Fader | 16054 checks, 0 errors; range, exact zero gain, silence, and inverse mapping |
| UI project | Four screens, 73762 CBOR bytes; catalogs of all three custom widgets match runtime |
| Builds | Windows native, single LCD7 profile `s3-lcd7-idf61` / IDF 6.1.0, and .NET 11 agent/editor built cleanly |

This check did not access the board, serial port, or a live OBS instance. Native UI ran with `NAFLEXDECK_UI_READ_ONLY=1` and no OBS address. The .NET agent emitted two NU1900 warnings about unreachable vulnerability-check feeds; zero build errors. C++ was verified with Uncrustify 0.83.0_f; original OFL and generated font C files remain unformatted. Local logs live in `../local/builds/NaFlexDeck/publish-audit`; hardware numbers below belong to earlier dated builds.

## Verified for v10 Model, 2026-11-23

Results below apply strictly to the indicated historical builds.

| Area | Verified scope |
| --- | --- |
| Core / loopback native | 66 PASS, 0 FAIL |
| Windows native UI | 330 PASS, 0 FAIL, including production startup with non-null offline `ObsController` and no worker, `audio_evidence` filtering, scales, and Record 80 px / other 64 px geometry; CBOR project 73762 bytes |
| Sources and events | AUDIO capability, effective `capture_audio`, `audio_evidence` 0/1/2/3, valid zero-level channels, `Observed` retention on silence/Refresh and reset on reconfigure/reconnect; UUIDs and stable order |
| Control and reconnect | Verified −100 dB / exact silence / +6 dB endpoints, latest pending target, unknown outcome, and no duplicate Start retry |
| Live OBS 33.0.1 | 5 scenes, 5 selected audio inputs, Studio Mode setter with current value, live `InputVolumeMeters` |
| ESP-IDF 6.1 | Build succeeded in 28.42 s |
| New UI / S3 | Four tabs verified via live probes; Console shows 3 inputs, Audio shows 5 with two grey unconfirmed cameras; Record 80 px, others 64 px; Console scale x=773…791 |
| Settings and S3 frames | Max 0/+6/0 dB; bitmap ×1/×2/×3/×1 with widths 19/38/57/19 px; two LVGL 800×480 frames (Console / Audio). UI-only pass: 0 OBS setters, `obs_drift: []` |
| Live S3 buttons | Start/Pause/Resume and double-tap Stop confirmed by OBS; normal-mode scene switch, Mute toggle, and fader 298→236→273 with main/shadow convergence |
| OBS restoration | Program/Preview/Studio Mode and gain/mute/monitoring of all inputs matched baseline with zero drift; streaming setters were not sent |
| Flash preservation | SHA256 of system region, OTA metadata, and `project` matched baseline; app readback matched flashed image; partition table, NVS, and `project` untouched |
| Final reboot | Console showed 3 inputs out of 5 inventory; meter events 2007→2019 in 0.5 s, GT911 ready, 0 errors, 112071 bytes free internal RAM; defaults restored (all parts visible, bitmap ×1, max 0 dB); serial port opened/closed cleanly without reset |

The prior black-screen startup bug was fixed in `Dock::begin`: having an OBS controller had forced the removed `record` screen instead of loading `manifest.entry` via an empty ID. The native regression covers this exact offline-controller startup path.

Verified image: `local/console-v10-evidence-lcd7-installed.bin`, 1983216 bytes, SHA256 `B620070F59233B13C62AEAEDC542236A0F5FC42F85D543663F18264741109598`. Initial boot reached OBS ready with 5 inputs around 18.6 s and 112359 bytes free internal heap. UI-only pass evidence and two S3 LVGL framebuffer captures live in ignored `local/console-v10-evidence-hardware-proof/` (not optical LCD photos).

A ~2 s idle measurement gave LCD scan rates of 29.12 Hz (Console) / 29.65 Hz (Audio) and LVGL redraws of 6.11 / 5.47 per second (near-static idle, not peak animation/drag FPS), saved in `local/console-v10-evidence-hardware-proof/metrics.json`.

Live actions ran against an idle OBS via on-board LVGL pointer events. Start/Pause/Resume were verified individually; after the second Stop press, the diagnostic WebSocket dropped before probe reply, and a fresh session confirmed `StopRecord` completed on the S3 and returned the file path (`restores: []` on PC cleanup). Continuous diagnostic session stability is not claimed; root cause of the drop was not determined. A follow-up pass verified normal-mode scene selection, Mute, and fader drag, then restored all baseline OBS values. Live Studio Mode transition and streaming control were not exercised.

Evidence artifacts live in ignored `local/console-v10-evidence-live-proof/`, `local/console-v10-evidence-live-completion/`, `local/console-v10-evidence-preservation.log`, and `local/console-v10-evidence-final-state.json`. Automated pointer events do not replace full manual GT911 touch acceptance.

The v9 harness tested display toggles on LCD7 via LVGL hit-test coordinates, scale sizing, upper-bound switching, and UI default restoration without mutating OBS recording, scenes, gain, mute, or sources.

## Verified on LCD7, v9 Build, 2026-11-23

| Area | Verified scope |
| --- | --- |
| Native | 306 PASS, 0 FAIL; WebSocket server starts with full project limit |
| Firmware | Standard S3 / ESP-IDF 6.1; app binary 1957280 bytes, CBOR project 77219 bytes |
| Seven-screen UI | All primary tabs and S3 frames; new header, Record player icons, Info, and Fonts |
| Mixer toggles | Five OFF/ON toggles and reflow; all hidden, faders only, meters only, without Mute/gain |
| Scale and range | Bitmap ×1/×2/×3/×1, shared scale 19/38/57/19 px; fader max 0/+6/0 dB |
| State preservation | UI defaults restored; full OBS snapshots before/after equal, zero OBS setters |
| Flash preservation | Fresh SHA256 of table/NVS/PHY, OTA metadata, and 4 MiB `project` matched; app readback matched image; OTA0 / sequence 175 unchanged |

The first pass overlapped with manual owner taps, and the second lost the host WebSocket session; remaining checks completed after reconnecting to the running panel (Ready, uptime 486054 ms, no reboot). Live OBS Start/Pause/Resume/Stop were not run in v9. Details live in [REVIEW_20261204-2_ui_audio-controls-acceptance](REVIEW_20261204-2_ui_audio-controls-acceptance.md#seven-screen-hardware-acceptance-v9-build-2026-11-23).

## Verified, 2026-11-22

| Area | Verified scope |
| --- | --- |
| Builds | Standard S3 / ESP-IDF 6.1.0; Windows native; .NET 11 agent and editor with zero errors/warnings |
| LCD7 → OBS 33.0.1 | Full snapshot (5 scenes, 6 audio inputs); Start/Pause/Resume/Stop with confirmation and path; scene, mute, gain, and baseline restore |
| LCD7 meters | Audio-screen subscription, real `InputVolumeMeters`; 193 events in final pass (idle inputs transmitting silence) |
| Studio Mode | Live OBS, native controller: Preview, transition to Program, and Program/Preview/Studio Mode restore |
| LVGL | 800×480 S3 frames; native LVGL button events; invariant pending/error geometry; UNKNOWN and disabled actions on disconnect |
| Failures and reconnect | 13 automated loopback peer tests including auth and fragmented Hello; stale Start not replayed on reconnect |
| LCD7 preservation | Byte-exact table/NVS/PHY, OTA metadata, and SPIFFS `project`; app-only OTA0 write; reboot with fresh OBS snapshot |

Frames verify LVGL output; manual GT911 touch and optical LCD inspection were not performed in this pass. Free internal heap after full snapshot was 117419 bytes (single post-snapshot sample, not minimum heap). Protocol references: [obs-websocket protocol](https://github.com/obsproject/obs-websocket/blob/master/docs/generated/protocol.md) and [OBS Audio Mixer Guide](https://obsproject.com/kb/audio-mixer-guide).

Hardware fader/meter dynamics for earlier v2/v8 builds from 2026-11-23 live in [REVIEW_20261204-2_ui_audio-controls-acceptance](REVIEW_20261204-2_ui_audio-controls-acceptance.md).
