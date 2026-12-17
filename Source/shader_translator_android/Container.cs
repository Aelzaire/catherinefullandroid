// Android: read Catherine: Full Body straight from the user's own XCI/NSP files and the 1.0.1 update NSP, decrypted
// with the user's own prod.keys. Nothing is extracted: the patched RomFS is read on demand (base program NCA's RomFS,
// overlaid by the update's BKTR patch), and only the four ExeFS modules are copied out for the module images.
//
// Formats: XCI (gamecard image, root HFS0 with a "secure" partition), NSP (PFS0), NCA3 (header AES-XTS with
// header_key; section keys from the key area with key_area_key_application_XX, or a title key from the NSP's ticket
// with titlekek_XX), PFS0/HierarchicalSha256 ExeFS, IVFC RomFS, BKTR indirect + AesCtrEx patch storage.
using System.Buffers;
using System.Buffers.Binary;
using System.Text;
using Microsoft.Win32.SafeHandles;

namespace Catherine.ShaderTranslator;

abstract class Storage
{
    public abstract long Length { get; }
    // Reads exactly dst.Length bytes at offset, which must lie inside the storage.
    public abstract void Read(long offset, Span<byte> dst);

    public byte[] ReadBytes(long offset, int count)
    {
        var b = new byte[count];
        Read(offset, b);
        return b;
    }

    protected void Check(long offset, int count, string what)
    {
        if (offset < 0 || count < 0 || offset > Length - count)
            throw new InvalidDataException($"Read outside {what} ({offset:x} + {count:x} of {Length:x})");
    }
}

sealed class FileStorage : Storage
{
    readonly SafeFileHandle handle;
    readonly long start, length;
    public readonly string Name;

    public FileStorage(SafeFileHandle handle, long start, long length, string name)
    {
        this.handle = handle; this.start = start; this.length = length; Name = name;
    }

    public override long Length => length;
    public FileStorage Sub(long offset, long size, string name)
    {
        if (offset < 0 || size < 0 || offset > length - size) throw new InvalidDataException(name + " lies outside " + Name);
        return new FileStorage(handle, start + offset, size, name);
    }

    public override void Read(long offset, Span<byte> dst)
    {
        if (offset < 0 || offset > length - dst.Length) throw new InvalidDataException(Name + " is truncated");
        long position = start + offset;
        while (dst.Length > 0)
        {
            int n = RandomAccess.Read(handle, dst, position);
            if (n <= 0) throw new InvalidDataException(Name + " is truncated");
            dst = dst[n..];
            position += n;
        }
    }
}

sealed class SubStorage(Storage inner, long start, long length) : Storage
{
    public override long Length => length;
    public override void Read(long offset, Span<byte> dst)
    {
        Check(offset, dst.Length, "a RomFS");
        inner.Read(start + offset, dst);
    }
}

// An NCA section under AES-CTR. Offsets are section-relative; the counter's lower half is the NCA-absolute offset / 16.
sealed class CtrStorage(FileStorage nca, long sectionStart, long length, Aes128 aes, byte[] upper) : Storage
{
    public override long Length => length;
    public override void Read(long offset, Span<byte> dst)
    {
        Check(offset, dst.Length, "an NCA section");
        CtrRead(nca, aes, upper, sectionStart + offset, dst);
    }

    // Reads dst at NCA-absolute position abs, decrypted with the 8-byte upper counter.
    public static void CtrRead(FileStorage nca, Aes128 aes, ReadOnlySpan<byte> upper, long abs, Span<byte> dst)
    {
        if (dst.Length == 0) return;
        long aligned = abs & ~15L;
        int lead = (int)(abs - aligned), total = (lead + dst.Length + 15) & ~15;
        byte[] buffer = ArrayPool<byte>.Shared.Rent(total);
        try
        {
            var span = buffer.AsSpan(0, total);
            long available = nca.Length - aligned;
            if (available < total) { span.Slice((int)available).Clear(); nca.Read(aligned, span[..(int)available]); }
            else nca.Read(aligned, span);
            Span<byte> counter = stackalloc byte[16];
            upper.CopyTo(counter);
            BinaryPrimitives.WriteInt64BigEndian(counter[8..], aligned >> 4);
            aes.Ctr(span, counter);
            span.Slice(lead, dst.Length).CopyTo(dst);
        }
        finally { ArrayPool<byte>.Shared.Return(buffer); }
    }
}

// The update's patch section: each range has its own counter generation (BKTR AesCtrEx), or is stored in the clear.
sealed class AesCtrExStorage : Storage
{
    readonly FileStorage nca;
    readonly long sectionStart, length;
    readonly Aes128 aes;
    readonly byte[] upper;
    readonly long[] offsets;
    readonly byte[] encryption;
    readonly uint[] generations;

