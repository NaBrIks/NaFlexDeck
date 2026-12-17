# Mandatory UI Principles

[Русский](readme_ui_principles.ru.md)

This document defines the owner's unified UI standard shared across application projects and UI templates. Local `AGENTS.md` files point to this specification; project-specific UI rules refine it without weakening its requirements.

## Core Standard (2026-10-19)

Apply these rules whenever creating or modifying UI across projects without requiring repeated reminders. Generic advice about "modern pretty design" is never a reason to deviate.

Main goal: a dense, logical technical UI with minimal row height and rapid vertical visual comparison.

### Coherent Workspace Overview

- Group related workflow data needed to understand one object, state, or process on one compact screen instead of scattering sub-pages or tabs per metric, chart, table, or technical component.
- Place compared or related data side by side and visible simultaneously.
- Use available screen area efficiently; place shared headers, filters, period selectors, and actions once per overview.
- Open detailed breakdowns or zoomed views on explicit user request while preserving the overview.

### Tabular Structure & Fixed Positions

- Show homogeneous items as single-line rows in shared aligned columns with matching headers.
- Do not break vertical scanning with stacked cards, inline explanations, decorative blocks, or empty gaps.
- Keep independently compared parameters in separate columns or strictly aligned cell slots; neighboring text length, missing values, status, or live updates must never shift fields.
- On narrow screens, preserve comparison via horizontal scrolling or toggleable columns rather than auto-reflowing tables into multi-line cards.

### Numbers, Time, Codecs & Resolutions

- Right-align numbers and align decimals (`tabular-nums` / monospace for technical fields); hoist shared units into column headers.
- Align hours, minutes, seconds, and fractional seconds vertically using a uniform format (e.g., `HH:mm:ss`) and precision.
- Align codec tags (`H.264`, `H.265`) and `X × Y` resolution widths/heights separately with the `×` separator aligned vertically.
- Represent missing values uniformly while preserving column width; live numeric updates must never change column widths or row heights.

### Minimum Row Height

- Minimize vertical padding, margin, line-height, and spacing; keep buttons, inputs, icons, and counters compact (never inflate counters to heading size).
- Never auto-stack secondary captions, addresses, dates, or explanations beneath titles or statuses; prevent arbitrary wrapping from stretching rows.

### Color, Status, Labels & Details

- Use color on existing labels or values first before adding extra status pills, badges, capsules, or borders.
- Do not duplicate the same state simultaneously with colored text, icon, badge, and text label; when secondary clarity is needed, add one compact mark or short word without increasing row height.
- Move full state explanations, diagnostics, and long addresses into tooltips or explicit detail panels, keeping primary comparison columns visible without repeating redundant prefixes like `Source:` in every row.

### Zero Banners or Layout Jumps (Owner directive 2026-10-29)

- Never show auto-appearing banners, toast/snackbar notifications, or wide alert bars for errors, warnings, hints, or operation results (including success and API failures).
- Appearing, updating, or clearing a message must never change row height, panel sizes, button positions, scroll offsets, or overlap active data.
- Indicate brief status via existing element color or a compact indicator in a pre-allocated fixed slot; open full diagnostic text only on explicit user action (`ⓘ` / details button).
- Verification requirement: explicitly trigger both error and success paths during acceptance and compare geometry and scroll state before, during, and after clearing.

### Shared Styles & Templates

- Centralize sizes, spacing, typography, and colors through shared styles, tokens, and components.
- Avoid oversized counter cards, hero blocks, giant headings, decorative gradients, shadows, or gratuitous animations.
- For new or redesigned web/desktop UIs, start from the TechnicalShell template (`AGENTS.md`, `README.md`, UI rules, and `REQUIREMENTS.md`) and adapt tokens/palettes to the target platform rather than mechanically copying Razor/CSS.

### Visual Acceptance

After UI changes, inspect rendered screens across short/long labels, varying digit widths, decimals, missing values, states, codecs, and resolutions for vertical alignment, minimum height, absence of extra rows/badges, readability, and update stability. Build success alone never verifies UI correctness; report explicitly whenever visual inspection is unavailable.

### Self-Sufficient Action Icons (Owner directive 2026-10-29)

- Obvious standalone action icons (`ⓘ`, `×`/`✕`, `+`, delete, download) must not be styled as heavy bordered boxes, rectangular plates, or shadowed buttons.
- Preserve comfortable hit targets, accessible names, tooltips, and keyboard focus semantics (indicate hover/focus compactly via color or subtle underline while preserving error/success semantic colors).
- Keep standard borders/chrome for text action buttons, inputs, theme/density selectors, and full controls where appropriate.
