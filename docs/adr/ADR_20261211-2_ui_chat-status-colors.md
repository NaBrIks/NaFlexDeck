# ADR_20261211-2_ui: Color Schemes and Chat Status Distinguishability

[Русский](ADR_20261211-2_ui_chat-status-colors.ru.md)

**Status** — accepted 2026-12-09. Implemented in NaFlexDeck and deployed to LCD7.

## Problem

In the dark theme, the pastel-green ready-chat accent looked almost identical to regular light text. On light themes, several categories appeared equally dark. In the previous palette, contrast between the mint accent `#87E7B0` and light text `#E5EDF5` was **1.26:1**; in the cream theme, contrast between green `#185D38` and text `#3E3023` was **1.61:1**. Those numbers measured color separation against each other; readability acceptance also requires measuring text and icon contrast against their effective backgrounds.

Chat states are scanned at a glance, so small elements with similar luminance give a weak signal. Color perception also varies by viewer and ambient lighting; MedlinePlus notes red-green color vision deficiency affects roughly 1 in 12 males and 1 in 200 females of Northern European descent. [MedlinePlus Genetics](https://medlineplus.gov/genetics/condition/color-vision-deficiency/)

## Decision

Define semantic color roles separately for `dark`, `light`, `cream`, and `emerald` schemes so each role keeps its meaning across every theme. Ready replies and attention requests use dedicated row backgrounds. Status is encoded by both color and a compact mark in a fixed slot, keeping titles aligned in a single column. [Android Developers color role guidance](https://developer.android.com/design/ui/mobile/guides/styles/color)

| State | What the operator sees | Palette roles |
| --- | --- | --- |
| `ready` | Green left bar and tinted ready-row background | `chatReady`, `chatReadyRow` |
| `attention` | Amber question mark beside the source icon and amber row tint | `chatAttention`, `chatAttentionRow` |
| `working` | Cyan "Working" header region with source icons | `chatWorking` |
| `read` | Neutral row with outline source icon | `chatRead`, `chatRow` |

The application glyph indicates `source`; the bar and question mark indicate `state` and remain distinguishable in grayscale.

## Project Responsibilities

- **NaFlexDeck** owns the [palette](../../src/ui/palette.json) and [screen layout](../../src/ui/project.json). The encoder and runtime CBOR package deliver four color tables to the panel.
- **NaSeqMen** transmits `state` and `source` fields, and selects or reads active themes by ID. [Protocol and color schemes](../readme_architecture.md#color-schemes)
- **NaCBORUIforLVGL and LVGL** execute styles, selectors, and bindings. Reusable color selection and display verification guidance lives in `docs/readme_color_contrast.md` in `NaCBORUIforLVGL`. [NaCBORUIforLVGL Docs](https://github.com/NaBrIks/NaCBORUIforLVGL/tree/main/docs)

## References and Acceptance

We apply WCAG 2.2 targets adapted for LCD7: important states provide a shape or label alongside color, normal text contrast against its background is at least **4.5:1**, and meaningful non-text graphics reach at least **3:1** against adjacent backgrounds. [W3C 1.4.1 Use of Color](https://www.w3.org/WAI/WCAG22/Understanding/use-of-color.html) · [W3C 1.4.3 Contrast (Minimum)](https://www.w3.org/WAI/WCAG22/Understanding/contrast-minimum.html) · [W3C 1.4.11 Non-text Contrast](https://www.w3.org/WAI/WCAG22/Understanding/non-text-contrast.html)

The [LVGL testbed](../../native/ui_verify.cpp) extracts applied styles, quantizes colors to RGB565, and verifies text and mark contrast on both normal and pressed rows (and header background for the "Working" indicator), as well as mark shapes and title alignment. Visual acceptance includes native full-size frames and inspection on LCD7 at working brightness and lighting.

| Scheme | Text minimum | Mark minimum |
| --- | ---: | ---: |
| Light | 4.72:1 | 4.72:1 |
| Cream | 5.06:1 | 4.74:1 |
| Emerald | 5.52:1 | 5.29:1 |
| Dark | 4.61:1 | 4.61:1 |

The 2026-12-09 build passed 476 native testbed checks. Application flashing, runtime CBOR package swap, and stock palette restoration within a single NaSeqMen session were verified on LCD7. Values in the table were measured on the testbed using RGB565-quantized colors.

## Consequences

- Adding a new scheme requires defining every semantic role and re-verifying all foreground/background combinations; uniformly darkening an entire table can collapse state separation.
- Distinct mark shapes supplement color for color-vision deficiency while a fixed mark slot preserves row height and vertical title alignment.
- Colors, screens, and mark shapes update together in the NaFlexDeck runtime package; themes are selected by ID while the active package supplies concrete role values.
