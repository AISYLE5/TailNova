// SPDX-License-Identifier: BSD-3-Clause
internal sealed class DropPayload
{
    DropPayload(string? text, string[]? files)
    {
        Text = text;
        Files = files;
    }

    internal static DropPayload FromText(string text)
    {
        if (text.Length == 0 || text.Contains('\0') || Wire.Utf8.GetByteCount(text) > Wire.Limit)
            throw new InvalidDataException();
        return new(text, null);
    }

    internal static DropPayload FromFiles(string[] files)
    {
        if (files.Length == 0 || files.Any(string.IsNullOrEmpty)) throw new InvalidDataException();
        // Resolve relative CLI paths before handing them to a different process.
        return new(null, files.Select(Path.GetFullPath).ToArray());
    }

    internal string? Text { get; }
    internal string[]? Files { get; }
    internal bool IsFiles => Files != null;

    // One length-prefixed UTF-8 message on the picker's inherited stdin pipe.
    // Reject truncated writes instead of offering to send a partial selection.
    const int MaxMessage = 8 * 1024 * 1024; // Multi-file selections. Text is capped by FromText.

    internal void WriteTo(Stream stream)
    {
        byte[] body = Wire.Utf8.GetBytes(IsFiles ? "F\0" + string.Join("\0", Files!) : "T\0" + Text);
        if (body.Length > MaxMessage) throw new InvalidDataException();
        using var writer = new BinaryWriter(stream, Wire.Utf8, leaveOpen: true);
        writer.Write(body.Length);
        writer.Write(body);
    }

    internal static DropPayload ReadFrom(Stream stream)
    {
        using var reader = new BinaryReader(stream, Wire.Utf8, leaveOpen: true);
        int size = reader.ReadInt32();
        if (size < 3 || size > MaxMessage) throw new InvalidDataException();
        byte[] bytes = reader.ReadBytes(size);
        if (bytes.Length != size || bytes[1] != 0) throw new InvalidDataException();
        string value = Wire.Utf8.GetString(bytes, 2, size - 2);
        return bytes[0] switch
        {
            (byte)'T' => FromText(value),
            (byte)'F' => FromFiles(value.Split('\0')),
            _ => throw new InvalidDataException()
        };
    }
}
