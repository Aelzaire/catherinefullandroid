// Android: play straight from the user's extracted game folder (exefs/ and romfs/ as dumped), without an assets.pak.
// Prepare writes what the PC setup derives from the dump into the app's own folder: the relocated module images and
// the RomFS layout (CATHDIR1, read by imports/base/asset_folder_reader.h; its romfs/ paths stay in the game folder).
// Bake translates the game's shaders ahead of play into the runtime translator's cache.
using System.Text;
using Catherine.AssetSetup;

namespace Catherine.ShaderTranslator;

static class DumpSetup
{
    public const string Stamp = ".catherine-dump";
    static readonly uint[] CrcTable = Enumerable.Range(0, 256).Select(n =>
    {
        uint c = (uint)n;
        for (int i = 0; i < 8; i++) c = c % 2 != 0 ? 0xedb88320 ^ (c >> 1) : c >> 1;
        return c;
    }).ToArray();

    static uint Crc(ReadOnlySpan<byte> bytes)
    {
        uint c = uint.MaxValue;
        foreach (byte b in bytes) c = CrcTable[(c ^ b) & 255] ^ (c >> 8);
        return ~c;
    }

    static byte[] ManifestBytes()
    {
        using var s = typeof(DumpSetup).Assembly.GetManifestResourceStream("Catherine.AssetSetup.Manifest")
                      ?? throw new InvalidDataException("The required-files list is missing from the app.");
        using var m = new MemoryStream();
        s.CopyTo(m);
        return m.ToArray();
    }

    static AssetManifest LoadManifest(string outDir) => ManifestJson.Parse(ManifestBytes());

    static void WriteAtomic(string path, byte[] bytes)
    {
        Directory.CreateDirectory(Path.GetDirectoryName(path)!);
        string temporary = path + "." + Environment.ProcessId + ".tmp";
        File.WriteAllBytes(temporary, bytes);
        File.Move(temporary, path, true);
    }

    static string StampText(string game, byte[] manifest) =>
        (GameContainers.IsSpec(game) ? "containers=" + GameContainers.Identity(game) : "game=" + Path.GetFullPath(game)) +
        "\nmanifest=" + Convert.ToHexString(SHA256.HashData(manifest)) + "\nversion=2\n";

    // XCI/NSP mode: the chosen files must hold exactly the supported release, the same RomFS layout as the manifest.
    public static GameContainers OpenContainers(string spec)
    {
        var c = GameContainers.Open(spec);
        var manifest = ManifestJson.Parse(ManifestBytes());
        string version = "Catherine: Full Body (US, title 0100BF00112C0000) with the 1.0.1 update";
        if (!c.Patched)
            throw new InvalidDataException("The 1.0.1 update was not found in the chosen files. Add the update NSP (title 0100BF00112C0800).");
        if (c.Remapped) return c;
        bool same = c.Romfs.Length == manifest.RomfsSize;
        foreach (var m in manifest.RomfsMetadata)
        {
            if (!same) break;
            byte[] expected = Convert.FromBase64String(m.Data);
            same = c.Romfs.ReadBytes(m.Offset, expected.Length).AsSpan().SequenceEqual(expected);
        }
        if (same) return c;
        // Same files in another arrangement: read each file from where these files have it.
        Dictionary<string, (long Offset, long Size)> index;
        try { index = RomfsIndex.Read(c.Romfs); }
        catch (InvalidDataException) { throw new InvalidDataException($"The chosen files are not {version} (the game data can't be read; check prod.keys)."); }
        var ranges = new List<(long, long, long, byte[]?)>();
        int missing = 0, wrong = 0;
        string example = "";
        foreach (var f in manifest.Files.Where(f => f.RomfsOffset >= 0))
        {
            if (!index.TryGetValue(f.Path, out var at)) { missing++; example = f.Path + " is missing"; continue; }
            if (at.Size != f.Size) { wrong++; example = $"{f.Path} is {at.Size} bytes, expected {f.Size}"; continue; }
            ranges.Add((f.RomfsOffset, f.Size, at.Offset, null));
        }
        if (missing + wrong > 0)
            throw new InvalidDataException($"The chosen files are not {version}: {missing} game files missing and {wrong} different ({example}).");
        foreach (var m in manifest.RomfsMetadata)
        {
            byte[] bytes = Convert.FromBase64String(m.Data);
            ranges.Add((m.Offset, bytes.Length, 0, bytes));
        }
        Console.Error.WriteLine($"Game files: RomFS arranged differently ({c.Romfs.Length} bytes); reading {ranges.Count} ranges by file");
        c.Romfs = new RemappedStorage(c.Romfs, manifest.RomfsSize, ranges);
        c.Remapped = true;
        return c;
    }

