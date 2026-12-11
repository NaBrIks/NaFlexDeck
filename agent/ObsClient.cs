// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Oleg Kozhevnikov
using System.Net.WebSockets;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;

using NaFlexDeck.Configuration;

internal sealed class ObsClient(ObsSettings settings, string? password) : IDisposable
{
    private ClientWebSocket? socket;
    private string? microphone;
    private string? desktopAudio;

    public async Task<JsonElement> Request(string type, object? data, CancellationToken stop)
    {
        using var timeout = CancellationTokenSource.CreateLinkedTokenSource(stop);
        timeout.CancelAfter(TimeSpan.FromSeconds(3));
        try
        {
            if (socket?.State != WebSocketState.Open)
                await Connect(timeout.Token);

            return await Call(type, data, timeout.Token);
        }
        catch (OperationCanceledException) when (!stop.IsCancellationRequested)
        {
            Disconnect();
            throw new ObsException("OBS timed out");
        }
        catch (Exception error) when (error is WebSocketException or JsonException
                                      or InvalidDataException or InvalidOperationException
                                      or KeyNotFoundException)
        {
            Disconnect();
            throw new ObsException("OBS connection unavailable", error);
        }
    }

    public async Task<string> Input(bool mic, CancellationToken stop)
    {
        var configured = mic ? settings.Microphone : settings.DesktopAudio;
        if (!string.IsNullOrWhiteSpace(configured)) return configured;

        if (socket?.State != WebSocketState.Open || (mic ? microphone : desktopAudio) is null)
        {
            var inputs = await Request("GetSpecialInputs", null, stop);
            microphone = inputs.TryGetProperty("mic1", out var m) ? m.GetString() : null;
            desktopAudio = inputs.TryGetProperty("desktop1", out var d) ? d.GetString() : null;
        }

        var name = mic ? microphone : desktopAudio;
        return !string.IsNullOrWhiteSpace(name)
            ? name
            : throw new ObsException(mic ? "Configure OBS microphone" : "Configure OBS desktop audio");
    }

    private async Task Connect(CancellationToken stop)
    {
        Disconnect();
        socket = new ClientWebSocket();
        await socket.ConnectAsync(new Uri(settings.Address), stop);
        var hello = await Receive(stop);
        if (hello.GetProperty("op").GetInt32() != 0) throw new InvalidDataException("Expected OBS Hello");
        string? authentication = null;
        if (hello.GetProperty("d").TryGetProperty("authentication", out var auth))
        {
            if (string.IsNullOrEmpty(password))
            {
                Disconnect();
                throw new ObsException("Set NAFLEXDECK_OBS_PASSWORD");
            }

            authentication = Hash(Hash(password + auth.GetProperty("salt").GetString())
                + auth.GetProperty("challenge").GetString());
        }

        object identify = authentication is null
            ? new { rpcVersion = 1, eventSubscriptions = 0 }
            : new { rpcVersion = 1, eventSubscriptions = 0, authentication };
        await Send(new { op = 1, d = identify }, stop);
        var identified = await Receive(stop);
        if (identified.GetProperty("op").GetInt32() != 2)
            throw new InvalidDataException("OBS identification failed");
    }

    private async Task<JsonElement> Call(string type, object? data, CancellationToken stop)
    {
        var id = Guid.NewGuid().ToString("N");
        await Send(new { op = 6, d = new { requestType = type, requestId = id, requestData = data ?? new { } } }, stop);
        var response = await Receive(stop);
        var reply = response.GetProperty("d");
        if (response.GetProperty("op").GetInt32() != 7 || reply.GetProperty("requestId").GetString() != id)
            throw new InvalidDataException("Unexpected OBS reply");
        var status = reply.GetProperty("requestStatus");
        if (!status.GetProperty("result").GetBoolean())
        {
            var code = status.GetProperty("code").GetInt32();
            var detail = status.TryGetProperty("comment", out var comment) ? comment.GetString() : null;
            throw new ObsException($"OBS rejected {type} ({code})", detail);
        }

        return reply.TryGetProperty("responseData", out var result) ? result : default;
    }

    private ValueTask Send(object packet, CancellationToken stop) =>
        socket!.SendAsync(JsonSerializer.SerializeToUtf8Bytes(packet).AsMemory(), WebSocketMessageType.Text, true, stop);

    private async Task<JsonElement> Receive(CancellationToken stop)
    {
        var buffer = new byte[16 * 1024];
        var size = 0;
        while (size < buffer.Length)
        {
            var frame = await socket!.ReceiveAsync(buffer.AsMemory(size), stop);
            if (frame.MessageType != WebSocketMessageType.Text)
                throw new WebSocketException($"OBS disconnected ({socket.CloseStatus})");
            size += frame.Count;
            if (!frame.EndOfMessage) continue;
            using var document = JsonDocument.Parse(buffer.AsMemory(0, size));
            return document.RootElement.Clone();
        }

        throw new InvalidDataException("OBS reply exceeds 16 KiB");
    }

    private static string Hash(string text) =>
        Convert.ToBase64String(SHA256.HashData(Encoding.UTF8.GetBytes(text)));

    private void Disconnect()
    {
        socket?.Dispose();
        socket = null;
        microphone = null;
        desktopAudio = null;
    }

    public void Dispose() => Disconnect();
}

internal sealed class ObsException(string message, Exception? cause) : Exception(message, cause)
{
    public ObsException(string message) : this(message, (Exception?)null) { }
    public ObsException(string message, string? detail) : this(message)
    {
        if (detail is not null) Data["OBS"] = detail;
    }
}
