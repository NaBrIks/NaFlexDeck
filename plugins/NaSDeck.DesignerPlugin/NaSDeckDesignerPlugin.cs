// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Oleg Kozhevnikov
using NaCBORUI.Designer.Abstractions;
using NaSDeck.Configuration;
using SPLA.Domain.Interfaces;

namespace NaSDeck.DesignerPlugin;

/// <summary>
/// NaSDeck product plugin for NaCBORUIDesigner: resolution-agnostic authoring guidelines,
/// semantic RGB565 palette contrast tools, adaptive Flex/Grid control presets, and Razor tabs.
/// </summary>
public sealed class NaSDeckDesignerPlugin : IDesignerPlugin
{
    internal static string ReadEmbeddedAsset(string logicalName)
    {
        var assembly = typeof(NaSDeckDesignerPlugin).Assembly;
        using var stream = assembly.GetManifestResourceStream(logicalName)
            ?? throw new InvalidOperationException($"Missing embedded NaSDeck asset: {logicalName}.");
        using var reader = new StreamReader(stream);
        return reader.ReadToEnd();
    }

    internal static NaSDeckPalette LoadDefaultPalette() =>
        NaSDeckPalette.Parse(ReadEmbeddedAsset("NaSDeck.DesignerPlugin.Assets.palette.json"));

    public string Id => "nasdeck";
    public string DisplayName => "NaSDeck Touch Deck";
    public string Version => "0.1.0";

    public string GetSystemPromptAddendum() => """
        ## NaSDeck Universal Touch Deck Guidelines

        - **Resolution-agnostic layout:** NaSDeck is a universal touch-deck firmware, not tied to a single display size. Always build screens with adaptive LVGL Flex/Grid layouts (`flex_grow`, percentage widths/heights, `LV_SIZE_CONTENT`), never hardcoded pixel coordinates for one display.
        - **Semantic palette roles (`$role`):** For all color properties (`bg_color`, `border_color`, `text_color`, `recolor`, `line_color`), use semantic `$role` references from `palette.json` (e.g. `$canvas`, `$surface`, `$control`, `$pressed`, `$text`, `$textBright`, `$textDim`, `$focus`, `$chatRow`, `$chatReady`, `$chatWorking`, `$chatAttention`), NOT raw `#RRGGBB` hex literals.
        - **RGB565 contrast & state redundancy:** Verify text and icon contrast across all 4 themes (`dark`, `light`, `cream`, `emerald`) in both normal and pressed states using `nasdeck_check_rgb565_contrast`. Pair critical states (active/recording/attention/offline) with an icon, border, or text label, not color alone.
        - **Custom widgets & channels:** Inspect `audio:fader` (0..1000 normalized gain) and `audio:meter` via `nasdeck_get_custom_widgets`. Standard NaSDeck bindings/actions include `dock.press`, `dock.offline`, `dock.status`, `ui.screen`, `obs.*`, and `NaSeqMen` channels within the 128 KiB CBOR project budget.
        """;