    public AesCtrExStorage(FileStorage nca, long sectionStart, long length, Aes128 aes, byte[] upper, byte[] table, int count, long end)
    {
        this.nca = nca; this.sectionStart = sectionStart; this.aes = aes; this.upper = upper;
        var entries = BucketTree.Entries(table, count, 0x10);
        offsets = new long[entries.Count]; encryption = new byte[entries.Count]; generations = new uint[entries.Count];
        for (int i = 0; i < entries.Count; i++)
        {
            var e = table.AsSpan(entries[i], 0x10);
            offsets[i] = BinaryPrimitives.ReadInt64LittleEndian(e);
            encryption[i] = e[8];
            generations[i] = BinaryPrimitives.ReadUInt32LittleEndian(e[12..]);
            if (i > 0 && offsets[i] <= offsets[i - 1]) throw new InvalidDataException("Unsorted update encryption table");
        }
        if (offsets.Length == 0 || offsets[0] != 0) throw new InvalidDataException("Invalid update encryption table");
        this.length = Math.Min(length, end);
    }

    public override long Length => length;
    public override void Read(long offset, Span<byte> dst)
    {
        Check(offset, dst.Length, "the update's patch data");
        Span<byte> counter = stackalloc byte[8];
        upper.AsSpan(0, 4).CopyTo(counter);
        while (dst.Length > 0)
        {
            int i = Array.BinarySearch(offsets, offset);
            if (i < 0) i = ~i - 1;
            long end = i + 1 < offsets.Length ? offsets[i + 1] : length;
            int take = (int)Math.Min(dst.Length, end - offset);
            if (encryption[i] == 1) nca.Read(sectionStart + offset, dst[..take]);
            else
            {
                BinaryPrimitives.WriteUInt32BigEndian(counter[4..], generations[i]);
                CtrStorage.CtrRead(nca, aes, counter, sectionStart + offset, dst[..take]);
            }
            dst = dst[take..];
            offset += take;
        }
    }
}

// BKTR indirect storage: the patched section, assembled from ranges of the base section (0) and the patch (1).
sealed class IndirectStorage : Storage
{
    readonly Storage[] sources;
    readonly long[] virtualOffsets, physicalOffsets;
    readonly int[] indexes;
    readonly long length;

    public IndirectStorage(Storage[] sources, byte[] table, int count, long end)
    {
        this.sources = sources;
        var entries = BucketTree.Entries(table, count, 0x14);
        virtualOffsets = new long[entries.Count]; physicalOffsets = new long[entries.Count]; indexes = new int[entries.Count];
        for (int i = 0; i < entries.Count; i++)
        {
            var e = table.AsSpan(entries[i], 0x14);
            virtualOffsets[i] = BinaryPrimitives.ReadInt64LittleEndian(e);
            physicalOffsets[i] = BinaryPrimitives.ReadInt64LittleEndian(e[8..]);
            indexes[i] = BinaryPrimitives.ReadInt32LittleEndian(e[16..]);
            if (indexes[i] is < 0 or > 1 || i > 0 && virtualOffsets[i] <= virtualOffsets[i - 1])
                throw new InvalidDataException("Invalid update patch table");
        }
        if (virtualOffsets.Length == 0 || virtualOffsets[0] != 0) throw new InvalidDataException("Invalid update patch table");
        length = end;
    }

    public override long Length => length;
    public override void Read(long offset, Span<byte> dst)
    {
        Check(offset, dst.Length, "the patched RomFS");
        while (dst.Length > 0)
        {
            int i = Array.BinarySearch(virtualOffsets, offset);
            if (i < 0) i = ~i - 1;
            long end = i + 1 < virtualOffsets.Length ? virtualOffsets[i + 1] : length;
            int take = (int)Math.Min(dst.Length, end - offset);
            sources[indexes[i]].Read(physicalOffsets[i] + (offset - virtualOffsets[i]), dst[..take]);
            dst = dst[take..];
            offset += take;
        }
    }
}

static class BucketTree
{
    const int NodeSize = 0x4000;

    // LibHac's BucketTree layout: one L1 node, L2 nodes when the entry sets outnumber an L1 node's offsets, then the sets.
    static (long NodeStorage, int Sets, int PerSet) Layout(int entrySize, int count)
    {
        int perSet = (NodeSize - 16) / entrySize, sets = (count + perSet - 1) / perSet, offsetsPerNode = (NodeSize - 16) / 8;
        int l2 = 0;
        if (sets > offsetsPerNode)
        {
            int l2Count = (sets + offsetsPerNode - 1) / offsetsPerNode;
            if (l2Count > offsetsPerNode) throw new InvalidDataException("The update's patch table is too large");
            l2 = (sets - (offsetsPerNode - (l2Count - 1)) + offsetsPerNode - 1) / offsetsPerNode;
        }
        return ((1L + l2) * NodeSize, sets, perSet);
    }

