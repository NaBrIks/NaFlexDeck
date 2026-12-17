# Audio Meter and Controls

[Русский](readme_audio_controls.ru.md)

Builds and validation outputs live in `../local/builds/NaFlexDeck`, and persistent local settings live in `../local/NaFlexDeck`. Historical hardware acceptance logs are archived in `docs/reviews/`.

## Implemented Components in NaFlexDeck

`audio:meter` is a native extension registered through `NaCBORUIforLVGL` `WidgetRegistry`. Geometry, colors, labels, faders, and actions live in the JSON project; the widget itself has no OBS, network, or Wi-Fi dependencies. Implementation and math are authored independently under MIT; `src/ui/audio_meter.catalog.json` matches `audio_meter_catalog()` in C++.

Core properties: `orientation` (`0` horizontal, `1` vertical), `labels` (numbers on/off), `decay` (hundredths of dB/s). `reading` takes `[sequence, channelCount (0..2), ...]` with RMS/peak/input peak per channel in hundredths of dB (`0` channels = unavailable; `−100 dB` = silence, distinct from disconnect; duplicate `sequence` does not refresh sample age).

| Behavior | Current parameter |
| --- | --- |
| Scale | −60…0 dBFS, ticks and numbers configured by separate arrays |
| Zones | Green up to −20, yellow up to −9, red up to 0 dBFS |
| Peak attack | Instant |
| Peak decay | 23.53 dB/s, configurable independently of packet rate |
| RMS | Exponential integration, 300 ms time constant |
| Peak / input peak hold | 20 seconds / 1 second |
| Clipping | 0 dBFS threshold, 1 second hold |
| Missing data | Sample turns unknown after 500 ms |
| UI timer | 33 ms; paused when widget is hidden |

Colors use standard `MAIN`/`INDICATOR`/`SELECTED`/`KNOB` styles (styled after OBS Yami). The VU model is self-contained and does not claim bit-exact parity with internal OBS float integration.

Fader and Mute sit side by side in a compact strip. The main knob tracks the local target, while a separate shadow slider and numeric readout reflect confirmed OBS gain. Dragging is never blocked by pending requests: one request is in flight and only the latest pending value is retained. Failed writes reconcile back to confirmed state after finger release.

While the stock OBS slider stops at 0 dB, OBS API supports up to +26 dB; NaFlexDeck preserves external positive gain without sending an automatic reset.

`audio:fader` extends the LVGL slider, separating physical positions `0…1000` from the dB range. Below 0 dB it applies the OBS log curve `db = 6 − 102 × exp(−p × ln(17))`, continuing linearly above 0 dB with a continuous derivative, then normalizes over the configured range. Default range is −96…0 dB with exact silence (`inputVolumeMul: 0`) at the minimum when `silence_at_min: true` (distinct from finite −100 dB). On the Audio screen, the upper limit switches between 0 and +6 dB. `minimum_db`, `maximum_db`, and atomic `range` take tenths of a dB:

```json
{
  "type": "audio:fader",
  "props": {"range": [-960, 0], "silence_at_min": true},
  "bindings": [
    {"method": "minimum_db", "value": {"source": "settings.audio", "path": ["minimum"]}},
    {"method": "maximum_db", "value": {"source": "settings.audio", "path": ["maximum"]}}
  ]
}
```

The zero mark uses `SELECTED` line styling; cold/warm knob states use `KNOB` `USER_1`/`USER_2` styles defined in JSON.

## Ticks, Digits, and Screens

`obs_14` and `obs_20` are pre-rasterized 4 bpp uncompressed Roboto Mono Regular LVGL fonts with Cyrillic support; `obs_digits_32` covers ASCII `0x20…0x5a` for large scene numbers and studio tally; `Montserrat` 14/20 remain Latin-only. The Fonts page embeds `font:sample` with TinyTTF scaling (`8…48 px`) for Roboto Mono (disposed on page/family exit), pre-rasterized Montserrat 14/20, and integer `×1…×3` bitmap digits.

Every screen shares a 30 px top bar with a 58×26 px OBS link pill, IPv4, and RSSI in dBm (polled on CPU1 every 5 ms by default, read atomically by UI without calling Wi-Fi SDK from LVGL).

Default meter scale numbers render via built-in 1 bpp 5×7 bitmap digits (`numbers_mode`: `0` off, `1` bitmap, `2` `MAIN` font; `bitmap_scale`: `1…3`). `ticks` (up to 32) and `numbers` (up to 16) accept explicit arrays in −60…0 dBFS.

