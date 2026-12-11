// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Oleg Kozhevnikov
using System.Diagnostics;
using System.Formats.Cbor;
using System.Net.WebSockets;
using System.Text;
using NaFlexDeck.Configuration;

if (args.Length != 3 || !Uri.TryCreate(args[0], UriKind.Absolute, out var address)
    || address.Scheme is not ("ws" or "wss") || address.AbsolutePath != "/ws")
{
    Console.Error.WriteLine("Usage: NaFlexDeck.Agent ws://host:8765/ws profile.cbor profile.json");
    return 2;
}

using var stop = new CancellationTokenSource();
Console.CancelKeyPress += (_, evt) => { evt.Cancel = true; stop.Cancel(); };
var token = Environment.GetEnvironmentVariable("NAFLEXDECK_TOKEN");

try
{
    var projectFile = new FileInfo(args[1]);
    const int maxProjectBytes = 128 * 1024;
    if (projectFile.Length is < 1 or > maxProjectBytes)
        throw new InvalidDataException($"Expected a CBOR project of 1 to {maxProjectBytes} bytes");
    var project = File.ReadAllBytes(projectFile.FullName);
    var profile = Profile.Parse(File.ReadAllBytes(args[2]));

    while (!stop.IsCancellationRequested)
    {
        try
        {
            await RunSession(address, token, project, profile, stop.Token);
        }
        catch (Exception error) when (error is WebSocketException or TimeoutException)
        {
            Console.Error.WriteLine(error.Message);
        }

        await Task.Delay(TimeSpan.FromSeconds(2), stop.Token);
    }
}
catch (OperationCanceledException) when (stop.IsCancellationRequested)
{
    return 0;
}
catch (Exception error)
{
    Console.Error.WriteLine(error.Message);
    return 1;
}
return 0;

static async Task RunSession(Uri address, string? token, byte[] project, Profile profile, CancellationToken stop)
{
    using var socket = new ClientWebSocket();
    socket.Options.KeepAliveInterval = TimeSpan.FromSeconds(10);
    socket.Options.KeepAliveTimeout = TimeSpan.FromSeconds(5);
    if (!string.IsNullOrEmpty(token))
        socket.Options.SetRequestHeader("Authorization", "Bearer " + token);

    using (var setup = CancellationTokenSource.CreateLinkedTokenSource(stop))
    {
        setup.CancelAfter(TimeSpan.FromSeconds(8));
        try
        {
            await socket.ConnectAsync(address, setup.Token);
            var hello = await Receive(socket, setup.Token);
            if (hello is null || hello.Operation != 0 || hello.Text != "NaFlexDeck")
                throw new WebSocketException("NaFlexDeck session rejected");
            await Send(socket, 1, writer => writer.WriteByteString(project), setup.Token);
            var result = await Receive(socket, setup.Token);
            if (result is null)
                throw new WebSocketException("Panel disconnected during profile upload");
            if (result.Operation != 3 || !result.Accepted)
                throw new InvalidDataException("Panel rejected the CBOR profile");
        }
        catch (OperationCanceledException) when (!stop.IsCancellationRequested)
        {
            throw new TimeoutException("NaFlexDeck connection or profile upload timed out");
        }
    }

    Console.WriteLine($"Connected to {address}");
    using var obs = profile.Obs is { } settings
        ? new ObsClient(settings, Environment.GetEnvironmentVariable("NAFLEXDECK_OBS_PASSWORD"))
        : null;
    var levelAvailable = false;
    if (obs is null)
        await SendStatus(socket, "NaFlexDeck | Connected", stop);
    else
        levelAvailable = await SyncObs(socket, obs, stop);

    while (await Receive(socket, stop) is { } message)
    {
        if (message.Operation == 6 && levelAvailable && obs is not null && message.Level is >= 0 and <= 100)
        {
            try
            {
                await ObsActions.SetLevel(obs, message.Level, stop);
            }
            catch (ObsException error)
            {
                levelAvailable = false;
                await ReportObsFailure(socket, error, stop);
                await Send(socket, 7, w => w.WriteInt32(-1), stop);
            }

            continue;
        }

        if (message.Operation != 4 || !profile.Keys.TryGetValue(message.Text!, out var key)) continue;
        if (obs is not null && key.ObsAction is not null)
        {
            if (key.ObsAction == "sync")
            {
                levelAvailable = await SyncObs(socket, obs, stop);
                continue;
            }

            try
            {
                await SendStatus(socket, await ObsActions.Press(obs, key, stop), stop);
            }
            catch (ObsException error)
            {
                await ReportObsFailure(socket, error, stop);
            }

            continue;
        }

        Console.WriteLine($"Pressed {key.Label}");
        var status = key.Label;
        if (!string.IsNullOrWhiteSpace(key.Executable))
        {
            try
            {
                var start = new ProcessStartInfo(key.Executable) { UseShellExecute = false };
                foreach (var argument in key.Arguments ?? [])
                    start.ArgumentList.Add(argument);
                using var process = Process.Start(start);
            }
            catch (Exception error) when (error is System.ComponentModel.Win32Exception or InvalidOperationException)
            {
                Console.Error.WriteLine($"{key.Label}: {error.Message}");
                status = "Launch failed | " + key.Label;
            }
        }

        await SendStatus(socket, status, stop);
    }
}

