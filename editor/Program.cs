// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Oleg Kozhevnikov
namespace NaFlexDeck.Editor;

internal static class Program
{
    [STAThread]
    private static void Main(string[] args)
    {
        ApplicationConfiguration.Initialize();
        Application.Run(new ProfileForm(args.FirstOrDefault()));
    }
}
