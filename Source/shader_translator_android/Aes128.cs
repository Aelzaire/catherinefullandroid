// AES-128 for reading the user's own encrypted game containers (Container.cs): hardware AES on arm64 (Thor) and
// x64 (testing), checked against the FIPS-197 vector at start, with a plain software version behind it. Android's
// bionic has no system crypto library that .NET can use, so System.Security.Cryptography's AES is not available.
using System.Runtime.CompilerServices;
using System.Runtime.Intrinsics;
using ArmAes = System.Runtime.Intrinsics.Arm.Aes;
using X86Aes = System.Runtime.Intrinsics.X86.Aes;

namespace Catherine.ShaderTranslator;

sealed class Aes128
{
    static readonly byte[] Sbox = new byte[256], InvSbox = new byte[256];
    static readonly int Mode;  // 0 software, 1 arm64, 2 x64

    static Aes128()
    {
        // S-box from the multiplicative inverse in GF(2^8) and the affine transform.
        byte p = 1, q = 1;
        do
        {
            p = (byte)(p ^ (p << 1) ^ ((p & 0x80) != 0 ? 0x1b : 0));
            q ^= (byte)(q << 1); q ^= (byte)(q << 2); q ^= (byte)(q << 4);
            if ((q & 0x80) != 0) q ^= 0x09;
            byte x = (byte)(q ^ Rotl(q, 1) ^ Rotl(q, 2) ^ Rotl(q, 3) ^ Rotl(q, 4) ^ 0x63);
            Sbox[p] = x;
        } while (p != 1);
        Sbox[0] = 0x63;
        for (int i = 0; i < 256; i++) InvSbox[Sbox[i]] = (byte)i;

        byte[] key = Convert.FromHexString("000102030405060708090a0b0c0d0e0f");
        byte[] plain = Convert.FromHexString("00112233445566778899aabbccddeeff");
        byte[] cipher = Convert.FromHexString("69c4e0d86a7b0430d8cdb78070b4c55a");
        bool software = Environment.GetEnvironmentVariable("CATHERINE_SOFTWARE_AES") == "1";  // testing the fallback
        foreach (int mode in new[] { ArmAes.IsSupported ? 1 : 0, X86Aes.IsSupported ? 2 : 0, 0 })
        {
            if (mode == 0 && !software) continue;
            if (mode != 0 && software) continue;
            var a = new Aes128(key, mode);
            byte[] e = new byte[16], d = new byte[16];
            a.EncryptBlock(plain, e);
            a.DecryptBlock(cipher, d);
            if (e.AsSpan().SequenceEqual(cipher) && d.AsSpan().SequenceEqual(plain)) { Mode = mode; break; }
            if (mode == 0) throw new InvalidOperationException("AES self-test failed");
        }
        Console.Error.WriteLine("Container AES: " + (Mode == 1 ? "arm64 hardware" : Mode == 2 ? "x64 hardware" : "software"));
    }

    static byte Rotl(byte x, int s) => (byte)((x << s) | (x >> (8 - s)));
    static byte Xtime(byte x) => (byte)((x << 1) ^ ((x & 0x80) != 0 ? 0x1b : 0));
    static byte Mul(byte a, byte b)
    {
        byte r = 0;
        while (b != 0) { if ((b & 1) != 0) r ^= a; a = Xtime(a); b >>= 1; }
        return r;
    }

    readonly byte[] roundKeys = new byte[176];
    readonly Vector128<byte>[] enc = new Vector128<byte>[11], dec = new Vector128<byte>[11];
    readonly int mode;

    public Aes128(ReadOnlySpan<byte> key) : this(key, Mode) {}

