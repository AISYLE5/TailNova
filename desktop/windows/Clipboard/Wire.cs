// SPDX-License-Identifier: BSD-3-Clause
using System.Security.Cryptography;
using System.Text;
using System.Text.RegularExpressions;

internal static class Wire
{
    internal const int Limit = 256 * 1024;
    internal static readonly UTF8Encoding Utf8 = new(false, true);
    internal static long Now => DateTimeOffset.UtcNow.ToUnixTimeMilliseconds();

    internal static bool Fresh(long time, long last, long now) =>
        time > last && time >= now - 120000 && time <= now + 15000;

    internal static byte[] RandomBytes(int size)
    {
        byte[] result = new byte[size];
        using var rng = RandomNumberGenerator.Create();
        rng.GetBytes(result);
        return result;
    }

    internal static string Seal(byte[] key, string from, string to, string text, out string id)
    {
        byte[] bytes = Utf8.GetBytes(text);
        if (bytes.Length is 0 or > Limit || text.Contains('\0')) throw new InvalidDataException();
        id = Guid.NewGuid().ToString("N");
        string header = $"TBCLIP2|{id}|{Now}|{from}|{to}|";
        byte[] body = new byte[bytes.Length + 28];
        WindowsGcm.Transform(true, key, Encoding.ASCII.GetBytes(header), bytes, body);
        return header + Convert.ToBase64String(body);
    }

    internal static (string Sender, long Time, string Text) Open(string wire, string id,
        Func<string,string,byte[]> lookup)
    {
        if (wire.Length > 350000) throw new InvalidDataException();
        var p = wire.Split(new[] { '|' }, 6);
        if (p.Length != 6 || p[0] != "TBCLIP2" || p[1] != id ||
            !Regex.IsMatch(id, @"\A[0-9a-f]{32}\z") || !Regex.IsMatch(p[2], @"\A[0-9]{13}\z") ||
            !Regex.IsMatch(p[3], @"\A[0-9.]{7,15}\z") || !Regex.IsMatch(p[4], @"\A[0-9.]{7,15}\z"))
            throw new InvalidDataException();
        byte[] body = Convert.FromBase64String(p[5]);
        if (body.Length is <= 28 or > Limit + 28) throw new InvalidDataException();
        byte[] plain = new byte[body.Length - 28];
        byte[] key = lookup(p[3], p[4]);
        byte[] header = Encoding.ASCII.GetBytes(wire.Substring(0, wire.Length - p[5].Length));
        WindowsGcm.Transform(false, key, header, plain, body);
        string text = Utf8.GetString(plain);
        if (text.Contains('\0')) throw new InvalidDataException();
        return (p[3], long.Parse(p[2]), text);
    }
}
