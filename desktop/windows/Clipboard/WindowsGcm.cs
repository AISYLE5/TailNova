// SPDX-License-Identifier: BSD-3-Clause
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Text;

// .NET Framework lacks AesGcm. Use Windows CNG in one-shot authenticated mode.
internal static class WindowsGcm
{
    [StructLayout(LayoutKind.Sequential)]
    struct AuthInfo
    {
        internal int Size, Version;
        internal IntPtr Nonce;
        internal int NonceLength;
        internal IntPtr Aad;
        internal int AadLength;
        internal IntPtr Tag;
        internal int TagLength;
        internal IntPtr Mac;
        internal int MacLength, AadTotal;
        internal long DataTotal;
        internal int Flags;
    }

    const string Lib = "bcrypt.dll";
    [DllImport(Lib, CharSet = CharSet.Unicode, ExactSpelling = true)]
    static extern int BCryptOpenAlgorithmProvider(out IntPtr alg, string name, string? provider, int flags);
    [DllImport(Lib, CharSet = CharSet.Unicode, ExactSpelling = true)]
    static extern int BCryptSetProperty(IntPtr alg, string name, byte[] value, int size, int flags);
    [DllImport(Lib)]
    static extern int BCryptGenerateSymmetricKey(IntPtr alg, out IntPtr key, IntPtr buffer,
        int bufferSize, byte[] secret, int length, int flags);
    [DllImport(Lib)]
    static extern int BCryptEncrypt(IntPtr key, IntPtr input, int size, ref AuthInfo info,
        IntPtr iv, int ivSize, IntPtr output, int capacity, out int written, int flags);
    [DllImport(Lib)]
    static extern int BCryptDecrypt(IntPtr key, IntPtr input, int size, ref AuthInfo info,
        IntPtr iv, int ivSize, IntPtr output, int capacity, out int written, int flags);
    [DllImport(Lib)]
    static extern int BCryptDestroyKey(IntPtr key);
    [DllImport(Lib)]
    static extern int BCryptCloseAlgorithmProvider(IntPtr alg, int flags);

    static void Check(int status)
    {
        if (status != 0) throw new CryptographicException(status);
    }

    // Body layout is shared with Android: nonce (12), ciphertext, tag (16).
    internal static unsafe void Transform(bool encrypt, byte[] key, byte[] aad, byte[] plain, byte[] body)
    {
        if (key.Length != 32 || body.Length != plain.Length + 28) throw new CryptographicException();
        if (encrypt) Buffer.BlockCopy(Wire.RandomBytes(12), 0, body, 0, 12);
        Check(BCryptOpenAlgorithmProvider(out var alg, "AES", null, 0));
        IntPtr handle = IntPtr.Zero;
        try
        {
            byte[] mode = Encoding.Unicode.GetBytes("ChainingModeGCM\0");
            Check(BCryptSetProperty(alg, "ChainingMode", mode, mode.Length, 0));
            Check(BCryptGenerateSymmetricKey(alg, out handle, IntPtr.Zero, 0, key, key.Length, 0));
            fixed (byte* b = body, a = aad, p = plain)
            {
                var info = new AuthInfo {
                    Size = sizeof(AuthInfo), Version = 1,
                    Nonce = (IntPtr)b, NonceLength = 12,
                    Aad = (IntPtr)a, AadLength = aad.Length,
                    Tag = (IntPtr)(b + 12 + plain.Length), TagLength = 16
                };
                int n = plain.Length, written;
                if (encrypt)
                    Check(BCryptEncrypt(handle, (IntPtr)p, n, ref info, IntPtr.Zero, 0,
                        (IntPtr)(b + 12), n, out written, 0));
                else
                    Check(BCryptDecrypt(handle, (IntPtr)(b + 12), n, ref info, IntPtr.Zero, 0,
                        (IntPtr)p, n, out written, 0));
                if (written != n) throw new CryptographicException();
            }
        }
        finally
        {
            if (handle != IntPtr.Zero) BCryptDestroyKey(handle);
            BCryptCloseAlgorithmProvider(alg, 0);
        }
    }
}
