using System.Security.Cryptography;

var history = new Wire.History();
long now = Wire.Now;
history.Delivered("A", now + 10000);
if (!history.Accepts("B", now + 2000, now + 2000) || history.Accepts("A", now + 2000, now + 2000)
    || history.Accepts("A", now + 10000, now + 2000))
    throw new Exception("Per-device ordering");
string dir = args[0];
string FileAt(string name) => Path.Combine(dir, name);
string phone = "100.64.0.1", pc = "100.64.0.2";
if (args[1] == "write")
{
    byte[] key = Wire.RandomBytes(32);
    var id = Guid.NewGuid().ToString("N");
    var dataId = Guid.NewGuid().ToString("N");
    using var pair = new RSACng(2048);
    File.WriteAllBytes(FileAt("private"), pair.Key.Export(CngKeyBlobFormat.GenericPrivateBlob));
    File.WriteAllText(FileAt("ask"), Wire.Request(id, pc, phone, pair));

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
    var ask = File.ReadAllText(FileAt("ask"));
    var reply = File.ReadAllText(FileAt("replyJava"));
    var requestId = ask.Split('|')[1];
    if (!Wire.Control(ask, requestId, out var from, out var to, out var dataIdAsk, out var empty) ||
        from != pc || to != phone || empty.Length != 256 || dataIdAsk != "" ||
        !Wire.Control(reply, requestId, out _, out _, out var dataId, out var challenge) ||
        challenge.Length != 256 || dataId.Length != 32 ||
        Wire.Control(reply, dataId, out _, out _, out _, out _) ||
        Wire.Control(reply + "x", requestId, out _, out _, out _, out _) ||
        Wire.Control(ask.Replace(ask.Split('|')[2], "1000000000000"), requestId, out _, out _, out _, out _))
        throw new Exception("invalid control handling");
    using var privateKey = CngKey.Import(File.ReadAllBytes(FileAt("private")), CngKeyBlobFormat.GenericPrivateBlob);
    using var pair = new RSACng(privateKey);
    var unwrapped = pair.Decrypt(challenge, RSAEncryptionPadding.OaepSHA256);
    var proof = Wire.Open(File.ReadAllText(FileAt("proof")), dataId, (_, _) => unwrapped);
    string javaAsk = File.ReadAllText(FileAt("askJava"));
    if (!Wire.Control(javaAsk, javaAsk.Split('|')[1], out _, out _, out _, out var modulus)) throw new Exception();
    File.WriteAllText(FileAt("reply"), Wire.Reply(javaAsk.Split('|')[1], pc, phone, dataId, key, modulus));
    if (proof.Text != "test") throw new Exception("wrong proof");
    Console.WriteLine("Windows -> Java -> Windows: PASS");
}
