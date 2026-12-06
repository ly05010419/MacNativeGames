// The game's text in every language a mod has none of (2026-12-06, user "做": Nayru Water Dress brings English text
// only; in a Chinese game its new outfit had no name).
//
// TKMM's merger merges a mod's text into each language it is given, taking the mod's nearest language whole where the
// mod has none of that one (MalsMerger.GetBestMals). Nayru's English text is a whole playable-Riju text (1,025 changed
// lines in 211 files: "Link" made "Riju"), so taken whole it would put English over a Chinese game's lines. Here, for a
// game language a mod has no text in, the mod brings only the entries the game has none of (its new items' names and
// captions, new places), from its nearest language: a text file of that language, made from the nearest one's
// changelog without the lines the game already has, added to the mod's changelog before TkMerger merges it, so the
// merger writes it, compresses it and sizes it as any text. A language every mod with text leaves without new entries
// is not written; one some mod has gets an empty file from the others, so none of them is taken whole there.
using MessageStudio.Formats.BinaryText;
using Revrs;
using SarcFile = SarcLibrary.Sarc;
using TkSharp.Core;
using TkSharp.Core.Models;
using TkSharp.Merging.Mergers;

namespace MngTkmm;

/// <summary>A changelog's source with some files made here in front of its own.</summary>
internal sealed class OverlaySource(ITkSystemSource inner, IReadOnlyDictionary<string, byte[]> files) : ITkSystemSource
{
    public Stream OpenRead(string relativeFilePath)
        => files.TryGetValue(relativeFilePath, out var data) ? new MemoryStream(data, writable: false) : inner.OpenRead(relativeFilePath);

    public bool Exists(string relativeFilePath) => files.ContainsKey(relativeFilePath) || inner.Exists(relativeFilePath);

    public ITkSystemSource GetRelative(string relativeSourcePath) => inner.GetRelative(relativeSourcePath);

    public IEnumerable<string> EnumerateRomfsBuckets() => inner.EnumerateRomfsBuckets();
}

internal static class MngMals
{
    private const TkFileAttributes Attributes = TkFileAttributes.HasZsExtension | TkFileAttributes.IsProductFile;

    /// <summary>"USen" of "Mals/USen.Product.sarc".</summary>
    public static string LocaleOf(string malsFile) => malsFile.Length >= 9 ? malsFile[5..9] : "";

    /// <summary>The changelogs with a text file for every game language each lacks (new entries only, or empty where
    /// another mod has that language), and the languages to merge: those some changelog then has.</summary>
    public static (List<TkChangelog> Changelogs, string[] Locales, int Added) ForEveryLanguage(
        IReadOnlyList<TkChangelog> changelogs, IReadOnlyCollection<string> gameLocales, ITkRom rom)
    {
        Dictionary<string, SarcFile?> vanilla = [];
        var made = changelogs.Select(_ => new Dictionary<string, byte[]>()).ToList();
        var added = 0;
        for (var i = 0; i < changelogs.Count; i++) {
            var changelog = changelogs[i];
            if (changelog.MalsFiles.Count == 0 || changelog.Source is null) {
                continue;
            }
            var have = changelog.MalsFiles.Select(LocaleOf).ToHashSet();
            foreach (var locale in gameLocales.Where(locale => !have.Contains(locale))) {
                var best = new[] { changelog }.SelectMals(locale).First().MalsFile;
                if (NewEntries(changelog.Source, best, rom, vanilla) is not ({ } file, var count)) {
                    continue;
                }
                made[i][$"Mals/{locale}{best[9..]}"] = file;
                added += count;
            }
        }
        bool Has(int i, string locale) => changelogs[i].MalsFiles.Any(f => LocaleOf(f) == locale) || made[i].Keys.Any(f => LocaleOf(f) == locale);
        var locales = gameLocales.Where(locale => Enumerable.Range(0, changelogs.Count).Any(i => Has(i, locale))).ToArray();
        List<TkChangelog> result = [];
        for (var i = 0; i < changelogs.Count; i++) {
            var changelog = changelogs[i];
            if (changelog.MalsFiles.Count > 0 && changelog.Source is not null) {
                var suffix = changelog.MalsFiles[0][9..];
                foreach (var locale in locales.Where(locale => !Has(i, locale))) {
                    made[i][$"Mals/{locale}{suffix}"] = EmptySarc();
                }
            }
            result.Add(made[i].Count == 0 ? changelog : WithFiles(changelog, made[i]));
        }
        return (result, locales, added);
    }