    // Reads bytes of a game file (a manifest path) from the extracted folder or the chosen XCI/NSP.
    static void ReadGameFile(string game, AssetManifest manifest, string path, long offset, Span<byte> output)
    {
        if (GameContainers.IsSpec(game))
        {
            var f = manifest.Files.FirstOrDefault(x => x.Path == path && x.RomfsOffset >= 0)
                    ?? throw new InvalidDataException("not a RomFS file: " + path);
            if (offset < 0 || offset > f.Size - output.Length) throw new InvalidDataException("read outside " + path);
            (GameContainers.Current ?? OpenContainers(game)).Romfs.Read(f.RomfsOffset + offset, output);
            return;
        }
        using var file = File.OpenRead(AssetManifest.Resolve(game, path));
        file.Position = offset;
        file.ReadExactly(output);
    }

    // Whether outDir already holds what Prepare would write for this game folder.
    public static bool Ready(string game, string outDir)
    {
        string stamp = Path.Combine(outDir, Stamp);
        return File.Exists(stamp) && File.ReadAllText(stamp) == StampText(game, ManifestBytes()) &&
               File.Exists(Path.Combine(outDir, ".catherine-layout.bin"));
    }

    public static void Prepare(string game, string outDir)
    {
        Directory.CreateDirectory(outDir);
        File.Delete(Path.Combine(outDir, Stamp));
        var manifest = LoadManifest(outDir);
        var locations = new Dictionary<string, string>(StringComparer.Ordinal);
        var problems = new List<string>();
        if (GameContainers.IsSpec(game))
        {
            // The ExeFS modules are copied out of the XCI/NSP; the RomFS stays in it and is checked by OpenContainers.
            var c = OpenContainers(game);
            foreach (var f in manifest.Files.Where(f => f.RomfsOffset < 0))
            {
                string name = f.Path.StartsWith("exefs/", StringComparison.Ordinal) ? f.Path[6..] : f.Path;
                if (!c.ExeFs.TryGetValue(name, out var bytes)) { problems.Add("missing " + f.Path); continue; }
                if (!f.AcceptsSize(bytes.Length)) { problems.Add($"{f.Path} is {bytes.Length} bytes, expected {f.Size}"); continue; }
                string path = Path.Combine(outDir, "exefs", name);
                WriteAtomic(path, bytes);
                locations[f.Path] = path;
            }
            c.ExeFs.Clear();  // written out; the module images are built from the files
        }
        else foreach (var f in manifest.Files)
        {
            string path = AssetManifest.Resolve(game, f.Path);
            locations[f.Path] = path;
            var info = new FileInfo(path);
            if (!info.Exists) problems.Add("missing " + f.Path);
            else if (!f.AcceptsSize(info.Length)) problems.Add($"{f.Path} is {info.Length} bytes, expected {f.Size}");
        }
        if (problems.Count > 0)
            throw new InvalidDataException((GameContainers.IsSpec(game) ? "The chosen game files do not" : "The game folder does not") + " match the supported Catherine: Full Body dump (" +
                                           problems.Count + " problems: " + string.Join("; ", problems.Take(5)) + ")");

        var modules = NsoImage.Prepare(manifest, locations);
        foreach (var (name, image) in modules) WriteAtomic(Path.Combine(outDir, name + ".image"), image);
        string results = "hash\tgroup\tstage\tstages_using\tstatus\tms\tspv_bytes\tresources\ttranslator_messages\terror\tdraw_time_queries\n";
        WriteAtomic(Path.Combine(outDir, "spirv", "results.tsv"), Encoding.UTF8.GetBytes(results));
        WriteAtomic(Path.Combine(outDir, ".catherine-folder.json"), "{}"u8.ToArray());

        using var output = new MemoryStream();
        using (var w = new BinaryWriter(output, Encoding.UTF8, true))
        {
            w.Write("CATHDIR1"u8);
            w.Write((ulong)manifest.RomfsSize);
            var runtime = modules.Keys.Select(n => n + ".image").Append("spirv/results.tsv").Order(StringComparer.Ordinal).ToList();
            w.Write((uint)runtime.Count);
            foreach (string name in runtime)
            {
                byte[] text = Encoding.ASCII.GetBytes(name), bytes = File.ReadAllBytes(Path.Combine(outDir, name));
                w.Write((ushort)text.Length); w.Write(text);
                w.Write((ulong)bytes.Length); w.Write(Crc(bytes));
            }
            var ranges = manifest.Files.Where(f => f.RomfsOffset >= 0)
                .Select(f => (Offset: f.RomfsOffset, Size: f.Size, Path: f.Path, Data: Array.Empty<byte>()))
                .Concat(manifest.RomfsMetadata.Select(m =>
                {
                    byte[] data = Convert.FromBase64String(m.Data);
                    return (Offset: m.Offset, Size: (long)data.Length, Path: "", Data: data);
                }))
                .OrderBy(r => r.Offset).ToList();
            w.Write((uint)ranges.Count);
            long end = 0;
            foreach (var r in ranges)
            {
                if (r.Offset < end || r.Size < 0 || r.Offset > manifest.RomfsSize - r.Size)
                    throw new InvalidDataException("Invalid RomFS layout in the required-files list.");
                end = r.Offset + r.Size;
                byte[] path = Encoding.ASCII.GetBytes(r.Path);
                w.Write((ulong)r.Offset); w.Write((ulong)r.Size);
                w.Write((ushort)path.Length); w.Write(path);
                if (path.Length == 0) w.Write(r.Data);
            }
        }
        WriteAtomic(Path.Combine(outDir, ".catherine-layout.bin"), output.ToArray());
        WriteAtomic(Path.Combine(outDir, Stamp), Encoding.UTF8.GetBytes(StampText(game, ManifestBytes())));
    }

