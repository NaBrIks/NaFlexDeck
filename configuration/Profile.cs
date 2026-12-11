// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Oleg Kozhevnikov
using System.Text;
using System.Text.Json;
using System.Text.Json.Serialization;

namespace NaFlexDeck.Configuration;

public sealed record Key(string Label, string? Executable = null, string[]? Arguments = null,
    string? ObsAction = null, string? Scene = null)
{
    [JsonExtensionData]
    public Dictionary<string, JsonElement>? Extra { get; init; }
}

public sealed record ObsSettings(string Address, string? Microphone, string? DesktopAudio)
{
    [JsonExtensionData]
    public Dictionary<string, JsonElement>? Extra { get; init; }
}

public sealed record Profile(Dictionary<string, Key> Keys, ObsSettings? Obs = null)
{
    [JsonExtensionData]
    public Dictionary<string, JsonElement>? Extra { get; init; }

    private static readonly JsonSerializerOptions JsonOptions = new(JsonSerializerDefaults.Web)
    {
        WriteIndented = true,
        DefaultIgnoreCondition = JsonIgnoreCondition.WhenWritingNull
    };

    public static Profile Parse(ReadOnlySpan<byte> bytes)
    {
        if (bytes.StartsWith(new byte[] { 0xef, 0xbb, 0xbf }))
            bytes = bytes[3..];
        var value = JsonSerializer.Deserialize<Profile>(bytes, JsonOptions)
            ?? throw new InvalidDataException("Профиль пуст.");
        value.Validate();
        return value;
    }

    public byte[] Serialize()
    {
        Validate();
        return JsonSerializer.SerializeToUtf8Bytes(this, JsonOptions);
    }

    private void Validate()
    {
        if (Keys is null || Keys.Count == 0 || Keys.Values.Any(key => key is null || !ValidLabel(key.Label)))
            throw new InvalidDataException("Каждая кнопка должна иметь однострочную подпись до 80 байт UTF-8.");
        if (Obs is { } obs && !ValidObsAddress(obs.Address))
            throw new InvalidDataException("Адрес OBS должен начинаться с ws:// или wss://.");
    }

    public static bool ValidLabel(string? label) =>
        !string.IsNullOrWhiteSpace(label) && label.IndexOfAny(['\r', '\n', '\0']) < 0 &&
        Encoding.UTF8.GetByteCount(label) <= 80;

    public static bool ValidObsAddress(string? address) =>
        Uri.TryCreate(address, UriKind.Absolute, out var uri) &&
        uri.Scheme is "ws" or "wss" && uri.Host.Length > 0;
}
