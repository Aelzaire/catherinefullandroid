// C entry points for the game (platform/shader_translation_android.inc).
using System.Runtime.InteropServices;
using System.Text;

namespace Catherine.ShaderTranslator;

public static unsafe class Exports
{
    static byte* Copy(ReadOnlySpan<byte> data, bool terminate)
    {
        var p = (byte*)NativeMemory.Alloc((nuint)(data.Length + (terminate ? 1 : 0)));
        data.CopyTo(new Span<byte>(p, data.Length));
        if (terminate) p[data.Length] = 0;
        return p;
    }

    static byte* Text(string s) => Copy(Encoding.UTF8.GetBytes(s ?? ""), true);

    // 1: *spv/*spv_size hold the SPIR-V and *resources the resource record (as results.tsv); 0: *error says why.
    // Free each returned pointer with catherine_shader_free.
    [UnmanagedCallersOnly(EntryPoint = "catherine_shader_translate")]
    public static int Translate(byte* code, nint codeSize, byte* control, nint controlSize, byte** spv, nint* spvSize,
                                byte** resources, byte** error)
    {
        *spv = null; *spvSize = 0; *resources = null; *error = null;
        try
        {
            byte[] c = new ReadOnlySpan<byte>(code, (int)codeSize).ToArray();
            byte[] k = new byte[0x800];
            new ReadOnlySpan<byte>(control, (int)Math.Min(controlSize, 0x800)).CopyTo(k);
            var r = SpirvHarness.Program.Translate(c, k, out byte[] binary);
            if (binary == null) { *error = Text("translation failed: " + r.Error); return 0; }
            binary = SpirvBinarySanitizer.Sanitize(binary);
            *spv = Copy(binary, false);
            *spvSize = binary.Length;
            *resources = Text(r.Resources);
            return 1;
        }
        catch (Exception e)
        {
            *error = Text(e.GetType().Name + ": " + e.Message);
            return 0;
        }
    }

    static string Str(byte* p) => p == null ? "" : Marshal.PtrToStringUTF8((nint)p) ?? "";

    // Prepares <out_dir> for playing from the extracted game folder <game> (DumpSetup). 1: ready; 0: *error says why.
    [UnmanagedCallersOnly(EntryPoint = "catherine_dump_prepare")]
    public static int DumpPrepare(byte* game, byte* outDir, byte** error)
    {
        *error = null;
        try
        {
            if (!DumpSetup.Ready(Str(game), Str(outDir))) DumpSetup.Prepare(Str(game), Str(outDir));
            return 1;
        }
        catch (Exception e)
        {
            *error = Text(e.Message);
            return 0;
        }
    }

    // Translates the game's shaders into <cache_dir> ahead of play. Returns the number translated, -1 on failure.
    [UnmanagedCallersOnly(EntryPoint = "catherine_dump_bake")]
    public static int DumpBake(byte* game, byte* outDir, byte* cacheDir, int threads)
    {
        try { return DumpSetup.Bake(Str(game), Str(outDir), Str(cacheDir), threads); }
        catch (Exception e) { Console.Error.WriteLine("Shader bake failed: " + e.Message); return -1; }
    }

    [UnmanagedCallersOnly(EntryPoint = "catherine_shader_free")]
    public static void Free(void* p) => NativeMemory.Free(p);
}
