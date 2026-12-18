// SPDX-License-Identifier: BSD-3-Clause
internal sealed class DropPayload
{
    DropPayload(string? text, string[]? files, byte[]? png = null)
    {
        Text = text;
        Files = files;
        Png = png;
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
    internal byte[]? Png { get; }
    internal bool IsFiles => Files != null;

    internal const int MaxPng = 64 * 1024 * 1024;
    static readonly byte[] Signature = [137, 80, 78, 71, 13, 10, 26, 10];
    static readonly byte[] EndChunk = [0, 0, 0, 0, 73, 69, 78, 68, 174, 66, 96, 130];
    internal static bool HasPngHeader(byte[] bytes) =>
        bytes.Length >= 45 && Signature.SequenceEqual(new ArraySegment<byte>(bytes, 0, Signature.Length));

    internal static DropPayload FromPng(byte[] png)
    {
        if (png.Length > MaxPng || !HasPngHeader(png) ||
            !EndChunk.SequenceEqual(new ArraySegment<byte>(png, png.Length - EndChunk.Length, EndChunk.Length)))
            throw new InvalidDataException();
        return new(null, null, png);
    }

    // One length-prefixed message on the picker's inherited stdin pipe.
    // Reject truncated writes instead of offering to send a partial selection.
    const int MaxMessage = 8 * 1024 * 1024; // Multi-file selections. Text is capped by FromText.

    internal void WriteTo(Stream stream)
    {
        using var writer = new BinaryWriter(stream, Wire.Utf8, leaveOpen: true);
        if (Png != null)
        {
            writer.Write(Png.Length + 2);
            writer.Write((byte)'P');
            writer.Write((byte)0);
            writer.Write(Png);
            return;
        }
        byte[] body = Wire.Utf8.GetBytes(IsFiles ? "F\0" + string.Join("\0", Files!) : "T\0" + Text);
        if (body.Length > MaxMessage) throw new InvalidDataException();
        writer.Write(body.Length);
        writer.Write(body);
    }

    internal static DropPayload ReadFrom(Stream stream)
    {
        using var reader = new BinaryReader(stream, Wire.Utf8, leaveOpen: true);
        int size = reader.ReadInt32();
        if (size < 3 || size > MaxPng + 2) throw new InvalidDataException();
        int kind = stream.ReadByte();
        if (stream.ReadByte() != 0 || kind is not ('P' or 'T' or 'F') ||
            (kind != 'P' && size > MaxMessage)) throw new InvalidDataException();
        byte[] bytes = reader.ReadBytes(size - 2);
        if (bytes.Length != size - 2) throw new InvalidDataException();
        if (kind == 'P') return FromPng(bytes);
        string value = Wire.Utf8.GetString(bytes);
        return kind switch
        {
            (byte)'T' => FromText(value),
            (byte)'F' => FromFiles(value.Split('\0')),
            _ => throw new InvalidDataException()
        };
    }
}
