using System.Security.Cryptography;

string dir = args[0];
string FileAt(string name) => Path.Combine(dir, name);
string phone = "100.64.0.1", pc = "100.64.0.2";
if (args[1] == "write")
{
    byte[] key = RandomNumberGenerator.GetBytes(32);
    File.WriteAllText(FileAt("key"), Convert.ToBase64String(key));
    string[] samples = ["  中文😺\r\n\t$HOME \"' \\ && <>&|% \n ", "https://example.com/?q=你好", new string('x', 262144)];
    for (int i = 0; i < samples.Length; ++i)
    {
        File.WriteAllText(FileAt("text" + i), samples[i]);
        File.WriteAllText(FileAt("win" + i), Wire.Seal(key, pc, phone, samples[i], out _));
    }
}
else
{
    byte[] key = Convert.FromBase64String(File.ReadAllText(FileAt("key")));
    for (int i = 0; i < 3; ++i)
    {
        string raw = File.ReadAllText(FileAt("android" + i));
        string id = raw.Split('|')[1];
        var clip = Wire.Open(raw, id, (a,b) => a == phone && b == pc ? key : throw new Exception());
        if (clip.Text != File.ReadAllText(FileAt("text" + i)) || !Wire.Fresh(clip.Time, 0, clip.Time)
            || Wire.Fresh(clip.Time, clip.Time, clip.Time) || Wire.Fresh(clip.Time, 0, clip.Time + 120001))
            throw new Exception("wire or replay check failed");
        try
        {
            Wire.Open(raw, id, (_,_) => new byte[32]);
            throw new Exception("wrong key accepted");
        }
        catch (CryptographicException) {}
    }
    Console.WriteLine("Windows -> Java -> Windows: PASS");
}
