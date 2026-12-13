// tkmm_merge: TKMM packages (.tkcl) -> an ordinary mod folder (romfs/, exefs/), merged by TKMM's own merger (TkSharp,
// MIT) against the player's own game files. The builder's mod tool then adds the folder like any other mod.
//
//   tkmm_merge --romfs <app>/Contents/Resources/totk/extracted/<version>/romfs [--image <romfs.bin>] --cache <folder>
//              --out <new folder> [--work <folder>] [--tables <folder>] <package.tkcl or mod folder>...
//
// --tables: TkSharp's tables made from the game's files (MngTables.cs), downloaded by the builder on the player's Mac;
// with them a mod made for another version of the game (its game data list, its resource database rows, its models'
// materials) is read as TKMM reads it. Without them such a mod fails as before.
//
// Several packages are merged together in the order given (a later one wins where two change the same thing, as in
// TKMM's own profile list), so their edits of one file, the size table included, are combined instead of one replacing
// the other. Of each option group the package's default options are taken (TKMM's own defaults: a required group with
// none takes its first option). One line of JSON on stdout says what was merged; a failure is one line on stderr and
// exit status 1, and no output folder.
//
//   tkmm_merge --check-enums     the values of every [Flags] enum the model libraries check strictly (MngEnumArrays.cs)
using System.Text.Json.Nodes;
using TkSharp.Core;
using TkSharp.Core.Models;
using TkSharp.IO;
using TkSharp.IO.Readers;
using TkSharp.IO.Writers;
using TkSharp.Merging;
using TkSharp.Merging.ChangelogBuilders.GameData;

namespace MngTkmm;

internal sealed class WorkSystem(string root) : ITkSystemProvider
{
    public ITkModWriter GetSystemWriter(TkModContext context, bool enableRomfsBucketing = true)
        => new FolderModWriter(Path.Combine(root, context.Id.ToString()));

    public ITkSystemSource GetSystemSource(string relativeFolderPath)
        => new TkSystemSource(Path.Combine(root, relativeFolderPath));
}

internal sealed class RomOf(ITkRom rom) : ITkRomProvider
{
    public ITkRom GetRom() => rom;
}

internal static class Program
{
    private static readonly int[] GameDataVersions = [110, 140];   // GameDataCache._gameDataVersions

    private static int Main(string[] args)
    {
        try {
            return Run(args);
        }
        catch (Exception e) {
            for (var inner = e; inner is not null; inner = inner.InnerException) {   // the cause first-hand, not "a type initializer threw"
                Console.Error.WriteLine($"tkmm_merge: {inner.GetType().Name}: {inner.Message}");
            }
            if (Environment.GetEnvironmentVariable("TKMM_MERGE_TRACE") == "1") {
                Console.Error.WriteLine(e);
            }
            return 1;
        }
    }

