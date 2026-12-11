// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Oleg Kozhevnikov
using System.Text.Json;
using NaFlexDeck.Configuration;
using SPLA.Domain.Interfaces;
using SPLA.Domain.Models;
using SPLA.Domain.Tools;

namespace NaFlexDeck.DesignerPlugin;

/// <summary>Exposes NaFlexDeck palette roles, RGB565 contrast checks, custom widgets, and profile validation to LLM &amp; MCP.</summary>
internal sealed class NaFlexDeckPluginToolHost : IToolHost
{
    private readonly NaFlexDeckPalette _palette;
    private readonly ToolDefinition[] _definitions;

    public NaFlexDeckPluginToolHost(NaFlexDeckPalette palette)
    {
        _palette = palette;
        _definitions =
        [
            BuildTool("naflexdeck_get_palette_roles",
                "List all semantic NaFlexDeck palette $roles, their deterministic 0x01xxxx CBOR tokens, and hex colors across dark, light, cream, and emerald schemes.",
                new { type = "object", additionalProperties = false }),
            BuildTool("naflexdeck_check_rgb565_contrast",
                "Compute effective RGB565 WCAG contrast ratios across all 4 NaFlexDeck themes (dark, light, cream, emerald) for normal and optional pressed states.",
                new
                {
                    type = "object",
                    required = new[] { "foreground", "background" },
                    additionalProperties = false,
                    properties = new
                    {
                        foreground = new { type = "string", description = "Semantic $role (e.g. $text) or #RRGGBB hex." },
                        background = new { type = "string", description = "Semantic $role (e.g. $control) or #RRGGBB hex." },
                        pressedBackground = new { type = "string", description = "Optional pressed background $role (e.g. $pressed) or #RRGGBB hex." },
                        minRatio = new { type = "number", description = "Minimum WCAG ratio (default 4.5 for text, 3.0 for large icons/UI)." }
                    }
                }),
            BuildTool("naflexdeck_get_custom_widgets",
                "Return the schemas and defaults for NaFlexDeck custom LVGL widgets (audio:fader and audio:meter).",
                new { type = "object", additionalProperties = false }),
            BuildTool("naflexdeck_validate_profile",
                "Validate a NaFlexDeck JSON button profile (labels <= 80 UTF-8 bytes, valid ws/wss OBS URL) and summarize its keys.",
                new
                {
                    type = "object",
                    required = new[] { "profileJson" },
                    additionalProperties = false,
                    properties = new
                    {
                        profileJson = new { type = "string", description = "Complete NaFlexDeck profile JSON text." }
                    }
                })
        ];
    }

    public IEnumerable<ToolDefinition> GetToolDefinitions() => _definitions;

    public Task<ToolResult> ExecuteToolAsync(
        AgentMode mode,
        string name,
        string argumentsJson,
        CancellationToken cancellationToken = default,
        ToolCallContext? context = null)
    {
        try
        {
            return Task.FromResult(name switch
            {
                "naflexdeck_get_palette_roles" => GetPaletteRoles(),
                "naflexdeck_check_rgb565_contrast" => CheckContrast(argumentsJson),
                "naflexdeck_get_custom_widgets" => GetCustomWidgets(),
                "naflexdeck_validate_profile" => ValidateProfile(argumentsJson),
                _ => ToolResult.Refuse($"Unknown NaFlexDeck plugin tool '{name}'.")
            });
        }
        catch (Exception ex)
        {
            return Task.FromResult(ToolResult.Fail(ex.Message));
        }
    }

    private ToolResult GetPaletteRoles()
    {
        var roles = _palette.Roles.Select(pair => new
        {
            role = "$" + pair.Key,
            token = $"0x{NaFlexDeckPalette.ComputeRoleToken(pair.Key):x6}",
            schemes = pair.Value
        });
        return ToolResult.Text(JsonSerializer.Serialize(new { schemes = _palette.Schemes, roles }));
    }

    private ToolResult CheckContrast(string argumentsJson)
    {
        using var doc = JsonDocument.Parse(argumentsJson);
        var root = doc.RootElement;
        var fg = root.GetProperty("foreground").GetString() ?? throw new ArgumentException("foreground is required.");
        var bg = root.GetProperty("background").GetString() ?? throw new ArgumentException("background is required.");
        var pressed = root.TryGetProperty("pressedBackground", out var p) && p.ValueKind == JsonValueKind.String ? p.GetString() : null;
        var minRatio = root.TryGetProperty("minRatio", out var m) && m.ValueKind == JsonValueKind.Number ? m.GetDouble() : 4.5;

        var report = _palette.EvaluateContrastAcrossSchemes(fg, bg, pressed, minRatio);
        return ToolResult.Text(JsonSerializer.Serialize(report));
    }

    private static ToolResult GetCustomWidgets()
    {
        using var fader = JsonDocument.Parse(NaFlexDeckDesignerPlugin.ReadEmbeddedAsset("NaFlexDeck.DesignerPlugin.Assets.audio_fader.catalog.json"));
        using var meter = JsonDocument.Parse(NaFlexDeckDesignerPlugin.ReadEmbeddedAsset("NaFlexDeck.DesignerPlugin.Assets.audio_meter.catalog.json"));
        return ToolResult.Text(JsonSerializer.Serialize(new { widgets = new[] { fader.RootElement, meter.RootElement } }));
    }

    private static ToolResult ValidateProfile(string argumentsJson)
    {
        using var doc = JsonDocument.Parse(argumentsJson);
        var json = doc.RootElement.GetProperty("profileJson").GetString() ?? throw new ArgumentException("profileJson is required.");
        var profile = Profile.Parse(System.Text.Encoding.UTF8.GetBytes(json));
        var keys = profile.Keys.Select(k => new
        {
            id = k.Key,
            label = k.Value.Label,
            action = Actions.Describe(k.Value).Name,
            executable = k.Value.Executable,
            scene = k.Value.Scene
        });
        return ToolResult.Text(JsonSerializer.Serialize(new { valid = true, keyCount = profile.Keys.Count, obs = profile.Obs?.Address, keys }));
    }

    private static ToolDefinition BuildTool(string name, string description, object parameters) => new()
    {
        Type = "function",
        Function = new ToolFunctionDefinition
        {
            Name = name,
            Description = description,
            Parameters = JsonSerializer.SerializeToElement(parameters),
            Scope = ToolScope.Project,
            Effect = ToolEffect.Read,
            Risk = ToolRisk.Low
        }
    };
}
