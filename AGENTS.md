# NaFlexDeck

- Read README.md and docs/architecture.md. Before working on UI, read and apply docs/ui-principles.md in full. Before modifying C/C++, read agents/code_style.md and use Uncrustify 0.83.0_f with the checked-in profile.
- Use NaCBORUIforLVGL and NaWServer as independent dependencies. Product controls, styles, events and bindings belong in src/ui/project.json and compile with tools/encode-screen.mjs.
- Define theme colors in `src/ui/palette.json`, pair important states with a compact shape or label, and verify contrast on effective RGB565 backgrounds in every theme. [ADR-0002](docs/adr/0002-chat-status-colors.ru.md)
- The serialized display loop owns LVGL, ProjectService and DataRegistry. Network callbacks pass bounded, owned commands to it.
- Shared hardware requires ownership coordination and chip/MAC/partition verification before any serial access or flashing. Preserve NVS and the existing final 4 MiB project partition. No erase or formatting. Use standard shared SDK/toolchain locations.
- Keep credentials and device evidence in ignored files. Public docs use neutral examples. Keep full URLs with explicit ports and keep port 443 free.
- Preserve provenance and third-party licenses. Authored code is MIT. Do not commit or push unless requested.