    private static int Run(string[] args)
    {
        // TkSharp's libraries print as they work (a merged UI archive's strings: 160 KB for Legend of Samus); stdout is
        // this program's one line of JSON, so their output goes nowhere (to stderr with TKMM_MERGE_TRACE=1).
        var stdout = Console.Out;
        Console.SetOut(Environment.GetEnvironmentVariable("TKMM_MERGE_TRACE") == "1" ? Console.Error : TextWriter.Null);
        if (args is ["--check-enums"]) {   // build.py and the tests: every [Flags] enum a model's strict checks can meet lists its values (#2551)
            return MngEnumArrays.Check(stdout);
        }
        GC.KeepAlive(MngEnumArrays.Kept);
        string? romfs = null, image = null, cache = null, output = null, work = null, tables = null;
        List<string> packages = [];
        for (var i = 0; i < args.Length; i++) {
            string Value() => i + 1 < args.Length ? args[++i] : throw new ArgumentException($"{args[i]} needs a value");
            switch (args[i]) {
                case "--romfs": romfs = Value(); break;
                case "--image": image = Value(); break;
                case "--cache": cache = Value(); break;
                case "--out": output = Value(); break;
                case "--work": work = Value(); break;
                case "--tables": tables = Value(); break;
                default:
                    if (args[i].StartsWith("--", StringComparison.Ordinal)) {
                        throw new ArgumentException($"unknown option {args[i]}");
                    }
                    packages.Add(args[i]);
                    break;
            }
        }
        if (romfs is null || cache is null || output is null || packages.Count == 0) {
            Console.Error.WriteLine("usage: tkmm_merge --romfs <folder> [--image <romfs.bin>] --cache <folder> --out <new folder> [--work <folder>] [--tables <folder>] <package.tkcl>...");
            return 2;
        }
        if (Path.Exists(output)) {
            throw new IOException($"{output} exists already");
        }
        if (tables is not null && !Directory.Exists(tables)) {
            throw new DirectoryNotFoundException($"{tables} (the tables) is no folder");
        }
        MngTables.Folder = tables;   // before any table is read (their readers load once)

        work ??= output + ".work";
        if (Directory.Exists(work)) {
            Directory.Delete(work, recursive: true);
        }
        Directory.CreateDirectory(work);
        var staging = output + ".partial";
        if (Directory.Exists(staging)) {
            Directory.Delete(staging, recursive: true);
        }

        try {
            using var rom = new MngRom(romfs, image, cache, Console.Error);
            var system = new WorkSystem(work);
            var reader = new TkPackReader(system);
            List<TkChangelog> changelogs = [];
            JsonArray report = [];
            var folders = new FolderModReader(system, new RomOf(rom));
            if (packages.Any(Directory.Exists)) {
                // reading a folder starts with TkSharp's game data cache: this version's list from the player's files, the
                // other versions made from it with the delta tables (GameDataCache.Cache, when the changelog builder
                // starts). Without the tables those are left empty, so a mod changing another version's game data list
                // fails to merge; one for this version merges. An empty one left by a run without them is made again.
                TkChangelogBuilder.Init(new RomOf(rom), cache);
                var gameDataCache = Path.Combine(cache, ".gdcache");
                Directory.CreateDirectory(gameDataCache);
                var current = GameDataCache.GetNearestGameDataVersion(rom.GameVersion);
                var deltas = tables is not null && GameDataVersions.All(version => version == current
                    || File.Exists(Path.Combine(tables, $"TkSharp.Merging.Resources.GameDataDelta.GameDataDelta.{current}-{version}.gdldelta")));
                foreach (var version in GameDataVersions) {   // GameDataCache's versions; with every file there it makes none
                    var file = Path.Combine(gameDataCache, $"{version}.gdcache");
                    if (deltas) {
                        if (File.Exists(file) && new FileInfo(file).Length == 0) {
                            File.Delete(file);
                        }
                    }
                    else if (version == current) {
                        using var list = ((ITkRom)rom).GetVanilla("GameData/GameDataList.Product.byml", TkFileAttributes.HasZsExtension);
                        File.WriteAllBytes(file, list.Span);   // as GameDataCache.Cache writes it
                    }
                    else if (!File.Exists(file)) {
                        File.WriteAllBytes(file, []);
                    }
                }
            }
            foreach (var package in packages) {
                // a folder is a plain mod (romfs/, exefs/), read as TKMM imports one: its changes against the player's
                // files, its size tables of other versions left out (the merge writes this version's)
                using var stream = Directory.Exists(package) ? null : File.OpenRead(package);
                var mod = (stream is null
                              ? folders.ReadMod(new TkModContext(input: package)).AsTask().GetAwaiter().GetResult()
                              : reader.ReadMod(new TkModContext(input: package, stream: stream), stream).AsTask().GetAwaiter().GetResult())
                          ?? throw new InvalidDataException($"{package}: not a TKMM package or mod folder");
                changelogs.Add(mod.Changelog);
                JsonArray groups = [];
                foreach (var group in mod.OptionGroups) {
                    var chosen = group.DefaultSelectedOptions.ToList();
                    if (chosen.Count == 0 && group.Type is OptionGroupType.SingleRequired or OptionGroupType.MultiRequired
                        && group.Options.Count > 0) {
                        chosen.Add(group.Options[0]);
                    }
                    changelogs.AddRange(chosen.OrderBy(option => option.Priority).Select(option => option.Changelog));
                    groups.Add((JsonNode)new JsonObject {
                        ["name"] = group.Name, ["type"] = group.Type.ToString(),
                        ["options"] = new JsonArray([.. group.Options.Select(option => (JsonNode?)option.Name)]),
                        ["chosen"] = new JsonArray([.. chosen.Select(option => (JsonNode?)option.Name)]),
                    });
                }
                var code = mod.Changelog.PatchFiles.Count + mod.Changelog.SubSdkFiles.Count + mod.Changelog.ExeFiles.Count;
                report.Add((JsonNode)new JsonObject {
                    ["package"] = Path.GetFileName(package), ["name"] = mod.Name, ["version"] = mod.Version,
                    ["author"] = mod.Author, ["game_version"] = mod.Changelog.GameVersion,
                    ["files"] = mod.Changelog.ChangelogFiles.Count, ["code"] = code,
                    ["cheats"] = mod.Changelog.CheatFiles.Count, ["groups"] = groups,
                });
            }

            // every language of the game gets the mods' new text, none of it another language's lines (MngMals.cs)
            var (texts, locales, textAdded) = MngMals.ForEveryLanguage(changelogs, rom.MalsLocales(), rom);
            Directory.CreateDirectory(staging);
            var merger = new TkMerger(new FolderModWriter(staging), rom, locales, ipsOutputFolderPath: Path.Combine(staging, "exefs"));
            merger.Merge(texts);
            // TkMerger always writes an IPS with TKMM's own defaults (the shop parameter limit raised to 512), code the
            // packages did not ask for: kept only when one of them brings code patches of its own.
            if (changelogs.Sum(changelog => changelog.PatchFiles.Count) == 0 && Directory.Exists(Path.Combine(staging, "exefs"))) {
                foreach (var ips in Directory.GetFiles(Path.Combine(staging, "exefs"), "*.ips")) {
                    File.Delete(ips);
                }
                if (!Directory.EnumerateFileSystemEntries(Path.Combine(staging, "exefs")).Any()) {
                    Directory.Delete(Path.Combine(staging, "exefs"));
                }
            }
            Directory.Move(staging, output);

            var written = Directory.EnumerateFiles(output, "*", SearchOption.AllDirectories).Count();
            var summary = new JsonObject {
                ["game_version"] = rom.GameVersion, ["out"] = output, ["written"] = written, ["packages"] = report,
                ["text_languages"] = new JsonArray([.. locales.Select(locale => (JsonNode?)locale)]), ["text_added"] = textAdded,
            };
            stdout.WriteLine(summary.ToJsonString());
            return 0;
        }
        finally {
            if (Directory.Exists(staging)) {
                Directory.Delete(staging, recursive: true);
            }
            Directory.Delete(work, recursive: true);
        }
    }
}