The four equal bottom tabs are Console (`console`, entry), Audio (`audio`), Info, and Fonts. Tally rules live in [readme_obs.md](readme_obs.md#studio-tally-and-recording-timer). Audio shows the full inventory (up to 16 inputs) with seven left-side display toggles (`faders`, `meters`, `mute`, `gain`, `numbers`, `×1/×2/×3`, `0/+6`), while Console keeps only inputs with non-zero `audio_evidence` and moves the shared numeric scale to the right edge. Transport keys share a 272×56 px capsule (Record 80×56 px, others 64×56 px) styled purely in JSON.

## Displayed Source Selection

`GetInputList.inputKindCaps` reports audio capability, not active audio capture (`window_capture` and `game_capture` keep `AUDIO` capability with `capture_audio` off). Merging `GetInputSettings` over `GetInputDefaultSettings` excludes confirmed-off built-in captures while keeping inventory order identical across pages via `audio_evidence`:

| Value | Basis |
| --- | --- |
| `0` / Unconfirmed | Mixed video/audio source without confirmed audio yet |
| `1` / Declared | Audio source without `VIDEO` capability |
| `2` / Configured | Audio capture explicitly enabled in confirmed settings |
| `3` / Observed | Valid channels received in `InputVolumeMeters` (including zero levels) |

Console hides missing inputs and `audio_evidence == 0`; Audio renders all existing inventory rows, styling unconfirmed inputs grey while keeping fader and Mute active for staging. `active_known`, `active`, `showing` mirror `GetSourceActive.videoActive`/`videoShowing` only. References: [OBS 33.0.1 window capture](https://github.com/obsproject/obs-studio/blob/33.0.1/plugins/win-capture/window-capture.c#L193-L215), [audio helpers](https://github.com/obsproject/obs-studio/blob/33.0.1/plugins/win-capture/audio-helpers.c#L22-L64), and [AudioMixer](https://github.com/obsproject/obs-studio/blob/33.0.1/frontend/widgets/AudioMixer.cpp#L445-L501).

## Standard JSON Bindings and Local UI State

Display toggles and font controls use standard `events.write`, expressions, and bindings in `src/ui/project.json` backed by `src/dock_ui_state.cpp` (no per-button C++ handlers):

```json
{
  "event": "clicked",
  "write": {"source": "ui.audio", "path": ["faders"]},
  "value": {"op": "not", "args": [{"source": "ui.audio", "path": ["faders"]}]}
}
```

`ui.audio` holds 8 RAM-only fields (`faders`, `meters`, `mute`, `gain`, `numbers`, `bitmap_scale`, `minimum_db`, `maximum_db`), and `ui.fonts` holds 3 fields (`family`, `size`, `scale`). Writing them does not touch NVS, Wi-Fi, or OBS.

## Reception and Diagnostics

OBS emits `InputVolumeMeters` every 50 ms (post-gain/mute RMS & peak, pre-gain/mute input peak). The network owner keeps the peak maximum per read window without queuing every event, while UI reads and resets windows at up to 30 Hz. Info displays full-message RX/TX rates, payload KiB/s, RTT, UI poll rate, last file path, and Refresh. Note: `obs-websocket` emits sample-peak data rather than true-peak (dBTP).

## Proposed Shared Component Split

Base widget: standalone meter with orientation and scale; fader (desired/confirmed), Mute, and Audio Monitoring compose independently via JSON without forcing hidden controls. Audio Monitoring has three OBS states (Off, Monitor Only, Monitor and Output) and remains separate from Mute. When upstreaming the widget to `NaCBORUIforLVGL`, keep neutral names and scalar/tuple bindings while keeping OBS request IDs and commands in `NaFlexDeck`.

## Proposals for NaWServer

1. Opt-in `trySendCopy` (`Accepted` vs `WouldBlock` without disconnecting, preserving `QueueFull` semantics on `send()`).
2. Queue-pressure snapshot (messages, bytes, used/free budget) for MCU polling.
3. Aligned message/payload RX/TX counters across server and WSClient.
4. Separate incoming vs outgoing message and TX-pool limits (avoiding oversized TX buffers when sending 4 KiB screenshots alongside 96+ KiB incoming projects).
5. Preserve `SO_ERROR` socket error codes on `POLLERR`.

These are API proposals; `NaWServer` was not modified here, and outgoing `WSClient` sends bounded frames synchronously without the server queue.

## Verification History

Dated native checks and LCD7 hardware acceptance reports (`v2`, `v8`, `v9`, `v10` from 2026-11-23 and the 2026-12-04 pre-publication audit) live in immutable review snapshots:

- [REVIEW_20261204-2_ui_audio-controls-acceptance](reviews/REVIEW_20261204-2_ui_audio-controls-acceptance.md) — detailed acceptance for audio meters, faders, and multi-screen layouts.
- [REVIEW_20261204_obs_hardware-validation](reviews/REVIEW_20261204_obs_hardware-validation.md) — OBS console summary and 2026-12-04 pre-publication audit.