    public static long TableSize(int entrySize, int count)
    {
        if (count <= 0) return 0;
        var (nodes, sets, _) = Layout(entrySize, count);
        return nodes + (long)sets * NodeSize;
    }

    // Positions of each entry in the table: the entry sets follow the node storage, each a 16-byte header and entries.
    public static List<int> Entries(byte[] table, int count, int entrySize)
    {
        var positions = new List<int>(Math.Max(0, count));
        if (count <= 0) return positions;
        var (nodeStorage, sets, perSet) = Layout(entrySize, count);
        for (int s = 0; s < sets; s++)
        {
            long set = nodeStorage + (long)s * NodeSize;
            if (set + NodeSize > table.Length) throw new InvalidDataException("Truncated update table");
            int n = BinaryPrimitives.ReadInt32LittleEndian(table.AsSpan((int)set + 4));
            int expected = Math.Min(perSet, count - s * perSet);
            if (n != expected) throw new InvalidDataException("Unexpected update table layout");
            for (int k = 0; k < n; k++) positions.Add((int)set + 16 + k * entrySize);
        }
        return positions;
    }

    public static long EndOffset(byte[] table) => BinaryPrimitives.ReadInt64LittleEndian(table.AsSpan(8));
}

sealed class KeySet
{
    readonly Dictionary<string, byte[]> keys = new(StringComparer.OrdinalIgnoreCase);
    public readonly Dictionary<string, byte[]> TitleKeys = new(StringComparer.OrdinalIgnoreCase);  // rights id -> encrypted

    public static KeySet Load(string path)
    {
        var set = new KeySet();
        foreach (string raw in File.ReadAllLines(path))
        {
            string line = raw.Trim();
            int eq = line.IndexOf('=');
            if (line.Length == 0 || line[0] == ';' || line[0] == '#' || eq <= 0) continue;
            string name = line[..eq].Trim(), value = line[(eq + 1)..].Trim();
            try { set.keys[name] = Convert.FromHexString(value); } catch (FormatException) { }
        }
        if (!set.keys.ContainsKey("header_key"))
            throw new InvalidDataException("The keys file has no header_key. Choose your console's prod.keys.");
        return set;
    }

    public byte[] Get(string name, int length)
    {
        if (!keys.TryGetValue(name, out var k) || k.Length != length)
            throw new InvalidDataException($"prod.keys has no {name}, which this game needs. Dump newer keys from your console.");
        return k;
    }
}

sealed class Nca
{
    public readonly string Name;
    public readonly FileStorage Raw;
    public readonly byte[] Header;
    public readonly ulong TitleId;
    public readonly int ContentType, KeyGeneration;
    readonly KeySet keys;
    byte[]? sectionKey;

    public Nca(FileStorage raw, string name, KeySet keys)
    {
        Raw = raw; Name = name; this.keys = keys;
        if (raw.Length < 0xC00) throw new InvalidDataException(name + " is not an NCA");
        Header = raw.ReadBytes(0, 0xC00);
        byte[] hk = keys.Get("header_key", 32);
        XtsDecrypt(Header, hk.AsSpan(0, 16), hk.AsSpan(16, 16));
        string magic = Encoding.ASCII.GetString(Header, 0x200, 4);
        if (magic != "NCA3") throw new InvalidDataException(name + ": unsupported NCA (" + (magic.All(char.IsAsciiLetterOrDigit) ? magic : "bad header key?") + ")");
        ContentType = Header[0x205];
        TitleId = BinaryPrimitives.ReadUInt64LittleEndian(Header.AsSpan(0x210));
        int generation = Math.Max(Header[0x206], Header[0x220]);
        KeyGeneration = generation > 0 ? generation - 1 : 0;
    }

    bool HasRightsId => Header.AsSpan(0x230, 16).IndexOfAnyExcept((byte)0) >= 0;

    byte[] SectionKey()
    {
        if (sectionKey != null) return sectionKey;
        if (HasRightsId)
        {
            string rights = Convert.ToHexString(Header, 0x230, 16);
            if (!keys.TitleKeys.TryGetValue(rights, out var encrypted))
                throw new InvalidDataException($"{Name} needs the title key from its ticket (rights ID {rights}), but no ticket for it is in the chosen files.");
            var key = new byte[16];
            new Aes128(keys.Get($"titlekek_{KeyGeneration:x2}", 16)).DecryptBlock(encrypted, key);
            return sectionKey = key;
        }
        if (Header[0x207] != 0) throw new InvalidDataException(Name + " uses a system key area, not a game one");
        var area = Header.AsSpan(0x300, 0x40).ToArray();
        new Aes128(keys.Get($"key_area_key_application_{KeyGeneration:x2}", 16)).DecryptEcb(area);
        return sectionKey = area.AsSpan(0x20, 16).ToArray();
    }