static async Task<bool> SyncObs(ClientWebSocket socket, ObsClient obs, CancellationToken stop)
{
    try
    {
        var level = await ObsActions.ReadLevel(obs, stop);
        await Send(socket, 7, writer => writer.WriteInt32(level), stop);
        await SendStatus(socket, "OBS | Ready", stop);
        return true;
    }
    catch (ObsException error)
    {
        await Send(socket, 7, writer => writer.WriteInt32(-1), stop);
        await ReportObsFailure(socket, error, stop);
        return false;
    }
}

static async Task ReportObsFailure(ClientWebSocket socket, ObsException error, CancellationToken stop)
{
    Console.Error.WriteLine(error);
    if (error.Data["OBS"] is string detail) Console.Error.WriteLine(detail);
    await SendStatus(socket, error.Message, stop);
}

static ValueTask SendStatus(ClientWebSocket socket, string status, CancellationToken stop)
{
    while (Encoding.UTF8.GetByteCount(status) > 96)
        status = status[..(char.IsLowSurrogate(status[^1]) ? ^2 : ^1)];
    return Send(socket, 2, writer => writer.WriteTextString(status), stop);
}

static ValueTask Send(ClientWebSocket socket, int operation, Action<CborWriter> writePayload, CancellationToken stop)
{
    var writer = new CborWriter();
    writer.WriteStartArray(3);
    writer.WriteInt32(1);
    writer.WriteInt32(operation);
    writePayload(writer);
    writer.WriteEndArray();
    return socket.SendAsync(writer.Encode().AsMemory(), WebSocketMessageType.Binary, true, stop);
}

static async Task<Message?> Receive(ClientWebSocket socket, CancellationToken stop)
{
    var buffer = new byte[512];
    var size = 0;
    while (size < buffer.Length)
    {
        var frame = await socket.ReceiveAsync(buffer.AsMemory(size), stop);
        if (frame.MessageType == WebSocketMessageType.Close) return null;
        if (frame.MessageType != WebSocketMessageType.Binary)
            throw new InvalidDataException("Expected a binary NaFlexDeck packet");
        size += frame.Count;
        if (!frame.EndOfMessage) continue;

        var reader = new CborReader(buffer.AsMemory(0, size));
        if (reader.ReadStartArray() != 3 || reader.ReadInt32() != 1)
            throw new InvalidDataException("Unsupported NaFlexDeck packet");
        var operation = reader.ReadInt32();
        var result = operation switch
        {
            0 or 4 or 5 => new Message(operation, reader.ReadTextString()),
            3 => new Message(operation, Accepted: reader.ReadBoolean()),
            6 => new Message(operation, Level: reader.ReadInt32()),
            _ => throw new InvalidDataException("Unknown NaFlexDeck packet")
        };
        reader.ReadEndArray();
        if (reader.BytesRemaining != 0)
            throw new InvalidDataException("Extra bytes in NaFlexDeck packet");
        return result;
    }

    throw new InvalidDataException("NaFlexDeck response exceeds 512 bytes");
}

internal sealed record Message(int Operation, string? Text = null, bool Accepted = false, int Level = -1);
