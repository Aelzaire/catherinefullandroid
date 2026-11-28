// The asset setup's SpirvSanitizer (asset_setup/SpirvSanitizer.cs) on the SPIR-V words, without SPIRV-Tools (which
// Android does not have): drop the fragment shader interlock capability and extension when nothing uses them, and in
// vertex-only modules drop unused trailing ClipDistance/CullDistance members of an output block. The rules match the
// text version: a block is shortened only when every use of it, of its Output pointer types and of their Output
// variables is a name, decoration, entry point interface or an access chain with a constant first index.
namespace Catherine.ShaderTranslator;

static class SpirvBinarySanitizer
{
    const int OpName = 5, OpMemberName = 6, OpExtension = 10, OpEntryPoint = 15, OpExecutionMode = 16, OpCapability = 17,
              OpTypeInt = 21, OpTypeStruct = 30, OpTypePointer = 32, OpConstant = 43, OpVariable = 59,
              OpAccessChain = 65, OpInBoundsAccessChain = 66, OpDecorate = 71, OpMemberDecorate = 72,
              OpExecutionModeId = 331, OpBeginInvocationInterlock = 5364, OpEndInvocationInterlock = 5365;
    const int StorageOutput = 3, DecorationBuiltIn = 11, BuiltInClipDistance = 3, BuiltInCullDistance = 4;

    readonly record struct Ins(int Offset, int Op, int Count);

    static List<Ins> Parse(uint[] w)
    {
        var list = new List<Ins>();
        for (int i = 5; i < w.Length;)
        {
            int count = (int)(w[i] >> 16), op = (int)(w[i] & 0xffff);
            if (count == 0 || i + count > w.Length) throw new InvalidDataException("malformed SPIR-V");
            list.Add(new(i, op, count));
            i += count;
        }
        return list;
    }

    // Words of a literal string operand starting at word index i (nul-terminated, padded to a word).
    static int StringWords(uint[] w, int i, int end)
    {
        int n = 0;
        while (i + n < end)
        {
            uint v = w[i + n++];
            if ((v & 0xff) == 0 || (v & 0xff00) == 0 || (v & 0xff0000) == 0 || (v & 0xff000000) == 0) break;
        }
        return n;
    }

    static bool IsTypeDeclaration(int op) => op is >= 19 and <= 38;  // OpTypeVoid .. OpTypePipe: result first, no type

    // Instructions without a result id.
    static bool NoResult(int op) => op is 0 or 3 or 4 or 5 or 6 or 8 or 10 or 14 or 15 or 16 or 17 or 56 or 62 or 63
        or 71 or 72 or 99 or 218 or 219 or 224 or 225 or 246 or 247 or 249 or 250 or 251 or 252 or 253 or 254 or 255
        or 39 /*OpTypeForwardPointer*/ or 317 /*OpNoLine*/ or 330 or 331 or 332 or 4416 or 4448 or 5364 or 5365 or 5632 or 5633;

    // Word index of the result id (0: none) and whether a result type precedes it.
    static (int result, bool typed) Layout(Ins ins)
    {
        int a = ins.Offset + 1;
        if (NoResult(ins.Op)) return (0, false);
        if (IsTypeDeclaration(ins.Op) || ins.Op is 248 /*OpLabel*/ or 11 /*OpExtInstImport*/ or 7 /*OpString*/) return (a, false);
        return (a + 1, true);
    }

    static uint ResultOf(uint[] w, Ins ins)
    {
        var (r, _) = Layout(ins);
        return r != 0 && r < ins.Offset + ins.Count ? w[r] : 0;
    }

