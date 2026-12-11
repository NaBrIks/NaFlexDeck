// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Oleg Kozhevnikov
using System.Security.Cryptography;
using System.Text;
using NaFlexDeck.Configuration;

namespace NaFlexDeck.Editor;

internal sealed class ProfileFile(string path)
{
    private byte[]? original;
    public string Path { get; } = System.IO.Path.GetFullPath(path);
    public Profile Value { get; private set; } = null!;

    public void Load()
    {
        var bytes = File.ReadAllBytes(Path);
        var value = Profile.Parse(bytes);
        original = bytes;
        Value = value;
    }

    public void Save(Profile value)
    {
        var encoded = value.Serialize();
        var name = Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes(Path.ToUpperInvariant())));
        using var mutex = new Mutex(false, "Local\\NaFlexDeck.Editor." + name);
        try
        {
            if (!mutex.WaitOne(0))
                throw new IOException("Профиль сохраняется в другом редакторе.");
        }
        catch (AbandonedMutexException)
        {
            // The previous editor exited before releasing the lock.
        }

        var temporary = Path + "." + Guid.NewGuid().ToString("N") + ".tmp";
        try
        {
            using (var stream = new FileStream(temporary, FileMode.CreateNew))
            {
                stream.Write(encoded);
                stream.Flush(flushToDisk: true);
            }

            if (original is null || !File.ReadAllBytes(Path).AsSpan().SequenceEqual(original))
                throw new IOException("Файл изменился после открытия. Откройте его заново.");
            File.Replace(temporary, Path, null);
            original = encoded;
            Value = value;
        }
        finally
        {
            try { File.Delete(temporary); }
            finally { mutex.ReleaseMutex(); }
        }
    }
}
