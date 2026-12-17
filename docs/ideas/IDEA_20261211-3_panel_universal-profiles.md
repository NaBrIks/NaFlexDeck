# IDEA_20261211-3_panel: Universal Profiles in NaFlexDeck

[Русский](IDEA_20261211-3_panel_universal-profiles.ru.md)

Exploration survey from 2026-12-08. LCD7 currently exposes full-screen OBS and chat tabs with shared bottom navigation: OBS is controlled directly while NaSeqMen delivers chat notifications. USB key sending is planned as an extension. Button caption, highlight, and press action receive independent bindings, and switching from the panel, web UI, or NaSeqMen selects a complete saved bundle of assignments. The decision, rejected alternatives, and two-repo plan are captured in [`ADR_20261211_panel`](../adr/ADR_20261211_panel_independent-bindings.md).

## Where the Current Boundary Sits

The board already supports selecting built-in "Studio" and "Desk" profiles, synchronizing selection with NaSeqMen, the notifications channel, the embedded OBS client, shared `DataRegistry`, and CBOR project loading. Two profile IDs and available channels are compiled into firmware. The desktop agent sends button IDs, one status line, and one 0–100 slider; incoming UI packages open as an in-memory preview, and fader control looks up widgets by names such as `input0-gain`. Full profile replacement requires switching the entire project with its navigation, data sources, and bindings. [Current protocol](../readme_architecture.md) · [Project loading](../../src/dock.cpp) · [Navigation and faders](../../src/dock_obs.cpp)

## Screen, Profile, and Driver

| Part | Responsibility |
| --- | --- |
| Screen | Components, styling, standard bindings, input, and page transitions in the active project; two widgets may bind to the same channel. |
| Profile | Named channels and actions, types, ranges, units, connection references, and mapping channels to driver capabilities; credentials remain in device settings. |
| Board driver | Implements protocol, publishes available states, and runs actions; firmware reports available drivers, widgets, and limits to the editor. |
| NaFlexDeck module in NaSeqMen | Exposes active-profile events, values, and actions to the graph so the user wires applications and links visually. |

Core data types are event, boolean, number, text, and bounded item collections with stable IDs. Buttons support press, release, dynamic caption, and highlight; faders expose setpoint and separate confirmed value; meters consume incoming measurements. Prebuilt button, fader, and meter presets expand into named instances in the editor and are type-checked before activation. Mutable runtime collections declare item schema and capacity ahead of time.

Device telemetry (such as IP and Wi-Fi RSSI) is available to any profile. Meter values can update with the latest sample while actions preserve order. Confirmed OBS or MQTT states update the display without re-sending commands. Each driver reports source availability independently; losing PC connectivity leaves autonomous OBS functions working whenever OBS is reachable.

## Configuration and Switching

Both the web UI and the NaSeqMen editor can act as clients of one panel management API. A client first queries board model, display size/type, interface versions, available drivers, capabilities, limits, and active profile, then offers compatible bindings (e.g., keycodes for HID, address/type for OSC, port direction/type for NaSeqMen graphs).

When a client uploads a package, the board validates the schema, resources, pages, and bindings. Installed profiles can be selected from a panel button, the web UI, or NaSeqMen, with the board reporting actual ID, package revision, and activation generation. Remote switches pass the expected generation and receive actual state on conflict. On reboot, the last successfully committed activation is restored while adhering to the shared `project` flash partition contract and space reserve. Profile management is logically separate from live button/meter traffic, though both can share one authenticated connection.

## Drivers in Firmware