    Aes128(ReadOnlySpan<byte> key, int mode)
    {
        this.mode = mode;
        if (key.Length != 16) throw new ArgumentException("AES-128 key must be 16 bytes");
        key.CopyTo(roundKeys);
        byte rcon = 1;
        for (int i = 16; i < 176; i += 4)
        {
            byte t0 = roundKeys[i - 4], t1 = roundKeys[i - 3], t2 = roundKeys[i - 2], t3 = roundKeys[i - 1];
            if (i % 16 == 0)
            {
                byte k = t0;
                t0 = (byte)(Sbox[t1] ^ rcon); t1 = Sbox[t2]; t2 = Sbox[t3]; t3 = Sbox[k];
                rcon = Xtime(rcon);
            }
            roundKeys[i] = (byte)(roundKeys[i - 16] ^ t0); roundKeys[i + 1] = (byte)(roundKeys[i - 15] ^ t1);
            roundKeys[i + 2] = (byte)(roundKeys[i - 14] ^ t2); roundKeys[i + 3] = (byte)(roundKeys[i - 13] ^ t3);
        }
        if (mode == 0) return;
        for (int r = 0; r < 11; r++) enc[r] = Vector128.Create(roundKeys.AsSpan(r * 16, 16));
        // The equivalent inverse cipher's keys: first and last as they are, the rest through InvMixColumns.
        dec[0] = enc[10];
        dec[10] = enc[0];
        for (int r = 1; r < 10; r++)
            dec[r] = mode == 1 ? ArmAes.InverseMixColumns(enc[10 - r]) : X86Aes.InverseMixColumns(enc[10 - r]);
    }

    [MethodImpl(MethodImplOptions.AggressiveInlining)]
    public Vector128<byte> Encrypt(Vector128<byte> s)
    {
        if (mode == 1)
        {
            for (int r = 0; r < 9; r++) s = ArmAes.MixColumns(ArmAes.Encrypt(s, enc[r]));
            return ArmAes.Encrypt(s, enc[9]) ^ enc[10];
        }
        s ^= enc[0];
        for (int r = 1; r < 10; r++) s = X86Aes.Encrypt(s, enc[r]);
        return X86Aes.EncryptLast(s, enc[10]);
    }

    [MethodImpl(MethodImplOptions.AggressiveInlining)]
    public Vector128<byte> Decrypt(Vector128<byte> s)
    {
        if (mode == 1)
        {
            for (int r = 0; r < 9; r++) s = ArmAes.InverseMixColumns(ArmAes.Decrypt(s, dec[r]));
            return ArmAes.Decrypt(s, dec[9]) ^ dec[10];
        }
        s ^= dec[0];
        for (int r = 1; r < 10; r++) s = X86Aes.Decrypt(s, dec[r]);
        return X86Aes.DecryptLast(s, dec[10]);
    }

    public void EncryptBlock(ReadOnlySpan<byte> input, Span<byte> output)
    {
        if (mode != 0) { Encrypt(Vector128.Create(input.Slice(0, 16))).CopyTo(output); return; }
        Span<byte> s = stackalloc byte[16];
        for (int i = 0; i < 16; i++) s[i] = (byte)(input[i] ^ roundKeys[i]);
        for (int r = 1; r <= 10; r++)
        {
            for (int i = 0; i < 16; i++) s[i] = Sbox[s[i]];
            ShiftRows(s);
            if (r < 10) MixColumns(s);
            for (int i = 0; i < 16; i++) s[i] ^= roundKeys[r * 16 + i];
        }
        s.CopyTo(output);
    }

    public void DecryptBlock(ReadOnlySpan<byte> input, Span<byte> output)
    {
        if (mode != 0) { Decrypt(Vector128.Create(input.Slice(0, 16))).CopyTo(output); return; }
        Span<byte> s = stackalloc byte[16];
        for (int i = 0; i < 16; i++) s[i] = (byte)(input[i] ^ roundKeys[160 + i]);
        for (int r = 9; r >= 0; r--)
        {
            InvShiftRows(s);
            for (int i = 0; i < 16; i++) s[i] = InvSbox[s[i]];
            for (int i = 0; i < 16; i++) s[i] ^= roundKeys[r * 16 + i];
            if (r > 0) InvMixColumns(s);
        }
        s.CopyTo(output);
    }

