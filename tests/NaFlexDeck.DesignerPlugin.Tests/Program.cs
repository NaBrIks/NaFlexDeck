// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Oleg Kozhevnikov
using System.Text.Json;
using NaCBORUI.Designer.Core;
using NaFlexDeck.Configuration;
using NaFlexDeck.DesignerPlugin;
using SPLA.Domain.Models;
using SPLA.Mcp.Client;

static void Check(bool condition, string message)
{
    if (!condition) throw new InvalidOperationException("FAIL: " + message);
    Console.WriteLine("PASS: " + message);
}

// 1. Verify palette.json role tokens and RGB565 contrast evaluation across all 4 schemes.
var palette = NaFlexDeckPalette.Parse(File.ReadAllText(Path.Combine(AppContext.BaseDirectory, "palette.json")));
Check(palette.Schemes.SequenceEqual(["dark", "light", "cream", "emerald"]), "Palette defines all 4 NaFlexDeck themes");
var tokens = palette.Roles.Keys.Select(NaFlexDeckPalette.ComputeRoleToken).ToArray();
Check(tokens.Distinct().Count() == tokens.Length && tokens.All(t => (t & 0xFF0000u) == 0x010000u),
    "Every semantic $role maps to a unique 0x01xxxx CBOR token");
var contrast = palette.EvaluateContrastAcrossSchemes("$text", "$control", "$pressed", minContrast: 4.5);
Check(contrast.AllPassed && contrast.Schemes.Count == 4,
    "Default $text on $control and $pressed passes >= 4.5:1 RGB565 contrast in all 4 themes");

// 2. Verify dynamic plugin discovery from a plugin directory via AssemblyLoadContext.
var pluginDir = Path.GetDirectoryName(typeof(NaFlexDeckDesignerPlugin).Assembly.Location)!;
var registry = DesignerPluginLoader.CreateDefaultRegistry(log: Console.WriteLine, additionalPluginDirectories: [pluginDir]);
Check(registry.Plugins.Any(p => p.Id == "naflexdeck"), "DesignerPluginLoader discovers NaFlexDeck.DesignerPlugin dynamically");
Check(registry.GetAllControlPresets().Count == 5, "NaFlexDeck plugin registers 5 resolution-independent control presets");
Check(registry.GetAllWorkspaceTabs().Count == 2, "NaFlexDeck plugin registers Palette and Profile Razor tabs");

// 3. Verify DesignerSession + DesignerExternalMcpServer serve NaFlexDeck tools over live HTTP loopback MCP.
var session = new DesignerSession(
    new DesignerOptions { ConnectionMode = DesignerConnectionMode.DirectApi, DeviceOrigin = "http://127.0.0.1:5301" },
    pluginRegistry: registry);
await using (session)
{
    Check(session.Messages.Any(m => m.Role == ChatRole.System && (m.Content?.Contains("NaFlexDeck Universal Touch Deck Guidelines") ?? false)),
        "NaFlexDeck LLM prompt addendum is attached to DesignerSession");

    await using var mcpServer = DesignerExternalMcpServer.Start(session, 0, () => true);
    var spec = new McpServerSpec("designer", McpTransportKind.Http) { Url = $"http://127.0.0.1:{mcpServer.Port}/mcp" };
    await using var client = new McpServerSession(spec);
    await client.ConnectAsync(CancellationToken.None);

    Check(client.Tools.Any(t => t.Name == "naflexdeck_check_rgb565_contrast"), "MCP exposes naflexdeck_check_rgb565_contrast");
    Check(client.Tools.Any(t => t.Name == "naflexdeck_get_palette_roles"), "MCP exposes naflexdeck_get_palette_roles");
    Check(client.Tools.Any(t => t.Name == "naflexdeck_get_custom_widgets"), "MCP exposes naflexdeck_get_custom_widgets");
    Check(client.Tools.Any(t => t.Name == "naflexdeck_validate_profile"), "MCP exposes naflexdeck_validate_profile");

    var contrastTool = new McpProxyTool(client, client.Tools.First(t => t.Name == "naflexdeck_check_rgb565_contrast"), "designer", true);
    var reply = await contrastTool.ExecuteAsync("""{"foreground":"$text","background":"$control","pressedBackground":"$pressed"}""", CancellationToken.None);
    Check(!reply.IsError, "naflexdeck_check_rgb565_contrast succeeds over HTTP MCP");
    using var doc = JsonDocument.Parse(reply.TextContent);
    Check(doc.RootElement.GetProperty("AllPassed").GetBoolean(), "HTTP MCP contrast check reports AllPassed=true");
}