    public ReadOnlySpan<byte> FsHeader(int i) => Header.AsSpan(0x400 + i * 0x200, 0x200);

    public bool SectionExists(int i)
    {
        long start = BinaryPrimitives.ReadUInt32LittleEndian(Header.AsSpan(0x240 + i * 16));
        long end = BinaryPrimitives.ReadUInt32LittleEndian(Header.AsSpan(0x244 + i * 16));
        return end > start;
    }

    public (long Start, long Length) SectionRange(int i)
    {
        long start = BinaryPrimitives.ReadUInt32LittleEndian(Header.AsSpan(0x240 + i * 16)) * 0x200L;
        long end = BinaryPrimitives.ReadUInt32LittleEndian(Header.AsSpan(0x244 + i * 16)) * 0x200L;
        if (end <= start || end > Raw.Length) throw new InvalidDataException($"{Name}: section {i} lies outside the file");
        return (start, end - start);
    }

    // The 8-byte upper counter of a section: its secure value and generation, big-endian.
    public byte[] Upper(int i)
    {
        var fs = FsHeader(i);
        var upper = new byte[8];
        for (int k = 0; k < 8; k++) upper[k] = fs[0x147 - k];
        return upper;
    }

    public Aes128 Aes() => new(SectionKey());

    // A plain section (no encryption or AES-CTR), decrypted, section-relative.
    public Storage OpenSection(int i)
    {
        var (start, length) = SectionRange(i);
        int encryption = FsHeader(i)[4];
        return encryption switch
        {
            1 => Raw.Sub(start, length, Name),
            3 => new CtrStorage(Raw, start, length, Aes(), Upper(i)),
            _ => throw new InvalidDataException($"{Name}: section {i} uses unsupported encryption {encryption}")
        };
    }

    // IVFC level 5 (the RomFS itself) within a section.
    public (long Offset, long Size) RomfsLevel(int i)
    {
        var fs = FsHeader(i);
        if (fs[3] != 3 || Encoding.ASCII.GetString(fs.Slice(8, 4)) != "IVFC") throw new InvalidDataException($"{Name}: section {i} is not a RomFS");
        return (BinaryPrimitives.ReadInt64LittleEndian(fs[0x90..]), BinaryPrimitives.ReadInt64LittleEndian(fs[0x98..]));
    }

    public int FindSection(int fsType)
    {
        for (int i = 0; i < 4; i++)
            if (SectionExists(i) && FsHeader(i)[2] == fsType) return i;
        return -1;
    }

    // Nintendo's AES-XTS: 0x200-byte sectors from 0, the sector number big-endian in the tweak.
    static void XtsDecrypt(byte[] data, ReadOnlySpan<byte> dataKey, ReadOnlySpan<byte> tweakKey)
    {
        var d = new Aes128(dataKey);
        var t = new Aes128(tweakKey);
        Span<byte> tweak = stackalloc byte[16], block = stackalloc byte[16];
        for (int sector = 0; sector * 0x200 < data.Length; sector++)
        {
            tweak.Clear();
            BinaryPrimitives.WriteInt64BigEndian(tweak[8..], sector);
            t.EncryptBlock(tweak, tweak);
            for (int j = 0; j < 0x200; j += 16)
            {
                var c = data.AsSpan(sector * 0x200 + j, 16);
                for (int k = 0; k < 16; k++) block[k] = (byte)(c[k] ^ tweak[k]);
                d.DecryptBlock(block, block);
                for (int k = 0; k < 16; k++) c[k] = (byte)(block[k] ^ tweak[k]);
                int carry = 0;
                for (int k = 0; k < 16; k++)
                {
                    int next = tweak[k] >> 7;
                    tweak[k] = (byte)((tweak[k] << 1) | carry);
                    carry = next;
                }
                if (carry != 0) tweak[0] ^= 0x87;
            }
        }
    }
}

// The game's RomFS and ExeFS from the chosen files: a spec file of "keys=<prod.keys>" and "file=<xci/nsp>" lines.
sealed class GameContainers
{

    static readonly object OpenLock = new();
    static GameContainers? current;
    static string? currentSpec;
    public static GameContainers? Current => current;

    public Storage Romfs = null!;
    public readonly Dictionary<string, byte[]> ExeFs = new(StringComparer.Ordinal);
    public bool Patched, Remapped;
    public ulong BaseTitleId;
    public DumpSetup.Release? Selected;  // which release the game files are (its required-files list)
    readonly List<SafeFileHandle> handles = new();

    public static bool IsSpec(string path) => File.Exists(path) && !Directory.Exists(path);

