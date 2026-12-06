// Compiled into TkSharp.Merging by tools/tkmm/build.py, which points TkSharp's five reads of its embedded tables here
// (RsdbIndex, RsdbCache, GameDataIndex, GameDataDelta, MaterialDiff). Those tables are made from the game's files, so
// tkmm_merge carries none of them (no_game_data.targets): the builder downloads them on the player's Mac from TkSharp's
// own repository at the pinned commit, checks their SHA-256 (tools/builder/mod_tkmm.py, TABLES) and passes the folder
// (tkmm_merge --tables). A table that is not there is read as before: the program's own resource (none, or the empty
// MaterialDiff), so a mod that needs one fails with TkSharp's own error, as it did.
using System.Reflection;

namespace TkSharp.Merging;

public static class MngTables
{
    /// <summary>The folder of downloaded tables, each named as its resource (TkSharp.Merging.Resources.RsdbCache.bpcc).</summary>
    public static string? Folder { get; set; }

    public static Stream? Open(Assembly assembly, string name)
    {
        if (Folder is not null) {
            var file = Path.Combine(Folder, name);
            if (File.Exists(file)) {
                return File.OpenRead(file);
            }
        }
        return assembly.GetManifestResourceStream(name);
    }
}
