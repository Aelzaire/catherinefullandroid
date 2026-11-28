// Source-generated JSON for the required-files list: NativeAOT has no reflection-based serializer code for
// AssetManifest's types (Dictionary<int,uint> and friends), so AssetManifest.Load cannot be used here.
using System.Text.Json;
using System.Text.Json.Serialization;

namespace Catherine.AssetSetup;

[JsonSourceGenerationOptions(PropertyNameCaseInsensitive = true)]
[JsonSerializable(typeof(AssetManifest))]
partial class ManifestJson : JsonSerializerContext
{
    public static global::Catherine.AssetSetup.AssetManifest Parse(byte[] utf8)
    {
        var m = JsonSerializer.Deserialize(utf8, Default.AssetManifest) ?? throw new InvalidDataException("The required-files list is empty.");
        if (m.Version != 1 || m.Files.Count == 0 || m.Files.Count > 100000) throw new InvalidDataException("Unsupported required-files list.");
        foreach (var f in m.Files)
            if (!global::Catherine.AssetSetup.AssetManifest.SafeRelative(f.Path) || f.Size < 0) throw new InvalidDataException("Invalid required-file record: " + f.Path);
        return m;
    }
}