    public static GameContainers Open(string spec)
    {
        lock (OpenLock)
        {
            string text = File.ReadAllText(spec);
            if (current != null && currentSpec == text) return current;
            var c = new GameContainers();
            c.Load(text, spec);
            current = c;
            currentSpec = text;
            return c;
        }
    }

    // What the prepared module images depend on: the spec and each chosen file's size and time.
    public static string Identity(string spec)
    {
        var sb = new StringBuilder();
        foreach (var (kind, path) in Lines(File.ReadAllText(spec)))
        {
            var info = new FileInfo(path);
            sb.Append(kind).Append('=').Append(path).Append('|').Append(info.Exists ? info.Length : -1).Append('|')
              .Append(info.Exists ? info.LastWriteTimeUtc.Ticks : 0).Append('\n');
        }
        return sb.ToString();
    }

    static IEnumerable<(string Kind, string Path)> Lines(string text)
    {
        foreach (string raw in text.Split('\n'))
        {
            string line = raw.Trim();
            int eq = line.IndexOf('=');
            if (eq > 0) yield return (line[..eq].Trim(), line[(eq + 1)..].Trim());
        }
    }

    FileStorage OpenFile(string path)
    {
        if (!File.Exists(path)) throw new FileNotFoundException("A chosen game file is missing: " + path);
        var h = File.OpenHandle(path, FileMode.Open, FileAccess.Read, FileShare.Read, FileOptions.RandomAccess);
        handles.Add(h);
        return new FileStorage(h, 0, RandomAccess.GetLength(h), Path.GetFileName(path));
    }

    static List<(string Name, FileStorage Data)> Partition(FileStorage s, string what)
    {
        var head = s.ReadBytes(0, (int)Math.Min(0x10, s.Length));
        string magic = Encoding.ASCII.GetString(head, 0, 4);
        bool hfs = magic == "HFS0";
        if (!hfs && magic != "PFS0") throw new InvalidDataException(what + " is not a valid " + (what.EndsWith(".xci", StringComparison.OrdinalIgnoreCase) ? "XCI" : "NSP") + " (no PFS0/HFS0 header; NSZ/XCZ compressed files are not supported)");
        int count = BinaryPrimitives.ReadInt32LittleEndian(head.AsSpan(4)), strings = BinaryPrimitives.ReadInt32LittleEndian(head.AsSpan(8));
        int entrySize = hfs ? 0x40 : 0x18;
        if (count is < 0 or > 10000 || strings is < 0 or > 1 << 20) throw new InvalidDataException(what + " has an invalid file table");
        int tableSize = 0x10 + count * entrySize + strings;
        var table = s.ReadBytes(0, tableSize);
        var list = new List<(string, FileStorage)>();
        for (int i = 0; i < count; i++)
        {
            var e = table.AsSpan(0x10 + i * entrySize);
            long offset = BinaryPrimitives.ReadInt64LittleEndian(e), size = BinaryPrimitives.ReadInt64LittleEndian(e[8..]);
            int nameOffset = BinaryPrimitives.ReadInt32LittleEndian(e[16..]);
            int nameStart = 0x10 + count * entrySize + nameOffset;
            if (nameOffset < 0 || nameStart >= tableSize) throw new InvalidDataException(what + " has an invalid file name");
            int nameEnd = Array.IndexOf(table, (byte)0, nameStart);
            if (nameEnd < 0) nameEnd = tableSize;
            string name = Encoding.UTF8.GetString(table, nameStart, nameEnd - nameStart);
            list.Add((name, s.Sub(tableSize + offset, size, name)));
        }
        return list;
    }

    // The files that hold NCAs and tickets: an NSP's top level, or an XCI's secure partition.
    List<(string Name, FileStorage Data)> Contents(string path)
    {
        var file = OpenFile(path);
        string what = Path.GetFileName(path);
        if (file.Length >= 0x200 && Encoding.ASCII.GetString(file.ReadBytes(0x100, 4)) == "HEAD")
        {
            var header = file.ReadBytes(0x130, 16);
            // 0x130: the root HFS0's offset; 0x138 is only its header's size, and its partitions run to the end.
            long rootOffset = BinaryPrimitives.ReadInt64LittleEndian(header);
            var root = Partition(file.Sub(rootOffset, file.Length - rootOffset, what), what);
            var all = new List<(string, FileStorage)>();
            foreach (var (name, data) in root)
                if (name == "secure" || name == "normal" && data.Length > 0x10)
                    try { all.AddRange(Partition(data, what)); } catch (InvalidDataException) when (name != "secure") { }
            return all;
        }
        return Partition(file, what);
    }