    // The id operands of an instruction (result type included, result excluded), as spirv-dis prints them with %.
    static IEnumerable<uint> Ids(uint[] w, Ins ins)
    {
        int a = ins.Offset + 1, end = ins.Offset + ins.Count;
        switch (ins.Op)
        {
            case OpName: case OpMemberName: case OpDecorate: case OpMemberDecorate: case 5632: case 5633: case OpExecutionMode:
                if (end > a) yield return w[a];
                yield break;
            case 332 /*OpDecorateId*/: case OpExecutionModeId:
                if (end > a) yield return w[a];
                for (int i = a + 2; i < end; i++) yield return w[i];
                yield break;
            case OpEntryPoint:
            {
                yield return w[a + 1];
                for (int i = a + 2 + StringWords(w, a + 2, end); i < end; i++) yield return w[i];
                yield break;
            }
            case 8 /*OpLine*/: yield return w[a]; yield break;
            case 23 /*OpTypeVector*/: case 24 /*OpTypeMatrix*/: case 25 /*OpTypeImage*/: case 27 /*OpTypeSampledImage*/:
                yield return w[a + 1]; yield break;
            case 28 /*OpTypeArray*/: yield return w[a + 1]; yield return w[a + 2]; yield break;
            case 29 /*OpTypeRuntimeArray*/: yield return w[a + 1]; yield break;
            case OpTypeStruct: case 33 /*OpTypeFunction*/:
                for (int i = a + 1; i < end; i++) yield return w[i];
                yield break;
            case OpTypePointer: yield return w[a + 2]; yield break;
            case 39 /*OpTypeForwardPointer*/: yield return w[a]; yield break;
            case OpConstant: case 50 /*OpSpecConstant*/: case 41 /*OpConstantTrue*/: case 42 /*OpConstantFalse*/:
            case 46 /*OpConstantNull*/: yield return w[a]; yield break;
            case OpVariable:
                yield return w[a];
                if (end > a + 3) yield return w[a + 3];
                yield break;
            case 12 /*OpExtInst*/:
                yield return w[a]; yield return w[a + 2];
                for (int i = a + 4; i < end; i++) yield return w[i];
                yield break;
            case 61 /*OpLoad*/: yield return w[a]; yield return w[a + 2]; yield break;  // memory operands are literals
            case 62 /*OpStore*/: case 63 /*OpCopyMemory*/: yield return w[a]; yield return w[a + 1]; yield break;
            case 81 /*OpCompositeExtract*/: yield return w[a]; yield return w[a + 2]; yield break;
            case 82 /*OpCompositeInsert*/: case 79 /*OpVectorShuffle*/:
                yield return w[a]; yield return w[a + 2]; yield return w[a + 3]; yield break;
            case 246 /*OpLoopMerge*/: yield return w[a]; yield return w[a + 1]; yield break;
            case 247 /*OpSelectionMerge*/: yield return w[a]; yield break;
            case 250 /*OpBranchConditional*/: yield return w[a]; yield return w[a + 1]; yield return w[a + 2]; yield break;
            case 251 /*OpSwitch*/:
                yield return w[a]; yield return w[a + 1];
                for (int i = a + 3; i < end; i += 2) yield return w[i];  // 32-bit selectors (Ryujinx uses int)
                yield break;
            case 54 /*OpFunction*/: yield return w[a]; yield return w[a + 3]; yield break;  // control mask is literal
            default:
            {
                if (IsTypeDeclaration(ins.Op) || ins.Op is OpCapability or OpExtension or 11 or 14 or 3 or 4 or 7 or 330 or 248 or 0 or 317)
                    yield break;
                // Value instructions whose operands are all ids. Image instructions carry a literal operand mask; it
                // can only add a spurious reference (a missed shortening), never hide a real one.
                var (r, _) = Layout(ins);
                for (int i = a; i < end; i++)
                    if (i != r) yield return w[i];
                yield break;
            }
        }
    }

    static bool IsInterlockCapability(uint c) => c is 5363 or 5378 or 5379;
    static bool IsInterlockMode(uint m) => m is >= 5366 and <= 5371;

