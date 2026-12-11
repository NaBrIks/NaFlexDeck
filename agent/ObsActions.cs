// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Oleg Kozhevnikov
using System.Text.Json;
using NaFlexDeck.Configuration;

internal static class ObsActions
{
    public static async Task<int> ReadLevel(ObsClient obs, CancellationToken stop)
    {
        var result = await obs.Request("GetInputVolume", new { inputName = await obs.Input(true, stop) }, stop);
        return Math.Clamp((int)Math.Round(result.GetProperty("inputVolumeMul").GetDouble() * 100), 0, 100);
    }

    public static async Task SetLevel(ObsClient obs, int level, CancellationToken stop)
    {
        var inputName = await obs.Input(true, stop);
        await obs.Request("SetInputVolume", new { inputName, inputVolumeMul = level / 100.0 }, stop);
    }

    public static async Task<string> Press(ObsClient obs, Key key, CancellationToken stop)
    {
        switch (key.ObsAction)
        {
            case "record":
                var recording = await obs.Request("ToggleRecord", null, stop);
                return Flag(recording, "outputActive") ? "OBS | Recording" : "OBS | Recording stopped";
            case "pause":
                var current = await obs.Request("GetRecordStatus", null, stop);
                if (!Flag(current, "outputActive")) return "OBS | No recording";
                var paused = Flag(current, "outputPaused");
                await obs.Request(paused ? "ResumeRecord" : "PauseRecord", null, stop);
                return paused ? "OBS | Recording" : "OBS | Recording paused";
            case "mute-mic":
            case "mute-desktop":
                var input = await obs.Input(key.ObsAction == "mute-mic", stop);
                var mute = await obs.Request("ToggleInputMute", new { inputName = input }, stop);
                return key.Label + (Flag(mute, "inputMuted") ? " | Muted" : " | On");
            case "scene":
                await obs.Request("SetCurrentProgramScene", new { sceneName = key.Scene }, stop);
                return "OBS | " + key.Label;
            default:
                throw new ObsException("Unknown OBS action");
        }
    }

    private static bool Flag(JsonElement result, string name) => result.GetProperty(name).GetBoolean();
}