    static void ShiftRows(Span<byte> s)
    {
        Span<byte> t = stackalloc byte[16];
        for (int c = 0; c < 4; c++) for (int r = 0; r < 4; r++) t[c * 4 + r] = s[((c + r) % 4) * 4 + r];
        t.CopyTo(s);
    }

    static void InvShiftRows(Span<byte> s)
    {
        Span<byte> t = stackalloc byte[16];
        for (int c = 0; c < 4; c++) for (int r = 0; r < 4; r++) t[((c + r) % 4) * 4 + r] = s[c * 4 + r];
        t.CopyTo(s);
    }

    static void MixColumns(Span<byte> s)
    {
        for (int c = 0; c < 4; c++)
        {
            byte a0 = s[c * 4], a1 = s[c * 4 + 1], a2 = s[c * 4 + 2], a3 = s[c * 4 + 3];
            s[c * 4] = (byte)(Mul(a0, 2) ^ Mul(a1, 3) ^ a2 ^ a3);
            s[c * 4 + 1] = (byte)(a0 ^ Mul(a1, 2) ^ Mul(a2, 3) ^ a3);
            s[c * 4 + 2] = (byte)(a0 ^ a1 ^ Mul(a2, 2) ^ Mul(a3, 3));
            s[c * 4 + 3] = (byte)(Mul(a0, 3) ^ a1 ^ a2 ^ Mul(a3, 2));
        }
    }

    static void InvMixColumns(Span<byte> s)
    {
        for (int c = 0; c < 4; c++)
        {
            byte a0 = s[c * 4], a1 = s[c * 4 + 1], a2 = s[c * 4 + 2], a3 = s[c * 4 + 3];
            s[c * 4] = (byte)(Mul(a0, 14) ^ Mul(a1, 11) ^ Mul(a2, 13) ^ Mul(a3, 9));
            s[c * 4 + 1] = (byte)(Mul(a0, 9) ^ Mul(a1, 14) ^ Mul(a2, 11) ^ Mul(a3, 13));
            s[c * 4 + 2] = (byte)(Mul(a0, 13) ^ Mul(a1, 9) ^ Mul(a2, 14) ^ Mul(a3, 11));
            s[c * 4 + 3] = (byte)(Mul(a0, 11) ^ Mul(a1, 13) ^ Mul(a2, 9) ^ Mul(a3, 14));
        }
    }

    public void DecryptEcb(Span<byte> data)
    {
        for (int i = 0; i + 16 <= data.Length; i += 16) DecryptBlock(data.Slice(i, 16), data.Slice(i, 16));
    }

    // AES-CTR over data whose first byte sits at a 16-byte boundary; counter is advanced past it.
    public void Ctr(Span<byte> data, Span<byte> counter)
    {
        Span<byte> stream = stackalloc byte[16];
        for (int i = 0; i < data.Length; i += 16)
        {
            if (mode != 0)
            {
                var ks = Encrypt(Vector128.Create((ReadOnlySpan<byte>)counter));
                int n = Math.Min(16, data.Length - i);
                if (n == 16)
                {
                    var v = Vector128.Create((ReadOnlySpan<byte>)data.Slice(i, 16)) ^ ks;
                    v.CopyTo(data.Slice(i, 16));
                }
                else
                {
                    ks.CopyTo(stream);
                    for (int k = 0; k < n; k++) data[i + k] ^= stream[k];
                }
            }
            else
            {
                EncryptBlock(counter, stream);
                int n = Math.Min(16, data.Length - i);
                for (int k = 0; k < n; k++) data[i + k] ^= stream[k];
            }
            for (int k = 15; k >= 0; k--) if (++counter[k] != 0) break;
        }
    }
}
