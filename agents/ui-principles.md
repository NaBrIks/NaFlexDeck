# NaFlexDeck UI & Palette Rules

> **Authoritative (`STOP`):** Mandatory summary for agent edits to `src/ui/` and desktop UI tools (`editor/`, `plugins/NaFlexDeck.DesignerPlugin/`). Full owner standard: [`readme_ui_principles.md`](../docs/readme_ui_principles.md). Palette decision record: [`ADR_20261211-2_ui_chat-status-colors.md`](../docs/adr/ADR_20261211-2_ui_chat-status-colors.md).

1. **Coherent, dense technical layout:** Group related workflow data on one compact screen, use aligned tabular positions with fixed numeric widths, minimize row height, and avoid decorative cards, hero blocks, or stacked secondary lines.
2. **Zero banners or layout jumps:** Never introduce auto-appearing toast/snackbar banners or alert bars that shift rows, panels, or scroll position. Surface brief status inline in a fixed slot or color; show verbose diagnostics only on explicit user action.
3. **Self-sufficient action icons:** Standalone obvious icons should not wear heavy outer frames or shadows while preserving clear hit targets, accessible names, and keyboard/focus feedback.
4. **Adaptive JSON authoring (`src/ui/project.json`):** Keep product screens, styles, events, and bindings in `src/ui/project.json` using adaptive LVGL Flex/Grid layout rather than hardcoded widget C++ branches. Compile and validate with `node tools/encode-screen.mjs` (<= 128 KiB CBOR).
5. **Semantic `$role` palette & RGB565 contrast (`src/ui/palette.json`):**
   - Never hardcode raw `#RRGGBB` hex literals in `src/ui/project.json`; use semantic `$role` tokens compiled into `src/ui/palette.generated.hpp`.
   - Maintain all four themes (`dark`, `light`, `cream`, `emerald`) and verify contrast on **effective RGB565 backgrounds** in both normal and pressed states (>= 4.5:1 for text, >= 3:1 for meaningful non-text marks).
   - Pair critical states (active, recording, attention, ready, working, offline) with a distinct shape, icon, or label in addition to color.
6. **Visual acceptance:** Run `naflexdeck_panel.exe --ui-check src/ui/project.cbor` (and inspect captured frames / `NaFlexDeck.DesignerPlugin.Tests` where applicable); a clean build alone never verifies UI layout or contrast.
