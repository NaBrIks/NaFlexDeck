// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Oleg Kozhevnikov
using System.Buffers.Binary;
using System.Globalization;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;

namespace NaFlexDeck.Configuration;

public sealed record SchemeContrastResult(
    string Scheme,
    string ForegroundHex,
    string BackgroundHex,
    double NormalRatio,
    bool NormalPass,
    string? PressedBackgroundHex,
    double? PressedRatio,
    bool? PressedPass);

public sealed record PaletteContrastReport(
    string Foreground,
    string Background,
    string? PressedBackground,
    double MinimumRatio,
    bool AllPassed,
    IReadOnlyList<SchemeContrastResult> Schemes);

/// <summary>
/// Semantic palette role resolver, deterministic CBOR token encoder (<c>0x01xxxx</c>),
/// and effective RGB565 WCAG 2.1 contrast checker across all four NaFlexDeck themes.
/// </summary>
public sealed class NaFlexDeckPalette
{
    public IReadOnlyList<string> Schemes { get; }
    public IReadOnlyDictionary<string, IReadOnlyDictionary<string, string>> Roles { get; }

    public NaFlexDeckPalette(IReadOnlyList<string> schemes, IReadOnlyDictionary<string, IReadOnlyDictionary<string, string>> roles)
    {
        Schemes = schemes;
        Roles = roles;
    }

    public static NaFlexDeckPalette Parse(string json)
    {
        using var doc = JsonDocument.Parse(json);
        var root = doc.RootElement;
        var schemes = root.GetProperty("schemes").EnumerateArray().Select(e => e.GetString()!).ToArray();
        var roles = new Dictionary<string, IReadOnlyDictionary<string, string>>(StringComparer.Ordinal);
        foreach (var prop in root.GetProperty("roles").EnumerateObject())
        {
            var map = new Dictionary<string, string>(StringComparer.Ordinal);
            foreach (var scheme in schemes)
            {
                if (prop.Value.TryGetProperty(scheme, out var color) && color.GetString() is { } hex)
                    map[scheme] = hex;
            }
            roles[prop.Name] = map;
        }
        return new NaFlexDeckPalette(schemes, roles);
    }

    /// <summary>Matches <c>tools/encode-screen.mjs</c>: <c>0x010000 | uint16_be(sha256(role)[0..2])</c>.</summary>
    public static uint ComputeRoleToken(string roleName)
    {
        var role = roleName.StartsWith('$') ? roleName[1..] : roleName;
        Span<byte> hash = stackalloc byte[32];
        SHA256.HashData(Encoding.UTF8.GetBytes(role), hash);
        return 0x010000u | BinaryPrimitives.ReadUInt16BigEndian(hash[..2]);
    }

    public string ResolveColor(string roleOrHex, string scheme)
    {
        if (roleOrHex.StartsWith('#'))
            return roleOrHex;
        var role = roleOrHex.StartsWith('$') ? roleOrHex[1..] : roleOrHex;
        if (!Roles.TryGetValue(role, out var byScheme) || !byScheme.TryGetValue(scheme, out var hex))
            throw new KeyNotFoundException($"Palette role '${role}' has no color for scheme '{scheme}'.");
        return hex;
    }

    public static (byte R, byte G, byte B) ParseHexRgb(string hex)
    {
        if (!hex.StartsWith('#') || hex.Length != 7)
            throw new FormatException($"Expected #RRGGBB hex color, got '{hex}'.");
        return (
            byte.Parse(hex.AsSpan(1, 2), NumberStyles.HexNumber, CultureInfo.InvariantCulture),
            byte.Parse(hex.AsSpan(3, 2), NumberStyles.HexNumber, CultureInfo.InvariantCulture),
            byte.Parse(hex.AsSpan(5, 2), NumberStyles.HexNumber, CultureInfo.InvariantCulture));
    }

    public static (byte R, byte G, byte B) QuantizeRgb565((byte R, byte G, byte B) c)
    {
        var r5 = c.R >> 3;
        var g6 = c.G >> 2;
        var b5 = c.B >> 3;
        return (
            (byte)((r5 << 3) | (r5 >> 2)),
            (byte)((g6 << 2) | (g6 >> 4)),
            (byte)((b5 << 3) | (b5 >> 2)));
    }

    public static double RelativeLuminance((byte R, byte G, byte B) c)
    {
        static double Linear(byte channel)
        {
            var s = channel / 255.0;
            return s <= 0.04045 ? s / 12.92 : Math.Pow((s + 0.055) / 1.055, 2.4);
        }
        return 0.2126 * Linear(c.R) + 0.7152 * Linear(c.G) + 0.0722 * Linear(c.B);
    }

    public static double ContrastRatioRgb565(string fgHex, string bgHex)
    {
        var fg = RelativeLuminance(QuantizeRgb565(ParseHexRgb(fgHex)));
        var bg = RelativeLuminance(QuantizeRgb565(ParseHexRgb(bgHex)));
        var lighter = Math.Max(fg, bg);
        var darker = Math.Min(fg, bg);
        return (lighter + 0.05) / (darker + 0.05);
    }

    public PaletteContrastReport EvaluateContrastAcrossSchemes(
        string fgRoleOrHex,
        string bgRoleOrHex,
        string? pressedBgRoleOrHex = null,
        double minContrast = 4.5)
    {
        var results = new List<SchemeContrastResult>(Schemes.Count);
        var allPassed = true;
        foreach (var scheme in Schemes)
        {
            var fg = ResolveColor(fgRoleOrHex, scheme);
            var bg = ResolveColor(bgRoleOrHex, scheme);
            var normalRatio = Math.Round(ContrastRatioRgb565(fg, bg), 2);
            var normalPass = normalRatio >= minContrast;
            allPassed &= normalPass;

            string? pressedHex = null;
            double? pressedRatio = null;
            bool? pressedPass = null;
            if (!string.IsNullOrWhiteSpace(pressedBgRoleOrHex))
            {
                pressedHex = ResolveColor(pressedBgRoleOrHex, scheme);
                pressedRatio = Math.Round(ContrastRatioRgb565(fg, pressedHex), 2);
                pressedPass = pressedRatio >= minContrast;
                allPassed &= pressedPass.Value;
            }

            results.Add(new SchemeContrastResult(scheme, fg, bg, normalRatio, normalPass, pressedHex, pressedRatio, pressedPass));
        }
        return new PaletteContrastReport(fgRoleOrHex, bgRoleOrHex, pressedBgRoleOrHex, minContrast, allPassed, results);
    }
}
