# REVIEW_20261204-2_ui: Audio Meter & Fader Hardware Acceptance (v2, v8, v9, v10)

[Русский](REVIEW_20261204-2_ui_audio-controls-acceptance.ru.md)

Point-in-time hardware and native acceptance snapshot extracted from the [living audio controls guide](../readme_audio_controls.md). OBS console validation and the 2026-12-04 pre-publication audit live in [REVIEW_20261204_obs_hardware-validation](REVIEW_20261204_obs_hardware-validation.md). Historical `local/...` paths preserve original evidence names; the former directory was moved outside the repository to `../local/NaFlexDeck/archive/repository-local-2026-12-04/` and is excluded from Git.

## Current v10 Build Verification, 2026-11-23

Automated checks cover the meter model, delayed replies, latest pending gain, short peak retention, and new sampling windows after UI reads. Real LVGL pointer events verify main-knob hold under the pointer, stale confirmation, release, final convergence, and external updates.

For the 2026-11-23 v10 model, core/loopback passed 66/66 checks (built-in capture filtering, event UUIDs, stable order, `InputSettingsChanged` refresh, `audio_evidence` states, `Observed` retention across silence/Refresh and reset on reconfigure/reconnect, exact silence, −100 dB, positive gain, latest target, and reconnect) plus a live OBS 33.0.1 run (5-input snapshot, current Studio Mode setter, and meter events).

Windows native UI passed 330/330 checks (3 confirmed audio inputs out of 5, silent `Observed` and `Declared` retention, grey unconfirmed cameras, right Console scale vs center Audio scale, 80/64 px transport geometry, and offline-`ObsController` production startup opening `manifest.entry` `console` with zero OBS commands).

| LCD7 v10 Check | Result |
| --- | --- |
| Navigation and sources | Four tabs verified by probes; Console shows 3 audio inputs, Audio shows 5 including two grey unconfirmed cameras |
| Keys and scale | Record 80 px, others 64 px; shared Console scale x=773…791 on right edge |
| Settings | Upper bound 0/+6/0 dB; bitmap scale width 19/38/57/19 px at ×1/×2/×3/×1; defaults restored |
| UI-only pass | 0 OBS setters, zero OBS drift; two 800×480 LVGL frames captured from S3 (Console and Audio) |
| Live control | Start/Pause/Resume and double Stop; normal-mode scene, Mute toggle, fader 298→236→273 with main/shadow convergence |
| Restoration | Program/Preview/Studio Mode, gain, mute, and monitoring of all inputs matched baseline; zero streaming setters |
| Flash & final boot | SHA256 of system area, OTA metadata, and `project` matched; app readback matched image; Console rebooted with 3 inputs |