    /// <summary>The entries of a mod's text changelog the game has none of in that language, as a changelog of the same
    /// form (a SARC of MSBT changelogs); null when there are none or it is not one.</summary>
    private static (byte[], int)? NewEntries(ITkSystemSource source, string malsFile, ITkRom rom, Dictionary<string, SarcFile?> vanilla)
    {
        byte[] data;
        using (var stream = source.OpenRead($"romfs/{malsFile}")) {
            using MemoryStream ms = new();
            stream.CopyTo(ms);
            data = ms.ToArray();
        }
        if (data.Length < 4 || data[0] != (byte)'S' || data[1] != (byte)'A' || data[2] != (byte)'R' || data[3] != (byte)'C') {
            return null;
        }
        var locale = LocaleOf(malsFile);
        if (!vanilla.TryGetValue(locale, out var game)) {
            using var buffer = rom.GetVanilla(rom.CanonicalToRelativePath($"Mals/{locale}.Product.sarc", Attributes));
            vanilla[locale] = game = buffer.IsEmpty ? null : SarcFile.FromBinary(buffer.Span.ToArray());
        }
        var changes = SarcFile.FromBinary(data);
        SarcFile result = [];
        var count = 0;
        foreach (var (name, member) in changes) {
            if (!name.EndsWith(".msbt", StringComparison.Ordinal)) {
                continue;
            }
            var msbt = Msbt.FromBinary(member);
            Msbt? known = game is not null && game.TryGetValue(name, out var gameMember) ? Msbt.FromBinary(gameMember) : null;
            Msbt fresh = [];
            foreach (var (label, entry) in msbt) {
                if (known is null || !known.ContainsKey(label)) {
                    fresh[label] = entry;
                }
            }
            if (fresh.Count == 0) {
                continue;
            }
            using var output = result.OpenWrite(name);
            fresh.WriteBinary(output);
            count += fresh.Count;
        }
        if (result.Count == 0) {
            return null;
        }
        using MemoryStream written = new();
        result.Write(written, changes.Endianness);
        return (written.ToArray(), count);
    }

    private static byte[] EmptySarc()
    {
        SarcFile empty = [];
        using MemoryStream written = new();
        empty.Write(written, Endianness.Little);
        return written.ToArray();
    }

    private static TkChangelog WithFiles(TkChangelog changelog, Dictionary<string, byte[]> files)
    {
        var copy = new TkChangelog {
            BuilderVersion = changelog.BuilderVersion, GameVersion = changelog.GameVersion, CheatFiles = changelog.CheatFiles,
            Source = new OverlaySource(changelog.Source!, files.ToDictionary(kv => $"romfs/{kv.Key}", kv => kv.Value)),
        };
        copy.ChangelogFiles.AddRange(changelog.ChangelogFiles);
        copy.MalsFiles.AddRange(changelog.MalsFiles);
        copy.MalsFiles.AddRange(files.Keys);
        copy.PatchFiles.AddRange(changelog.PatchFiles);
        copy.SubSdkFiles.AddRange(changelog.SubSdkFiles);
        copy.ExeFiles.AddRange(changelog.ExeFiles);
        copy.Reserved1.AddRange(changelog.Reserved1);
        copy.Reserved2.AddRange(changelog.Reserved2);
        return copy;
    }
}
