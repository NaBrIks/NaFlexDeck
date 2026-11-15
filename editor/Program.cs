// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Oleg Kozhevnikov
namespace NaSDeck.Editor;

internal static class Program
{
    [STAThread]
    private static void Main(string[] args)
    {
        ApplicationConfiguration.Initialize();
        Application.Run(new ProfileForm(args.FirstOrDefault()));
    }
}