    // Translates every shader of the manifest that cacheDir/<hash>/ does not hold yet. Returns the number translated.
    public static int Bake(string game, string outDir, string cacheDir, int threads)
    {
        var manifest = LoadManifest(outDir);
        var images = new Dictionary<string, byte[]>(StringComparer.Ordinal);
        foreach (var m in manifest.Modules) images[m.Name] = File.ReadAllBytes(Path.Combine(outDir, m.Name + ".image"));
        var pending = manifest.Shaders.Where(s => !File.Exists(Path.Combine(cacheDir, s.Hash, "shader.spv"))).ToList();
        Console.Error.WriteLine($"Shader bake: {manifest.Shaders.Count - pending.Count} of {manifest.Shaders.Count} already translated");
        if (pending.Count == 0) return 0;
        var started = System.Diagnostics.Stopwatch.StartNew();
        int done = 0, failed = 0;
        Parallel.ForEach(pending, new ParallelOptions { MaxDegreeOfParallelism = Math.Max(1, threads) }, s =>
        {
            try
            {
                byte[] code;
                if (s.Kind == "module")
                {
                    code = images[s.Path].AsSpan(s.Offset, s.Length).ToArray();
                }
                else
                {
                    code = new byte[s.Length];
                    ReadGameFile(game, manifest, s.Path, s.Offset, code);
                }
                if (Convert.ToHexString(SHA1.HashData(code)).ToLowerInvariant()[..16] != s.Hash)
                    throw new InvalidDataException("source hash mismatch");
                byte[] ctrl = new byte[0x800];
                foreach (var (k, v) in s.Control) BitConverter.TryWriteBytes(ctrl.AsSpan(k, 4), v);
                var r = SpirvHarness.Program.Translate(code, ctrl, out byte[] binary);
                if (binary == null) throw new InvalidDataException(r.Error);
                binary = SpirvBinarySanitizer.Sanitize(binary);
                Store(cacheDir, s.Hash, binary, r.Resources);
                int n = Interlocked.Increment(ref done);
                if (n % 250 == 0) Console.Error.WriteLine($"Shader bake: {n} / {pending.Count}");
            }
            catch (Exception e)
            {
                Interlocked.Increment(ref failed);
                Console.Error.WriteLine($"Shader bake: {s.Hash} failed: {e.Message}");
            }
        });
        Console.Error.WriteLine($"Shader bake: translated {done}, failed {failed} in {started.Elapsed.TotalSeconds:F1} s");
        return done;
    }

    // The cache layout of platform/shader_translation_linux.inc: <cache>/<hash>/shader.spv and shader.resources,
    // written to a temporary folder and renamed so a reader never sees half of it.
    public static void Store(string cacheDir, string hash, byte[] spv, string resources)
    {
        string target = Path.Combine(cacheDir, hash);
        if (File.Exists(Path.Combine(target, "shader.spv"))) return;
        string temporary = Path.Combine(cacheDir, "." + hash + "." + Environment.CurrentManagedThreadId + ".tmp");
        Directory.CreateDirectory(temporary);
        File.WriteAllBytes(Path.Combine(temporary, "shader.spv"), spv);
        File.WriteAllText(Path.Combine(temporary, "shader.resources"), resources);
        try { Directory.Move(temporary, target); }
        catch (IOException) { Directory.Delete(temporary, true); }  // translated by the game meanwhile
    }
}