| Driver | Capability | Phase |
| --- | --- | --- |
| OBS WebSocket | Scenes, recording, faders, meters, and confirmed state directly from OBS | Migrate existing driver onto profile contract |
| NaSeqMen | Bidirectional named data and events between PC graph and panel | First new connection |
| USB HID | Keyboard and media keys; application state highlight requires a feedback source | Base USB driver |
| OSC | Addressable LAN commands and measurements for audio/stage tools; addresses/types set by profile | First studio candidate. [OSC Spec](https://opensoundcontrol.stanford.edu/spec-1_0.html) · [REAPER](https://www.reaper.fm/sdk/osc/osc.php) |
| MQTT | Broker link for sensors, relays, and automation with separate command/state/availability topics | Automation candidate. [OASIS MQTT](https://docs.oasis-open.org/mqtt/mqtt/v5.0/mqtt-v5.0.html) · [Home Assistant](https://www.home-assistant.io/integrations/switch.mqtt/) |
| USB MIDI | Notes for keys and Control Change for DAW faders; feedback when app emits MIDI | Test alongside HID on LCD7. [MIDI Association](https://midi.org/midi-1-0-control-change-messages) · [ESP32-S3 USB & shared Serial/JTAG PHY](https://docs.espressif.com/projects/esp-idf/en/latest/esp32s3/api-reference/peripherals/usb_device.html) |

Drivers live in firmware while connections are instantiated by profile. Flash/RAM budgets and concurrent driver behavior remain to be measured on LCD7. Users will compose new graphs and combinations of built-in protocols themselves; adding a new on-device protocol requires firmware, whereas adding another PC app only requires a NaSeqMen plugin.

## Ecosystem Reference Points

- Elgato Stream Deck combines layout and actions in a profile and lets integrations update individual key titles — a fitting model for completed-chat names. [Profiles](https://docs.elgato.com/streamdeck/sdk/guides/profiles/) · [Keys](https://docs.elgato.com/streamdeck/sdk/guides/keys/)
- Bitfocus Companion binds module actions and feedback styling to buttons separately; for studios already running Companion, registering the panel as a Companion Satellite is another viable integration path. [Actions](https://companion.free/user-guide/v4.2/config/buttons/creating/actions/) · [Feedbacks](https://companion.free/user-guide/v4.2/config/buttons/creating/feedbacks/) · [Satellite API](https://companion.free/for-developers/Satellite-API/)
- TouchOSC separates send and receive targets per control, preserving natural fader feedback behavior. [OSC in TouchOSC](https://hexler.net/touchosc/manual/editor-messages-osc)

## End-to-End "Chat Completed" Flow

1. A PC app adapter receives a completion event (for Codex, a turn within a thread) and the graph selects which completions reach the panel.
2. The module sends the panel current items with event ID and title while the adapter maps event IDs to open targets, so two identically named rows still open distinct chats.
3. The panel shows the title in the profile's list slot; pressing sends the displayed item's ID (and mid-gesture list updates either preserve the pressed target or cancel safely).
4. The adapter opens the concrete thread and reports available status; failures keep the item available, and request acceptance alone does not imply the human read the thread.
5. On reconnect, the module explicitly requests current notifications from the source; duplicate event IDs do not create duplicate rows and reconnect never replays old presses. Unread state belongs to the source/adapter while NaSeqMen stays a router ([NaSeqMen R02](https://github.com/NaBrIks/NaSeqMen/blob/main/REQUIREMENTS.md)).

Codex documents external `notify` hooks with `agent-turn-complete`, `thread-id`, and `turn-id`, and its App Server exposes `turn/completed` with final status; the Windows Codex client also registers the `codex://threads/<thread-id>` URI scheme. End-to-end acceptance must verify event emission, title extraction, and tab activation on real Desktop chats while keeping only label, ID, and action on the panel. [Codex Notifications](https://developers.openai.com/codex/config-advanced/#notifications) · [Codex App Server](https://developers.openai.com/codex/app-server)

## How to Verify Universality

On a single firmware build, sequentially activate the current OBS profile and a NaSeqMen profile with two independently addressed controls and two arbitrarily named pages, then load a mixed profile combining OBS recording with two identically titled notifications. Verify one-tap opening of each chat, updates across two views of one channel after widget renames, profile switching from web and NaSeqMen, rejection of incompatible drivers, persistence across reboot, and zero replayed `StartRecord` on reconnect.