    void Load(string text, string spec)
    {
        string? keysPath = null;
        var files = new List<string>();
        foreach (var (kind, path) in Lines(text))
        {
            if (kind == "keys") keysPath = path;
            else if (kind == "file") files.Add(path);
        }
        if (files.Count == 0) throw new InvalidDataException("No XCI or NSP file was chosen.");
        if (keysPath == null || !File.Exists(keysPath))
            throw new InvalidDataException("prod.keys was not found. Choose your console's prod.keys on the game files screen.");
        var keys = KeySet.Load(keysPath);

        var ncas = new List<(string Name, FileStorage Data)>();
        foreach (string path in files)
            foreach (var (name, data) in Contents(path))
            {
                if (name.EndsWith(".tik", StringComparison.OrdinalIgnoreCase) && data.Length >= 0x2C0)
                {
                    var tik = data.ReadBytes(0, 0x2C0);
                    if (tik[0x281] != 0) throw new InvalidDataException(name + " is a personalized ticket, which only the console that bought it can use. Use a dump with a common ticket.");
                    keys.TitleKeys[Convert.ToHexString(tik, 0x2A0, 16)] = tik.AsSpan(0x180, 16).ToArray();
                }
                else if (name.EndsWith(".nca", StringComparison.OrdinalIgnoreCase) && !name.EndsWith(".cnmt.nca", StringComparison.OrdinalIgnoreCase))
                    ncas.Add((name, data));
                else if (name.EndsWith(".ncz", StringComparison.OrdinalIgnoreCase))
                    throw new InvalidDataException(Path.GetFileName(path) + " is compressed (NSZ/XCZ). Use the uncompressed XCI or NSP.");
            }

        // Any region's base game: the program NCA whose RomFS is not a patch. Which release it is comes from its
        // executable (DumpSetup.SelectManifest), as on PC. An update's program NCA carries the base title ID (or
        // base | 0x800) and its RomFS is a BKTR patch (encryption 4).
        var bases = new List<Nca>();
        var patches = new List<Nca>();
        foreach (var (name, data) in ncas)
        {
            var nca = new Nca(data, name, keys);
            if (nca.ContentType != 0) continue;
            Console.Error.WriteLine($"Game files: {name} title {nca.TitleId:X16} keygen {nca.KeyGeneration} sections " +
                string.Join(" ", Enumerable.Range(0, 4).Where(nca.SectionExists).Select(i => $"{i}:fs{nca.FsHeader(i)[2]}/hash{nca.FsHeader(i)[3]}/enc{nca.FsHeader(i)[4]}")));
            bool isPatch = Enumerable.Range(0, 4).Any(i => nca.SectionExists(i) && nca.FsHeader(i)[4] == 4);
            (isPatch ? patches : bases).Add(nca);
        }
        if (bases.Count == 0)
            throw new InvalidDataException(patches.Count > 0
                ? "Only an update was found in the chosen files. Add the base game (XCI or NSP) as well."
                : "No game was found in the chosen files.");
        var distinct = bases.Select(b => b.TitleId).Distinct().ToList();
        if (distinct.Count > 1)
            throw new InvalidDataException("The chosen files hold more than one game (" + string.Join(", ", distinct.Select(t => t.ToString("X16"))) + "). Choose one game.");
        Nca base_ = bases[0];
        BaseTitleId = base_.TitleId;
        Nca? update = patches.FirstOrDefault(p => p.TitleId == base_.TitleId || p.TitleId == (base_.TitleId | 0x800));
        foreach (var p in patches.Where(p => p != update))
            Console.Error.WriteLine($"Game files: ignoring {p.Name} (title {p.TitleId:X16}), an update for another game");

        // The ExeFS: the update's when there is one, since the update replaces the game's code. Only the Western
        // release takes an update (as on PC); a Japanese or Chinese/Korean game plays from its base files.
        var baseExeFs = ReadExeFs(base_);
        var selected = DumpSetup.SelectManifest(baseExeFs.GetValueOrDefault("main"));
        if (selected != null && selected.Id != "western" && update != null)
        {
            Console.Error.WriteLine($"Game files: {selected.Label} game; its update is not supported, so it is ignored");
            update = null;
        }
        var programExeFs = update != null ? ReadExeFs(update) : baseExeFs;
        if (update != null) selected = DumpSetup.SelectManifest(programExeFs.GetValueOrDefault("main"));
        foreach (var (k, v) in programExeFs) ExeFs[k] = v;
        Selected = selected ?? throw new InvalidDataException(
            $"This version of Catherine: Full Body (title {base_.TitleId:X16}{(update != null ? ", with its update" : "")}) is not supported. " +
            "Supported: the Western release with or without the 1.0.1 update, and the Japanese and Chinese/Korean releases.");
        Console.Error.WriteLine($"Game files: {Selected.Label} release{(update != null ? " with its update" : "")}");

        int baseRomfs = base_.FindSection(0);
        if (baseRomfs < 0) throw new InvalidDataException(base_.Name + " has no RomFS");
        var baseSection = base_.OpenSection(baseRomfs);
        if (update == null)
        {
            var (offset, size) = base_.RomfsLevel(baseRomfs);
            Romfs = new SubStorage(baseSection, offset, size);
            return;
        }

        int patchIndex = update.FindSection(0);
        if (patchIndex < 0) throw new InvalidDataException(update.Name + " has no RomFS patch");
        var patchFs = update.FsHeader(patchIndex);
        if (patchFs[4] != 4) throw new InvalidDataException(update.Name + " is not a BKTR patch (encryption " + patchFs[4] + ")");
        var (patchStart, patchLength) = update.SectionRange(patchIndex);
        var aes = update.Aes();
        byte[] upper = update.Upper(patchIndex);
        var plain = new CtrStorage(update.Raw, patchStart, patchLength, aes, upper);

        long indirectOffset = BinaryPrimitives.ReadInt64LittleEndian(patchFs[0x100..]), indirectSize = BinaryPrimitives.ReadInt64LittleEndian(patchFs[0x108..]);
        int indirectCount = BinaryPrimitives.ReadInt32LittleEndian(patchFs[0x118..]);
        long exOffset = BinaryPrimitives.ReadInt64LittleEndian(patchFs[0x120..]), exSize = BinaryPrimitives.ReadInt64LittleEndian(patchFs[0x128..]);
        int exCount = BinaryPrimitives.ReadInt32LittleEndian(patchFs[0x138..]);
        if (Encoding.ASCII.GetString(patchFs.Slice(0x110, 4)) != "BKTR" || Encoding.ASCII.GetString(patchFs.Slice(0x130, 4)) != "BKTR" ||
            indirectSize > 64 << 20 || exSize > 64 << 20 || indirectSize < BucketTree.TableSize(0x14, indirectCount) || exSize < BucketTree.TableSize(0x10, exCount))
            throw new InvalidDataException(update.Name + " has an invalid patch header");
        var indirectTable = plain.ReadBytes(indirectOffset, (int)indirectSize);
        var exTable = plain.ReadBytes(exOffset, (int)exSize);
        var patch = new AesCtrExStorage(update.Raw, patchStart, indirectOffset, aes, upper, exTable, exCount, BucketTree.EndOffset(exTable));
        var indirect = new IndirectStorage(new Storage[] { baseSection, patch }, indirectTable, indirectCount, BucketTree.EndOffset(indirectTable));
        var (romfsOffset, romfsSize) = update.RomfsLevel(patchIndex);
        Romfs = new SubStorage(indirect, romfsOffset, romfsSize);
        Patched = true;
    }

