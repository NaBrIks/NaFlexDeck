# ADR_20261211_panel: Independent Bindings and Shared NaFlexDeck Profile Selection

[Русский](ADR_20261211_panel_independent-bindings.ru.md)

**Status** — proposed decision from 2026-12-08. Current firmware state and market survey are collected in the [universal-profiles survey](../ideas/IDEA_20261211-3_panel_universal-profiles.md). The companion plan in the NaSeqMen repository is `docs/plans/PLAN_20261209_plugins_naflexdeck-integration.md`. It defines the node-instance port contract and pre-Deploy graph validation. This ADR defines board behavior and observable protocol outcomes.

## Context and Decision

The operator needs OBS recording, music-software control, and notifications from other applications on one screen. At the same time, part of the functionality must keep working when NaSeqMen is disconnected. Supported protocols and widgets are fixed at firmware build time, while application channel names, appearance, and per-control assignments belong to the profile author.

**A profile selects a bundle of screens and bindings. The route is assigned per control event or widget property.** Multiple drivers and multiple named connections may run concurrently within declared board resources. Navigating between pages of one profile preserves its connections. Switching profiles is a separate local device action.

Example of a mixed "Studio" profile:

| Element and binding | Source or target | What the operator sees |
| --- | --- | --- |
| "Start Take" button, press | Profile action → NaSeqMen → selected PC flow | Pressing starts take preparation |
| Same button, highlight | Confirmed recording state → direct OBS connection | Button lights up even when recording started in OBS with the mouse |
| Same button, caption | Text "take name" → from software via NaSeqMen | Label updates with the active take |
| Synth fader, move | Numeric setpoint → on-board USB MIDI | Works with NaSeqMen closed; shadow indicator available if feedback exists |
| "Editing" button, press | Local panel action "select installed profile" | Panel opens the profile and notifies connected clients |

Each event is assigned one explicit executor. If the operator needs a three-step sequence, the button triggers one graph action where the full sequence is visible. Two available paths to OBS never emit a duplicate command and never fail over silently on network error. Inbound state routing is independent of outbound action routing. The recording state on the button above confirms recording only, not the success of the entire flow.

## Where Protocols Execute

| Task | Direct route | PC route |
| --- | --- | --- |
| OBS recording or scenes | Board → built-in OBS WebSocket → OBS | Board → NaFlexDeck channel → graph → NaSeqMen OBS module |
| Music button or fader | Board acts as a USB MIDI device sending Note or Control Change to host | Board sends typed event or number → graph → separate MIDI module picks port and message |
| Play/Pause, volume | USB HID Consumer Control; USB HID Keyboard for keys/chords | Graph action → target PC module |
| Task lists and completed chats | Profile renders collection via standard bindings | Application adapter receives events and opens items; panel module carries IDs, titles, and selection |

The initial end-to-end scope implements direct OBS, the NaFlexDeck panel module in NaSeqMen, and a dedicated Codex chat adapter. Direct USB HID/MIDI and a NaSeqMen MIDI module are designed as extensions. Across NaSeqMen, the board–PC link always uses one typed-channel NaFlexDeck protocol; target protocol conversion lives in the graph's endpoint module. Direct routes do not require a running NaSeqMen instance. Before enabling USB on the shared LCD7, device mode and diagnostics availability must be verified on its physical connector given the shared internal USB-OTG / Serial-JTAG PHY. [USB ESP32-S3](https://docs.espressif.com/projects/esp-idf/en/latest/esp32s3/api-reference/peripherals/usb_device.html)

