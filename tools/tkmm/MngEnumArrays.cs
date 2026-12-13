// The array type of every [Flags] enum of the libraries that read and write models with Syroot.BinaryData (#2551).
//
// Syroot.BinaryData 2.0.1, which BfresLibrary reads and saves models with, checks a value of a [Flags] enum it reads or
// writes strictly that is not one named value with Enum.GetValues(Type) (EnumExtensions.IsValid), and that needs the enum's
// array type. NativeAOT builds only the array types the program names, so a model with both of its shape's flags set
// (BfresLibrary.ShapeFlags 6) could not be saved: "'BfresLibrary.ShapeFlags[]' is missing native code or metadata", and
// the merge of Weapons of Legend Redux failed. Kept names each such enum's array; tkmm_merge --check-enums (build.py runs it
// on every build) calls Enum.GetValues on every [Flags] enum those libraries hold and fails, naming it, when one is missing.
using System.Reflection;
using System.Text.Json.Nodes;

namespace MngTkmm;

internal static class MngEnumArrays
{
    // the libraries whose models and textures are read and written with Syroot.BinaryData's strict enum checks
    private static readonly Assembly[] Libraries = [
        typeof(BfresLibrary.ResFile).Assembly, typeof(Syroot.BinaryData.BinaryDataReader).Assembly,
        typeof(Syroot.NintenTools.NSW.Bntx.BntxFile).Assembly, typeof(Syroot.Maths.Vector3F).Assembly,
    ];

    // each [Flags] enum's array, made here so that NativeAOT builds its type (Array.Empty<T> makes a T[]): the ten the check
    // finds in a build of TkSharp 7e901488 with BfresLibrary 1.6.0 (2026-12-14; without these all ten are missing). Eight of
    // them are read or written with the strict enum methods (ReadEnum<T>(true), Write<T>(T, true); a scan of the libraries'
    // code, 2026-12-14): ShapeFlags, ShapeAnimFlags, MaterialAnimFlags, CameraAnimFlags, FogAnimFlags, LightAnimFlags,
    // GX2SurfaceUse and Bntx's AccessFlags. The libraries' other eight [Flags] enums, which the program keeps no metadata for
    // (the check cannot see them), never are.
    internal static readonly Array[] Kept = [
        Array.Empty<BfresLibrary.BoneAnimFlagsBase>(), Array.Empty<BfresLibrary.CameraAnimFlags>(),
        Array.Empty<BfresLibrary.FogAnimFlags>(), Array.Empty<BfresLibrary.GX2.GX2SurfaceUse>(),
        Array.Empty<BfresLibrary.LightAnimField>(), Array.Empty<BfresLibrary.LightAnimFlags>(),
        Array.Empty<BfresLibrary.MaterialAnim.MaterialAnimFlags>(), Array.Empty<BfresLibrary.ShapeAnimFlags>(),
        Array.Empty<BfresLibrary.ShapeFlags>(), Array.Empty<Syroot.NintenTools.NSW.Bntx.GFX.AccessFlags>(),
    ];

    // One line of JSON: how many [Flags] enums were checked and the ones whose values cannot be listed; status 0 when every
    // one can (and there was one to check: none would mean the check saw nothing).
    internal static int Check(TextWriter output)
    {
        GC.KeepAlive(Kept);
        var missing = new JsonArray();
        string? first = null;
        var count = 0;
        foreach (var library in Libraries) {
            Type?[] types;
            try {
                types = library.GetTypes();
            }
            catch (ReflectionTypeLoadException e) {
                types = e.Types;
            }
            foreach (var type in types) {
                if (type is null || !type.IsEnum || !type.IsDefined(typeof(FlagsAttribute), false)) {
                    continue;
                }
                count++;
                try {
                    _ = Enum.GetValues(type);
                }
                catch (NotSupportedException e) {
                    missing.Add((JsonNode?)type.FullName);
                    first ??= e.Message;
                }
            }
        }
        output.WriteLine(new JsonObject { ["checked"] = count, ["missing"] = missing, ["first_failure"] = first }.ToJsonString());
        return count > 0 && missing.Count == 0 ? 0 : 1;
    }
}