    static Dictionary<string, byte[]> ReadExeFs(Nca program)
    {
        int exefs = program.FindSection(1);
        if (exefs < 0) throw new InvalidDataException(program.Name + " has no ExeFS");
        var exefsSection = program.OpenSection(exefs);
        var fs = program.FsHeader(exefs);
        long pfsOffset = BinaryPrimitives.ReadInt64LittleEndian(fs[0x40..]), pfsSize = BinaryPrimitives.ReadInt64LittleEndian(fs[0x48..]);
        var pfs = new SubStorage(exefsSection, pfsOffset, pfsSize);
        var result = new Dictionary<string, byte[]>(StringComparer.Ordinal);
        foreach (var (name, offset, size) in new MemoryFile(pfs).Files())
            if (name is "main" or "sdk" or "subsdk0" or "subsdk1" or "main.npdm") result[name] = pfs.ReadBytes(offset, checked((int)size));
        return result;
    }

    // A PFS0's file table.
    sealed class MemoryFile(Storage s)
    {
        public IEnumerable<(string Name, long Offset, long Size)> Files()
        {
            var head = s.ReadBytes(0, 0x10);
            if (Encoding.ASCII.GetString(head, 0, 4) != "PFS0") throw new InvalidDataException("The ExeFS is invalid (bad keys?)");
            int count = BinaryPrimitives.ReadInt32LittleEndian(head.AsSpan(4)), strings = BinaryPrimitives.ReadInt32LittleEndian(head.AsSpan(8));
            if (count is < 0 or > 1000 || strings is < 0 or > 1 << 20) throw new InvalidDataException("The ExeFS is invalid");
            int tableSize = 0x10 + count * 0x18 + strings;
            var table = s.ReadBytes(0, tableSize);
            var result = new List<(string, long, long)>();
            for (int i = 0; i < count; i++)
            {
                var e = table.AsSpan(0x10 + i * 0x18);
                int nameStart = 0x10 + count * 0x18 + BinaryPrimitives.ReadInt32LittleEndian(e[16..]);
                int nameEnd = Array.IndexOf(table, (byte)0, nameStart);
                if (nameEnd < 0) nameEnd = tableSize;
                result.Add((Encoding.ASCII.GetString(table, nameStart, nameEnd - nameStart),
                            tableSize + BinaryPrimitives.ReadInt64LittleEndian(e), BinaryPrimitives.ReadInt64LittleEndian(e[8..])));
            }
            return result;
        }
    }
}