Idle 2 s observation measured LCD scan at 29.12/29.65 Hz and LVGL redraws at 6.11/5.47 per second (Console/Audio). After final reboot, meter events rose 2007→2019 in 0.5 s, GT911 reported 0 errors, and free internal memory was 112071 bytes. After the second Stop, the diagnostic WebSocket dropped before probe reply, and a new session confirmed S3 completed `StopRecord` and returned the file path; live Studio Mode transitions were not tested. See [REVIEW_20261204_obs_hardware-validation](REVIEW_20261204_obs_hardware-validation.md#verified-for-v10-model-2026-11-23).

## Seven-Screen Hardware Acceptance, v9 Build, 2026-11-23

Standard S3 / ESP-IDF 6.1 profile (`firmware.bin` 1957280 bytes, `project.cbor` 77219 bytes). Windows native: 306 PASS, 0 FAIL, plus WebSocket server startup with full project limit and buffer budget.

| LCD7 Check | Observed Result |
| --- | --- |
| Seven main tabs | Pointer hit testing and real S3 frames of all seven pages |
| Five visibility toggles | OFF/ON for faders, meters, Mute, gain, and numbers; visibility and flex reflow verified |
| Part combinations | All hidden, faders only, meters only, without Mute/gain; PNGs saved |
| Bitmap ×1/×2/×3/×1 | Shared scale width 19/38/57/19 px |
| Upper limit 0/+6/0 dB | Fader ranges updated via bindings; zero OBS gain setters sent |
| Shared shell | Frames of new header, Record with 4 player icons, Info, and Fonts without legacy footer |
| UI restoration | All parts visible, bitmap ×1, max 0 dB; defaults restored |
| OBS state | Exact before/after snapshot equality, zero OBS mutations |
| Flash preservation | Fresh SHA256 of table/NVS/PHY, OTA metadata, and 4 MiB `project` matched; app readback (`6A131BED3330E9910E71DA2A580B502E562EFCAD86A3CD4B089C057EC53A1E4C`) matched; OTA0 / sequence 175 unchanged |

Acceptance spanned multiple passes: pass 1 included concurrent manual owner button taps ("Yes, tested buttons") and pass 2 lost the host WebSocket session, reconnecting to the running panel (Ready, uptime 486054 ms, no reboot) to finish. Live OBS recording commands were not run in v9; pointer events used LVGL's virtual pointer driver. Evidence lives in ignored `local/audio-v9-hardware-completion/metrics.json` and `local/audio-v9-hardware-proof`. After final reset: Ready with 6 inputs, meter events 25→38 in ~0.5 s, GT911 errors 0, internal heap 112071 bytes, serial port opened/closed cleanly.

## Prior LCD7 v2 Hardware Acceptance, 2026-11-23

Flashed to OTA0 on shared LCD7 (ESP32-S3 / ESP-IDF 6.1) and driven by the in-LVGL virtual pointer driver (real hit testing and RGB565 rendering; GT911 ready with 0 read errors).

| Check | Measured Result |
| --- | --- |
| Main knob after capture | Zero backward steps, <= 0.2 dB deviation from trajectory |
| Shadow | 28/25 distinct confirmations per drag; final convergence with main knob and OBS |
| LCD updates on up/down drag | 15.76 / 15.44 framebuffer publications per second |
| 10 px LVGL drag threshold | 251 / 213 ms on the slow test trajectory; held initial value beforehand |
| Max sampling interval | 95 / 92 ms |
| Live WAV → OBS → S3 | −2 dBFS peak, measured decay 23.15 dB/s over 36 intervals |
| Peak hold | Held over ~6.9 s observation window (full 20 s not timed in this run) |
| Clipping | +8 dBFS peak triggered clip indicator; subsequent drop cleared it |
| Bottom tabs | Record, Scenes, Audio, Info, and Back verified via pointer hit testing |
| Memory | Internal free 117019 B, minimum 84964 B; minimum UI task stack 7656 B |

Eliminated redundant extra-VSYNC wait after frame-complete, keeping 12 MHz PCLK, dual framebuffers, and `bounce16`, and invalidating only changed meter strips. Recording/streaming were not started; a temporary unmonitored WAV source was removed cleanly afterwards. Evidence lives in ignored `local/audio-v2-hardware-proof` and `local/audio-v2-hardware-screens`. Flash SHA256s matched backups (OTA0, sequence 175). The owner also tested physical GT911 finger drag separately and confirmed no rollback ("Yes, without rollbacks").

Diagnostic `probe` runs over authenticated `/ws` on the serialized UI loop (drag coordinates used tenths of dB in v2 and 0..1000 positions in v8+; max drag 3500 ms, `probe:observe:<row>:<ms>` up to 10000 ms, max 128 records read in 32-row chunks). References: [OBS 33.0.1 VolumeMeter](https://github.com/obsproject/obs-studio/blob/33.0.1/frontend/components/VolumeMeter.cpp), [OBS Audio Mixer Guide](https://obsproject.com/kb/audio-mixer-guide), [obs-websocket 5.7.6 meter](https://github.com/obsproject/obs-websocket/blob/5.7.6/src/utils/Obs_VolumeMeter.cpp), [monitoring protocol](https://github.com/obsproject/obs-websocket/blob/5.7.6/docs/generated/protocol.md#getinputaudiomonitortype).

## Eight-Screen & RSSI Acceptance, v8 Build, 2026-11-23

Historical 8-tab build result (does not replace v10 four-screen validation). Verified on LCD7 via LVGL virtual pointer (GT911 ready, 0 read errors).

| Check | Observed Result |
| --- | --- |
| Horizontal drag up / down | 11.54 / 12.08 framebuffer publications/s |
| Vertical drag across 6 strips | 8.80 framebuffer publications/s |
| Main knob | 0 backward steps; < 1 px trajectory deviation |
| Confirmed shadow | Visible during pending, converges with main after reply |
| Range | −12, 0, +6 dB, exact silence and finite −100 dB; positions and 3 knob colors verified |
| RSSI | 172–176 SDK-estimate publications/s during drags; max observed gap 21.015 ms |
| Live meters | 11 events in check window, 6 active channels |
| Roboto Mono | Sizes 24/48 via slider; two-line bbox 49/99 px |
| Montserrat | Bitmaps 14/20, two-line bbox 26/37 px |
| Bitmap scale | Scales ×1/×3, two-line bbox 16/48 px |
| Memory | Internal free 112291 B, min 80236 B; UI stack free 7320 B, network 2708 B |
| OBS | Exact before/after snapshot equality including mute/gain; no recording/streaming |

Native checks verified real CBOR min/max/range bindings, gain math (16054 checks), meter model (23 checks), and OBS loopback (39 checks plus wire/subscription assertions). Evidence lives in ignored `local/audio-v8-hardware-proof` and `local/audio-v8-outer-{before,after}.json`. Flash SHA256s matched backups (OTA0, sequence 175); serial port released cleanly.
