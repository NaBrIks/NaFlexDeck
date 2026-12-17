# NaFlexDeck Documentation Layout

> **Authoritative (`STOP`):** If a change modifies behavior, contracts, or naming governed by this file, update the matching `agents/` specification in the same work before finishing.

NaFlexDeck follows the **NaBrIks documentation & ADR standard** (splitting documents by **lifespan / genre** rather than topic) with mandatory **bilingual pairing** (`.md` for English, `.ru.md` for Russian with identical base stems) across `docs/`.

The reasoning behind this layout lives in [`ADR_20261217_docs_genres-and-naming`](../docs/adr/ADR_20261217_docs_genres-and-naming.md).

## Folders and genres

| Path | Prefix | Language | Contents | Lifecycle |
|---|---|---|---|---|
| `agents/` | — | **English only** | Agent-facing rules: current architecture, UI constraints, C++ code style, documentation rules | Must match the code; a mismatch is a bug |
| `docs/adr/` | `ADR_` | `.md` (EN) + `.ru.md` (RU) | Architectural decisions: what was chosen and why, including rejected alternatives | **Never edited** once accepted |
| `docs/plans/` | `PLAN_` | `.md` (EN) + `.ru.md` (RU) | Active or historical work plans with an explicit status line | Edited while active, marked `closed` when done |
| `docs/ideas/` | `IDEA_` | `.md` (EN) + `.ru.md` (RU) | Early proposals, research surveys, and exploration notes | Become a `PLAN_` / `ADR_` or are retired |
| `docs/reviews/` | `REVIEW_` | `.md` (EN) + `.ru.md` (RU) | Point-in-time audits and hardware/native verification snapshots | **Never edited** once recorded |
| `docs/` | `readme_` | `.md` (EN) + `.ru.md` (RU) | Living user- and developer-facing guides (`docs/README.md` / `docs/README.ru.md` index) | Edited to stay accurate |

**Exceptions:** License texts (`docs/CC0-1.0.txt`, root `LICENSE`, `ADDITIONAL_PERMISSIONS.md`) and asset provenance files located beside third-party assets (`src/ui/fonts/readme.md`, `src/ui/fonts/OFL.txt`, `src/ui/chat-icons/README.md`, `src/ui/tabler/LICENSE`, `src/ui/tabler/UPSTREAM_COMMIT.txt`) remain in their asset or license paths.

## File naming format

Dated records (`docs/adr/`, `docs/plans/`, `docs/ideas/`, `docs/reviews/`) use:

```text
GENRE_YYYYMMDD_<zone>_<short-name>.md
GENRE_YYYYMMDD_<zone>_<short-name>.ru.md
```

- Same-day collision suffix: `YYYYMMDD-2`, `YYYYMMDD-3`, etc. Always check `git log --all` before choosing a date slot across branches.
- Two-to-four lowercase hyphenated words for `<short-name>`.
- Use `git mv` whenever renaming or moving tracked documentation so Git history survives.

## Closed `zone` list

Derived from `NaFlexDeck` subsystems and directory layout:

| Zone | Scope |
|---|---|
| `panel` | `Dock` runtime (`src/dock*.cpp`, `src/chat_snapshot.*`, `src/panel_settings.*`, `src/panel_probe.*`), `/ws` CBOR protocol, `NaSeqMen` integration, `/manage` HTTP API, profiles and bindings |
| `obs` | Direct `ObsController` (`src/obs.*`, `src/dock_obs.cpp`, `src/gain_scale.hpp`), `obs-websocket` client, `audio_evidence`, gain/meter control |
| `ui` | `src/ui/` projects and `palette.json`, `src/panel_palette.*`, custom LVGL widgets (`audio_meter`, `audio_fader`, `font_sample`), fonts/icons, `tools/encode-screen.mjs`, UI principles |
| `board` | Hardware board adapters (`src/boards/lcd7/*`), ESP32-S3 Wi-Fi/NVS (`src/network.*`, `NaWFstore`), `partitions.csv`, `sdkconfig.defaults`, flash/OTA constraints |
| `desktop` | .NET 11 desktop projects (`configuration/`, `agent/`, `editor/`, `plugins/NaFlexDeck.DesignerPlugin/`, `tests/NaFlexDeck.DesignerPlugin.Tests/`) |
| `native` | Windows native LVGL testbed, verification harnesses, and unit tests (`native/*`, `tools/panel-check.py`) |
| `build` | `platformio.ini`, `CMakeLists.txt`, `src/idf_component.yml`, `dependencies.lock`, `Publish-DesignerPlugin.ps1`, `uncrustify.cfg`, asset build scripts |
| `docs` | Documentation layout, bilingual pairing, `docs/README*.md`, `agents/documentation.md` |

A new zone is added only by updating this rule and [`ADR_20261217_docs_genres-and-naming`](../docs/adr/ADR_20261217_docs_genres-and-naming.md), never ad hoc.

## Rules that matter

1. **Never edit an accepted `ADR_` or a recorded `REVIEW_`.** If a decision changes, create a new `ADR_` that supersedes the old one and add a single status line in the old file pointing to the replacement (`Superseded by ADR_...`).
2. **Status** belongs only in `ADR_` (`accepted` / `proposed` / `superseded by ...`) and `PLAN_` (`in progress` / `closed`). Do not invent statuses for `IDEA_`, `REVIEW_`, or `readme_*`.
3. **Never use the word `DESIGN`** in filenames or document genres — separate intent (`ADR_`), current design reality (`agents/`, `readme_`), and work items (`PLAN_`).
4. **Bilingual `.md` / `.ru.md` pairing (`docs/` and root `README`):**
   - English uses `<stem>.md`; Russian uses `<stem>.ru.md` with the exact same base filename stem.
   - Include mutual English (`<stem>.md`) and Russian (`<stem>.ru.md`) language cross-links at the top of both files.
   - Update both language versions together and verify relative links after renames or edits.
5. **Agent rules stay English-only (`agents/`):** `agents/*.md` enters LLM prompts directly, so it stays strictly in English. Human-facing Russian guides belong in `docs/readme_<topic>.ru.md` paired with `docs/readme_<topic>.md`.
6. **Public repository hygiene:** Never include personal local filesystem paths, local serial port names, real device hardware IDs, private LAN topology, or credentials in committed documentation, fixtures, or examples. Keep private headers, profiles, `sdkconfig`, and build outputs outside Git (`../local/NaFlexDeck`, `../local/builds/NaFlexDeck`).