// A RomFS's file table: "romfs/<path>" -> (data offset in the image, size).
static class RomfsIndex
{
    public static Dictionary<string, (long Offset, long Size)> Read(Storage romfs)
    {
        var h = romfs.ReadBytes(0, 0x50);
        long L(int o) => BinaryPrimitives.ReadInt64LittleEndian(h.AsSpan(o));
        long dirOffset = L(0x18), dirSize = L(0x20), fileOffset = L(0x38), fileSize = L(0x40), dataOffset = L(0x48);
        if (L(0) != 0x50 || dirSize is < 0x18 or > 64 << 20 || fileSize is < 0 or > 64 << 20)
            throw new InvalidDataException("The game data's RomFS header is invalid");
        var dirs = romfs.ReadBytes(dirOffset, (int)dirSize);
        var files = romfs.ReadBytes(fileOffset, (int)fileSize);
        var result = new Dictionary<string, (long, long)>(StringComparer.Ordinal);
        var pending = new Stack<(int Dir, string Path)>();
        pending.Push((0, "romfs"));
        int guard = 0;
        while (pending.Count > 0)
        {
            var (dir, path) = pending.Pop();
            if (++guard > 1_000_000 || dir < 0 || dir + 0x18 > dirs.Length) throw new InvalidDataException("The game data's RomFS directory table is invalid");
            uint child = BinaryPrimitives.ReadUInt32LittleEndian(dirs.AsSpan(dir + 8)), file = BinaryPrimitives.ReadUInt32LittleEndian(dirs.AsSpan(dir + 12));
            for (uint d = child; d != uint.MaxValue; d = BinaryPrimitives.ReadUInt32LittleEndian(dirs.AsSpan((int)d + 4)))
            {
                if (d + 0x18 > dirs.Length || ++guard > 1_000_000) throw new InvalidDataException("The game data's RomFS directory table is invalid");
                int n = BinaryPrimitives.ReadInt32LittleEndian(dirs.AsSpan((int)d + 20));
                pending.Push(((int)d, path + "/" + Encoding.UTF8.GetString(dirs, (int)d + 0x18, n)));
            }
            for (uint f = file; f != uint.MaxValue; f = BinaryPrimitives.ReadUInt32LittleEndian(files.AsSpan((int)f + 4)))
            {
                if (f + 0x20 > files.Length || ++guard > 1_000_000) throw new InvalidDataException("The game data's RomFS file table is invalid");
                var e = files.AsSpan((int)f);
                int n = BinaryPrimitives.ReadInt32LittleEndian(e[28..]);
                result[path + "/" + Encoding.UTF8.GetString(files, (int)f + 0x20, n)] =
                    (dataOffset + BinaryPrimitives.ReadInt64LittleEndian(e[8..]), BinaryPrimitives.ReadInt64LittleEndian(e[16..]));
            }
        }
        return result;
    }
}

// The manifest's RomFS layout over a RomFS whose files sit elsewhere: each file range is read from where the
// container has it, the manifest's metadata segments are served as they are, and gaps read as zeros.
sealed class RemappedStorage : Storage
{
    readonly Storage source;
    readonly long length;
    readonly long[] starts, sizes, sourceOffsets;
    readonly byte[]?[] data;

    public RemappedStorage(Storage source, long length, List<(long Start, long Size, long SourceOffset, byte[]? Data)> ranges)
    {
        this.source = source; this.length = length;
        ranges.Sort((a, b) => a.Start.CompareTo(b.Start));
        starts = ranges.Select(r => r.Start).ToArray();
        sizes = ranges.Select(r => r.Size).ToArray();
        sourceOffsets = ranges.Select(r => r.SourceOffset).ToArray();
        data = ranges.Select(r => r.Data).ToArray();
    }

    public override long Length => length;
    public override void Read(long offset, Span<byte> dst)
    {
        Check(offset, dst.Length, "the game data");
        dst.Clear();
        long end = offset + dst.Length;
        int i = Array.BinarySearch(starts, offset);
        if (i < 0) i = Math.Max(0, ~i - 1);
        for (; i < starts.Length && starts[i] < end; i++)
        {
            long first = Math.Max(offset, starts[i]), last = Math.Min(end, starts[i] + sizes[i]);
            if (last <= first) continue;
            var target = dst.Slice((int)(first - offset), (int)(last - first));
            if (data[i] is { } bytes) bytes.AsSpan((int)(first - starts[i]), target.Length).CopyTo(target);
            else source.Read(sourceOffsets[i] + (first - starts[i]), target);
        }
    }
}