    public IReadOnlyList<DesignerControlPreset> GetControlPresets() =>
    [
        new(
            "nasdeck.dock-action-button",
            "Кнопка пульта (Flex)",
            "Управление",
            "Адаптивная кнопка с действием dock.press, семантическими ролями $control/$pressed и подписью.",
            """
            {
              "id": "btn-action",
              "type": "button",
              "style": { "flex_grow": 1, "min_height": 56, "radius": 10, "bg_color": "$control", "bg_opa": 255, "border_width": 1, "border_color": "$border", "layout": "LV_LAYOUT_FLEX", "flex_flow": "LV_FLEX_FLOW_COLUMN", "flex_main_place": "LV_FLEX_ALIGN_CENTER", "flex_cross_place": "LV_FLEX_ALIGN_CENTER", "pad_all": 8 },
              "events": [{ "event": "clicked", "action": "dock.press", "args": { "literal": "action-id" } }],
              "children": [{ "id": "action-id-label", "type": "label", "props": { "text": "Действие" }, "style": { "text_color": "$text" } }]
            }
            """),
        new(
            "nasdeck.obs-transport-capsule",
            "Капсула транспорта OBS",
            "OBS Studio",
            "Сгруппированная панель Record / Pause / Stop / Studio Mode в единой капсуле с ролями палитры.",
            """
            {
              "id": "obs-transport",
              "type": "obj",
              "style": { "width": "100%", "height": 56, "radius": 12, "clip_corner": true, "bg_color": "$toolbar", "bg_opa": 255, "border_width": 1, "border_color": "$border", "layout": "LV_LAYOUT_FLEX", "flex_flow": "LV_FLEX_FLOW_ROW", "pad_all": 0, "pad_column": 0 },
              "children": [
                { "id": "rec", "type": "button", "style": { "flex_grow": 1, "height": "100%", "radius": 0, "bg_color": "$recordBg", "bg_opa": 255 }, "events": [{ "event": "clicked", "action": "dock.press", "args": { "literal": "record" } }], "children": [{ "id": "rec-label", "type": "label", "props": { "text": "REC" }, "style": { "text_color": "$recordText" } }] },
                { "id": "stop", "type": "button", "style": { "flex_grow": 1, "height": "100%", "radius": 0, "bg_color": "$control", "bg_opa": 255 }, "events": [{ "event": "clicked", "action": "dock.press", "args": { "literal": "stop" } }], "children": [{ "id": "stop-label", "type": "label", "props": { "text": "STOP" }, "style": { "text_color": "$text" } }] }
              ]
            }
            """),
        new(
            "nasdeck.audio-channel-strip",
            "Аудиоканал (Fader + Meter)",
            "Звук",
            "Вертикальный адаптивный стрип с кастомными виджетами audio:fader и audio:meter.",
            """
            {
              "id": "audio-strip-1",
              "type": "obj",
              "style": { "flex_grow": 1, "height": "100%", "bg_color": "$surface", "bg_opa": 255, "radius": 10, "pad_all": 8, "layout": "LV_LAYOUT_FLEX", "flex_flow": "LV_FLEX_FLOW_COLUMN", "pad_row": 6 },
              "children": [
                { "id": "audio-title", "type": "label", "props": { "text": "Mic" }, "style": { "text_color": "$textBright" } },
                { "id": "audio-fader", "type": "audio:fader", "props": { "orientation": 1, "minimum_db": -960, "maximum_db": 0 }, "style": { "flex_grow": 1, "width": "100%" } },
                { "id": "audio-meter", "type": "audio:meter", "props": { "orientation": 1 }, "style": { "width": 20, "flex_grow": 1 } }
              ]
            }
            """),
        new(
            "nasdeck.notifications-scroll-list",
            "Список чатов / уведомлений",
            "NaSeqMen",
            "Прокручиваемый контейнер для уведомлений с контрастными статусами $chatRow/$chatReady/$chatAttention.",
            """
            {
              "id": "notifications-list",
              "type": "obj",
              "style": { "width": "100%", "flex_grow": 1, "bg_color": "$canvas", "bg_opa": 255, "layout": "LV_LAYOUT_FLEX", "flex_flow": "LV_FLEX_FLOW_COLUMN", "pad_all": 8, "pad_row": 6 }
            }
            """),
        new(
            "nasdeck.deck-bottom-nav",
            "Нижняя панель вкладок",
            "Навигация",
            "Адаптивная полоса переключения экранов через стандартную привязку ui.screen.",
            """
            {
              "id": "bottom-nav",
              "type": "obj",
              "style": { "width": "100%", "height": 52, "bg_color": "$toolbar", "bg_opa": 255, "border_top": 1, "border_color": "$divider", "layout": "LV_LAYOUT_FLEX", "flex_flow": "LV_FLEX_FLOW_ROW", "pad_all": 4, "pad_column": 6 }
            }
            """)
    ];

    public IReadOnlyList<DesignerWorkspaceTabDescriptor> GetWorkspaceTabs() =>
    [
        new("nasdeck-palette", "Палитра NaSDeck", typeof(Components.NaSDeckPaletteInspector), 10),
        new("nasdeck-profiles", "Профили NaSDeck", typeof(Components.NaSDeckProfileEditor), 20)
    ];

    public IToolHost CreatePluginToolHost() => new NaSDeckPluginToolHost(LoadDefaultPalette());
}