**Musical controller possibilities.** An assignable MIDI controller for a DAW or DJ app is a natural fit for Notes and CC: profiles define channel, number, range, and optional feedback. For studio-console integration with transport, tracks, and labels, a dedicated Mackie Control (MCU) adapter over MIDI is a future candidate. Devices such as Behringer X-TOUCH ONE list standard MIDI, Mackie Control, and HUI separately; any future MCU support requires dedicated compatibility checks per target application. [MIDI Association](https://midi.org/summary-of-midi-1-0-messages) · [USB HID Consumer](https://www.usb.org/sites/default/files/hut1_5.pdf) · [Mixxx](https://manual.mixxx.org/2.5/en/chapters/controlling_mixxx.html) · [Behringer X-TOUCH ONE](https://www.behringer.com/en/products/0808-AAG)

## Catalogs and Screen Authoring

The board catalog declares firmware build capabilities, limits, and widgets. The profile catalog describes named properties, events, and actions with stable IDs, types, directions, and constraints (units/ranges for numbers, item schema/key/capacity for lists). Display labels are editable separately from IDs. Incompatible directions, types, or routes are rejected before activation. Applying an inbound value update never re-triggers an outbound action. Losing a source marks dependent fields unavailable or stale while local actions and healthy sources keep working.

NaCBORUI Designer and AI agents consume the same descriptors and produce standard nodes and bindings. NaCBORUI handles rendering, types, bindings, and validation. Designer exposes a NaFlexDeck preset kit (multi-binding button, desired/confirmed fader, meter, label, status indicator, bounded list) that expands into editable standard elements so users can also build, validate, and save projects manually without AI. The NaSeqMen graph editor manages PC-side connections. [NaCBORUI Designer](https://github.com/NaBrIks/NaCBORUIforLVGL/tree/main/tools/designer/App)

W3C WoT Thing Description provides a useful property/action/event model, and OSCQuery inspires publishing addresses, types, directions, and ranges so editors suggest matching controls (as used with real OSC devices in VDMX). NaFlexDeck already has typed `DataRegistry`, CBOR codecs, and WebSocket transport; adopting these concepts does not require JSON-LD or an OSCQuery server. [W3C WoT TD 1.1](https://www.w3.org/TR/wot-thing-description11/#interactionaffordance) · [OSCQuery in VDMX](https://docs.vidvox.net/vdmx/vdmx_oscquery)

## Switching and Offline Behavior

The board owns the authoritative active profile. Panel buttons, NaSeqMen, and the web client invoke the same profile-manager operation. Control messages distinguish device ID, profile ID, package revision, and activation generation (separating even `A → B → A` transitions within one session; reboot starts a new session).

| Situation | Behavior |
| --- | --- |
| Package upload | Validate resources, all pages, and binding contracts first; store via shared storage rules keeping the previous valid version. Upload alone does not switch the active panel. |
| Selection from board or PC | Request targets the expected active generation. On success the board returns and broadcasts actual state. Concurrent losers receive a conflict with current state; duplicate processed requests are idempotent. |
| Held key on switch | End active gesture ownership and release sent HID/MIDI presses while the old executor is active. Stale responses, releases, or commands from an older generation do not affect the new profile. |
| NaSeqMen disconnected | Installed profiles, page navigation, and direct drivers remain usable; PC-backed bindings show unavailable. Active OBS recording continues across page or profile switches. |
| Reconnect | Client explicitly reads active profile and catalog, verifying configured IDs and types. Missing channels are marked unavailable; positional fallback and replaying one-shot actions are forbidden. |
| Reboot or write failure | Restore last committed activation; failed preparation preserves the previous profile. Package acceptance, selection request, and completed activation are distinct in replies. |

Synchronization targets the active profile. Local draft editing in Designer keeps its normal workflow, and reading a board profile does not mutate a deployed NaSeqMen graph. Graph nodes bind to a device instance and stable channel ID with type checking; profile selection actions and actual switch events are separate.

Graph channel addresses combine `deviceId + profileId + channelId`. Package revision validates the contract, while generation guards against stale in-flight messages (for example, switching from "Studio" to "Editing" invalidates old `start` actions even if "Editing" also has a `start` channel of the same type; returning to "Studio" restores the link after contract verification). Profile read/select operations target the board itself, and the editor checks channel scope before Deploy.

## Ten Chats on the Touchscreen

The proposed preset allocates a compact top row for working-chat indicators. Titles and large touch targets appear in the scrollable list below once a turn completes or needs user attention. In a mixed profile the list keeps fixed bounds so recording buttons and faders never shift under the finger. Animating working indicators is an optional preset feature whose cost must be measured on LCD7.

The PC adapter owns task state. To count working chats accurately, it must receive start and completion events or poll active tasks; completion-only hooks show finished items without an authoritative active list. Codex adapter checks client type and event scope; opening targets and title formatting stay in the adapter while the panel consumes typed fields and IDs. Touch press locks the target event ID and deduplicates by ID so list updates or removals under the finger never open the wrong chat. Request acceptance is distinct from confirmed user viewing.

Ten pre-created row slots with standard indexed bindings suffice for initial verification; full dynamic repeaters belong in the shared UI library only if other screens need them. All ten completions remain accessible via scroll without button banks. On reconnect the graph requests a fresh snapshot from the owning adapter, matching [NaSeqMen Requirement R02](https://github.com/NaBrIks/NaSeqMen/blob/main/REQUIREMENTS.md).

## Rationale

| Alternative considered | Why another solution was chosen |
| --- | --- |
| Single driver per profile or per button | Prevents independent assignment of action, label, and feedback state. |
| Fixed bank of numbered registers | Reserves resources before selection and breaks semantics on reorder; named channels are bounded by board capabilities, type-checked, and equally fast via presets. |
| Route every command through PC | Makes basic OBS and USB controls depend on NaSeqMen. |
| Embed every endpoint protocol in firmware | Every Windows integration would require a firmware release; a single graph channel decouples PC software growth from ESP32 firmware. |
| Automatic failover to secondary route on timeout | Could double-execute toggles (e.g., Mute twice) when an acknowledgement is lost; routes and unavailability must stay explicit. |

## Milestones and Acceptance

1. **Shared contract:** Agree on device/channel identity, catalog schema, data/control messages, session identity, and error semantics with shared cross-repo fixtures.
2. **NaFlexDeck:** Activate full selected project, allow manifest-defined transitions, migrate OBS/fader controls to standard bindings without widget ID lookups, and support direct OBS + local actions + NaSeqMen.
3. **NaSeqMen:** Dedicated device plugin with instance/type/channel selection, explicit state read and profile selection, plus Codex adapter (and planned independent MIDI module). New screens require no graph-core edits.
4. **Designer:** Live or saved board catalog, manual binding selection, presets, and identical output for manual and AI editing (offline design against saved catalog, hardware capability check on install).
5. **Acceptance:** One binary opening two arbitrarily named pages sharing one channel after widget ID renames; one button with three independent bindings and zero double-commands; direct OBS with PC offline; concurrent profile-selection race; offline switch and reconnect; ten chats with simultaneous completions, identical titles, and mid-gesture list updates; USB press/release on profile switch and real DAW feedback.

Changes to `NaWServer` are not currently justified: reusable networking stays in `NaWServer` and profile rules stay in `NaFlexDeck`. Implementation must separately measure memory and refresh budgets and verify shared flash preservation and USB coexistence on the target board.
