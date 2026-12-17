# ADR_20261217_docs: Documentation Genres, Naming, and Bilingual Rules

[Русский](ADR_20261217_docs_genres-and-naming.ru.md)

Status: **accepted**

In the context of `NaFlexDeck` accumulating Russian-only living guides with `.md` extensions (`docs/architecture.md`, `docs/obs.md`, `docs/audio-controls.md`, `docs/ui-principles.md`), numbered ADRs (`0001-...`, `0002-...`), mixed hardware validation logs inside guides, and an English-only `agents/code_style.md` without an explicit documentation contract, we decided to adopt the **NaBrIks documentation & ADR standard** (`agents/documentation.md`), separating documents by lifespan/genre, introducing a closed 8-zone vocabulary, and enforcing bilingual `.md`/`.ru.md` pairing under `docs/` and root `README`.

## Context

Previously, `NaFlexDeck/docs/` mixed:
- Living guides written in Russian under `.md` filenames (`architecture.md`, `obs.md`, `audio-controls.md`, `ui-principles.md`);
- Dated hardware/native verification logs embedded inside `obs.md` and `audio-controls.md`;
- Numbered Russian-only ADRs (`0001-panel-bindings.ru.md`, `0002-chat-status-colors.ru.md`);
- An exploratory universal-profiles survey (`universal-profiles.ru.md`).

Without explicit folder + prefix genres, bilingual stems, and separated verification logs, contributors and agents could not tell immutable historical audits or decisions from living specifications, and English readers had no parity with Russian documentation. Across the `NaBrIks` organization, `.github/docs/documentation-standard.md` and `NaSeqMen` established the unified lifespan-based layout with bilingual pairing.

## Decision

1. **Separate documentation by lifespan (genre) in both folder and prefix (`agents/documentation.md`):**
   - `agents/*.md` — authoritative agent rules synchronized with `HEAD` (**English only**).
   - `docs/adr/ADR_YYYYMMDD_<zone>_<short-name>(.ru).md` — **immutable** Architecture Decision Records; superseded decisions get a new ADR and a single `Superseded by ADR_...` line in the old record.
   - `docs/plans/PLAN_YYYYMMDD_<zone>_<short-name>(.ru).md` — mutable work plans with `in progress` / `closed` status.
   - `docs/ideas/IDEA_YYYYMMDD_<zone>_<short-name>(.ru).md` — early proposals, research notes, and exploration surveys.
   - `docs/reviews/REVIEW_YYYYMMDD_<zone>_<short-name>(.ru).md` — **immutable** point-in-time audits and hardware/native verification snapshots.
   - `docs/readme_<topic>(.ru).md` — living user/developer guides indexed in `docs/README(.ru).md`.
   - Same-day collisions append `-2`, `-3`, etc. (`YYYYMMDD-2`) checked across `git log --all`.
   - Never use `DESIGN` in filenames or genres.
2. **Closed `<zone>` vocabulary:** `panel`, `obs`, `ui`, `board`, `desktop`, `native`, `build`, `docs`.
3. **Bilingual rule:** Every human-facing file under `docs/` and root `README` has paired `<stem>.md` (EN) and `<stem>.ru.md` (RU) files with mutual top links. Asset provenance and license files (`docs/CC0-1.0.txt`, `src/ui/fonts/readme.md`, `src/ui/chat-icons/README.md`) remain beside their assets.
4. **History preservation & separation of historical logs:** Existing tracked docs are moved via `git mv` using their Git creation dates (`20261211`, `20261211-2`, `20261211-3` for `eb77cdb`), and dated verification/acceptance sections from `obs.md` and `audio-controls.md` are extracted into immutable `REVIEW_20261204_*` records while sanitizing personal local paths and local serial port names.

## Consequences

- Agents and contributors immediately distinguish immutable history (`ADR_`, `REVIEW_`) and early surveys (`IDEA_`) from living specifications (`agents/`, `docs/readme_*`).
- Every architectural decision, validation report, and user/developer guide is available in both English and Russian.
- Trade-off: authors must maintain both `.md` and `.ru.md` stems under `docs/` and check `git log --all` for same-day date collisions.

## Rejected Alternatives

- **Keep incremental numbered ADRs (`0001-...`) and mixed `.md` guides:** Rejected because sequential numbers collide across branches, Russian content under `.md` breaks language expectations, and embedded validation logs clutter living guides.
- **Keep `AGENTS.md` monolithic without `agents/`:** Rejected because architecture, UI/palette, code style, and documentation rules scale more cleanly in focused English-only files under `agents/`.
- **Leave dated hardware acceptance tables inside `readme_obs` and `readme_audio_controls`:** Rejected because point-in-time test snapshots are immutable historical evidence (`REVIEW_`), whereas guides must stay concise and current.