    public static byte[] Sanitize(byte[] binary)
    {
        if (binary.Length % 4 != 0 || binary.Length < 20) throw new InvalidDataException("malformed SPIR-V");
        var w = new uint[binary.Length / 4];
        Buffer.BlockCopy(binary, 0, w, 0, binary.Length);
        var list = Parse(w);

        bool interlock = list.Any(i => i.Op is OpBeginInvocationInterlock or OpEndInvocationInterlock ||
                                       (i.Op is OpExecutionMode or OpExecutionModeId && i.Count > 2 && IsInterlockMode(w[i.Offset + 2])));

        var shortened = new Dictionary<uint, int>();
        var entries = list.Where(i => i.Op == OpEntryPoint).ToList();
        if (entries.All(i => w[i.Offset + 1] == 0 /*Vertex*/))
        {
            var defs = new Dictionary<uint, Ins>();
            var refs = new Dictionary<uint, List<Ins>>();
            var constants = new Dictionary<uint, int>();
            var candidates = new Dictionary<uint, HashSet<int>>();
            foreach (var i in list) { uint r = ResultOf(w, i); if (r != 0) defs[r] = i; }
            foreach (var i in list)
            {
                foreach (uint id in Ids(w, i).Distinct())
                {
                    if (!refs.TryGetValue(id, out var l)) refs[id] = l = new();
                    l.Add(i);
                }
                if (i.Op == OpConstant && defs.TryGetValue(w[i.Offset + 1], out var t) && t.Op == OpTypeInt)
                    constants[w[i.Offset + 2]] = (int)w[i.Offset + 3];
                if (i.Op == OpMemberDecorate && i.Count == 5 && w[i.Offset + 3] == DecorationBuiltIn &&
                    w[i.Offset + 4] is BuiltInClipDistance or BuiltInCullDistance)
                {
                    if (!candidates.TryGetValue(w[i.Offset + 1], out var s)) candidates[w[i.Offset + 1]] = s = new();
                    s.Add((int)w[i.Offset + 2]);
                }
            }
            foreach (var (block, members) in candidates)
            {
                if (!defs.TryGetValue(block, out var def) || def.Op != OpTypeStruct) continue;
                bool valid = true, output = false;
                var used = new HashSet<int>();
                foreach (var r in refs.GetValueOrDefault(block, new()))
                {
                    if (r.Op is OpName or OpDecorate or OpMemberName or OpMemberDecorate)
                    {
                        if (w[r.Offset + 1] != block) valid = false;
                        continue;
                    }
                    if (r.Op != OpTypePointer || r.Count != 4 || w[r.Offset + 2] != StorageOutput || w[r.Offset + 3] != block) { valid = false; break; }
                    uint pointer = w[r.Offset + 1];
                    foreach (var d in refs.GetValueOrDefault(pointer, new()))
                    {
                        if (d.Op == OpName && w[d.Offset + 1] == pointer) continue;
                        if (d.Op != OpVariable || d.Count != 4 || w[d.Offset + 1] != pointer || w[d.Offset + 3] != StorageOutput) { valid = false; break; }
                        output = true;
                        uint variable = w[d.Offset + 2];
                        foreach (var u in refs.GetValueOrDefault(variable, new()))
                        {
                            if (u.Op == OpEntryPoint) continue;  // only the interface list holds ids besides the function
                            if (u.Op is OpName or OpDecorate && w[u.Offset + 1] == variable) continue;
                            if (u.Op is not (OpAccessChain or OpInBoundsAccessChain) || u.Count < 5 || w[u.Offset + 3] != variable ||
                                !constants.TryGetValue(w[u.Offset + 4], out int member)) { valid = false; break; }
                            used.Add(member);
                        }
                    }
                }
                if (!valid || !output) continue;
                int total = def.Count - 2, keep = total;
                while (keep > 1 && members.Contains(keep - 1) && !used.Contains(keep - 1)) keep--;
                if (keep < total) shortened[block] = keep;
            }
        }

        bool changed = false;
        var outWords = new List<uint>(w.Length);
        for (int k = 0; k < 5; k++) outWords.Add(w[k]);
        foreach (var i in list)
        {
            if (!interlock && ((i.Op == OpCapability && IsInterlockCapability(w[i.Offset + 1])) ||
                               (i.Op == OpExtension && ExtensionName(w, i) == "SPV_EXT_fragment_shader_interlock")))
            {
                changed = true;
                continue;
            }
            if (i.Op == OpTypeStruct && shortened.TryGetValue(w[i.Offset + 1], out int n))
            {
                outWords.Add((uint)((n + 2) << 16 | OpTypeStruct));
                for (int k = 1; k < 2 + n; k++) outWords.Add(w[i.Offset + k]);
                changed = true;
                continue;
            }
            if (i.Op is OpMemberName or OpMemberDecorate && shortened.TryGetValue(w[i.Offset + 1], out n) && w[i.Offset + 2] >= n)
            {
                changed = true;
                continue;
            }
            for (int k = 0; k < i.Count; k++) outWords.Add(w[i.Offset + k]);
        }
        if (!changed) return binary;
        var result = new byte[outWords.Count * 4];
        Buffer.BlockCopy(outWords.ToArray(), 0, result, 0, result.Length);
        return result;
    }

    static string ExtensionName(uint[] w, Ins i)
    {
        var bytes = new byte[(i.Count - 1) * 4];
        Buffer.BlockCopy(w, (i.Offset + 1) * 4, bytes, 0, bytes.Length);
        int z = Array.IndexOf(bytes, (byte)0);
        return System.Text.Encoding.ASCII.GetString(bytes, 0, z < 0 ? bytes.Length : z);
    }
}
