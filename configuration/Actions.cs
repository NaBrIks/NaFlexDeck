// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Oleg Kozhevnikov
namespace NaFlexDeck.Configuration;

public enum ActionArguments
{
    None,
    Process,
    Scene
}

public sealed record ActionDescription(string Id, string Name, ActionArguments Arguments);

public static class Actions
{
    public const string LabelOnly = "label";
    public const string Launch = "launch";

    public static IReadOnlyList<ActionDescription> Catalog { get; } = Array.AsReadOnly<ActionDescription>(
    [
        new(LabelOnly, "Показать подпись", ActionArguments.None),
        new(Launch, "Запустить программу", ActionArguments.Process),
        new("record", "OBS · Запись", ActionArguments.None),
        new("pause", "OBS · Пауза записи", ActionArguments.None),
        new("mute-mic", "OBS · Микрофон", ActionArguments.None),
        new("mute-desktop", "OBS · Звук ПК", ActionArguments.None),
        new("scene", "OBS · Сменить сцену", ActionArguments.Scene),
        new("sync", "OBS · Уровень микрофона", ActionArguments.None)
    ]);

    public static string Id(Key key) => key.ObsAction ??
        (string.IsNullOrWhiteSpace(key.Executable) ? LabelOnly : Launch);

    public static ActionDescription Describe(Key key)
    {
        var id = Id(key);
        return Catalog.FirstOrDefault(action => action.Id == id)
            ?? new ActionDescription(id, $"Другое действие ({id})", ActionArguments.None);
    }
}
