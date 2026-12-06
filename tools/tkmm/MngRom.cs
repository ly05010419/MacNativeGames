// The player's own game files as TkSharp's ITkRom: the RomFS image an app was built with (romfs.bin and its index
// runtime-index.bin, scripts/prepare_romfs_backend.py), read in place. Nothing of the game is in this program.
//
// TKMM's own ROM (ExtractedTkRom) takes two tables it ships: the checksums of every vanilla file of every version
// (Checksums.bpclt) and which pack holds each nested file (PackFileLookup.pkcache). This one ships neither:
// - "is this file vanilla" compares with the player's vanilla bytes (only this version's: a file of another version
//   counts as changed, so the merged size table lists it, which is harmless);
// - the nested-file table is made from the player's .pack.zs files the first time and kept in the cache folder, named
//   by the index's SHA-256 so another build of the game makes its own.
using System.Buffers.Binary;
using System.Security.Cryptography;
using System.Text;
using TkSharp.Core;
using TkSharp.Core.IO.Buffers;
using TkSharp.Core.IO.Parsers;

namespace MngTkmm;

public sealed class MngRom : ITkRom
{
    private readonly FileStream _image;
    private readonly Dictionary<string, (long Offset, long Size)> _files;
    private readonly Dictionary<string, string> _nested;   // nested file (canonical) -> the pack (RomFS path) holding it
    private readonly object _read = new();

    /// <param name="romfsFolder">the app's extracted/&lt;version&gt;/romfs: runtime-index.bin (and romfs.bin, unless image says)</param>
    /// <param name="image">romfs.bin when it lies elsewhere (an app built with --mac-game-data library), else null</param>
    public MngRom(string romfsFolder, string? image, string cacheFolder, TextWriter say)
    {
        var index = File.ReadAllBytes(Path.Combine(romfsFolder, "runtime-index.bin"));
        _files = ReadIndex(index);
        _image = File.OpenRead(image ?? Path.Combine(romfsFolder, "romfs.bin"));

        using (var regionLangMask = ReadRaw("System/RegionLangMask.txt")) {
            GameVersion = RegionLangMaskParser.ParseVersion(regionLangMask.Span, out var nsoBinaryId);
            NsoBinaryId = nsoBinaryId;
        }
        using (var zsDic = ReadRaw("Pack/ZsDic.pack.zs")) {
            Zstd = new TkZstd(zsDic.Span);
        }
        using (var addressTable = ReadRaw($"System/AddressTable/Product.{GameVersion}.Nin_NX_NVN.atbl.byml.zs")) {
            AddressTable = AddressTableParser.ParseAddressTable(addressTable.Span, Zstd);
        }
        using (var eventFlow = ReadRaw($"{AddressTable["Event/EventFlow/EventFlowFileEntry.Product.byml"]}.zs")) {
            EventFlowVersions = EventFlowFileEntryParser.ParseFileEntry(eventFlow.Span, Zstd);
        }
        using (var effect = ReadRaw($"{AddressTable["Effect/EffectFileInfo.Product.Nin_NX_NVN.byml"]}.zs")) {
            EffectVersions = EffectInfoParser.ParseFileEntry(effect.Span, Zstd);
        }
        using (var ai = ReadRaw($"{AddressTable["AI/FileEntry/FileEntry.Product.byml"]}.zs")) {
            AiVersions = StandardFileEntryParser.ParseStandardFileEntry(ai.Span, Zstd);
        }
        using (var logic = ReadRaw($"{AddressTable["Logic/FileEntry/FileEntry.Product.byml"]}.zs")) {
            LogicVersions = StandardFileEntryParser.ParseStandardFileEntry(logic.Span, Zstd);
        }
        using (var sequence = ReadRaw($"{AddressTable["Sequence/FileEntry/FileEntry.Product.byml"]}.zs")) {
            SequenceVersions = StandardFileEntryParser.ParseStandardFileEntry(sequence.Span, Zstd);
        }

        var key = Convert.ToHexStringLower(SHA256.HashData(index))[..16];
        _nested = NestedTable(Path.Combine(cacheFolder, $"tkmm-nested-{key}.tsv"), say);
    }

    public int GameVersion { get; }
    public string NsoBinaryId { get; }
    public TkZstd Zstd { get; }
    public IDictionary<string, string> AddressTable { get; }
    public Dictionary<string, string>.AlternateLookup<ReadOnlySpan<char>> EventFlowVersions { get; }
    public Dictionary<string, string>.AlternateLookup<ReadOnlySpan<char>> EffectVersions { get; }
    public Dictionary<string, string>.AlternateLookup<ReadOnlySpan<char>> AiVersions { get; }
    public Dictionary<string, string>.AlternateLookup<ReadOnlySpan<char>> LogicVersions { get; }
    public Dictionary<string, string>.AlternateLookup<ReadOnlySpan<char>> SequenceVersions { get; }

    /// <summary>The vanilla file (decompressed), a file nested in a pack included; empty when the game has none.</summary>
    public RentedBuffer<byte> GetVanilla(string relativeFilePath, out bool isFoundMissing)
    {
        isFoundMissing = false;
        if (_files.ContainsKey(relativeFilePath)) {
            return Decompressed(ReadRaw(relativeFilePath));
        }
        if (!_nested.TryGetValue(relativeFilePath, out var pack)) {
            return default;
        }
        var packData = Decompressed(ReadRaw(pack));
        if (Sarc.Find(packData.Span, relativeFilePath) is not var (start, end)) {
            packData.Dispose();
            isFoundMissing = true;
            return default;
        }
        packData.Slice(start, end);   // (start, end), as TkPackFileLookup.GetNested
        return packData;
    }

    public bool IsVanilla(ReadOnlySpan<char> canonical, Span<byte> src, int fileVersion)
        => IsVanillaAnyVersion(canonical, src);

    public bool IsVanillaAnyVersion(ReadOnlySpan<char> canonical, Span<byte> src)
    {
        using var vanilla = GetVanilla(canonical.ToString(), out _);
        return !vanilla.IsEmpty && vanilla.Span.SequenceEqual(src);
    }

    /// <summary>The game's text languages: USen of Mals/USen.Product.142.sarc.zs.</summary>
    public IReadOnlyList<string> MalsLocales()
        => _files.Keys.Where(path => path.StartsWith("Mals/", StringComparison.Ordinal) && path.Length > 9
                                     && path.AsSpan(9).StartsWith(".Product.") && path.EndsWith(".sarc.zs", StringComparison.Ordinal))
            .Select(path => path[5..9]).Distinct().Order(StringComparer.Ordinal).ToList();

    public void Dispose()
    {
        Zstd.Dispose();
        _image.Dispose();
    }

    private RentedBuffer<byte> ReadRaw(string path)
    {
        var (offset, size) = _files[path];
        var buffer = RentedBuffer<byte>.Allocate(checked((int)size));
        lock (_read) {
            RandomAccess.Read(_image.SafeFileHandle, buffer.Span, offset);
        }
        return buffer;
    }

    private RentedBuffer<byte> Decompressed(RentedBuffer<byte> raw)
    {
        if (!TkZstd.IsCompressed(raw.Span)) {
            return raw;
        }
        try {
            var decompressed = RentedBuffer<byte>.Allocate(TkZstd.GetDecompressedSize(raw.Span));
            Zstd.Decompress(raw.Span, decompressed.Span);
            return decompressed;
        }
        finally {
            raw.Dispose();
        }
    }

    /// <summary>runtime-index.bin: "TOTKRFS1", count, string table offset; then (offset, size, name, length) per file.</summary>
    private static Dictionary<string, (long, long)> ReadIndex(byte[] data)
    {
        if (data.Length < 24 || Encoding.ASCII.GetString(data, 0, 8) != "TOTKRFS1") {
            throw new InvalidDataException("not a RomFS index (runtime-index.bin)");
        }
        var count = checked((int)BinaryPrimitives.ReadUInt64LittleEndian(data.AsSpan(8)));
        var strings = checked((int)BinaryPrimitives.ReadUInt64LittleEndian(data.AsSpan(16)));
        if (strings != 24 + count * 24 || strings > data.Length) {
            throw new InvalidDataException("not a RomFS index (runtime-index.bin)");
        }
        var files = new Dictionary<string, (long, long)>(count);
        for (var i = 0; i < count; i++) {
            var entry = data.AsSpan(24 + i * 24);
            var offset = (long)BinaryPrimitives.ReadUInt64LittleEndian(entry);
            var size = (long)BinaryPrimitives.ReadUInt64LittleEndian(entry[8..]);
            var name = (int)BinaryPrimitives.ReadUInt32LittleEndian(entry[16..]);
            var length = (int)BinaryPrimitives.ReadUInt32LittleEndian(entry[20..]);
            files[Encoding.UTF8.GetString(data, strings + name, length - 1)] = (offset, size);
        }
        return files;
    }

    /// <summary>Which pack holds each nested file: read from the cache, or made from every Pack/**.pack.zs once.</summary>
    private Dictionary<string, string> NestedTable(string cacheFile, TextWriter say)
    {
        var nested = new Dictionary<string, string>();
        if (File.Exists(cacheFile)) {
            foreach (var line in File.ReadLines(cacheFile)) {
                var tab = line.IndexOf('\t');
                if (tab > 0) {
                    nested[line[..tab]] = line[(tab + 1)..];
                }
            }
            return nested;
        }

        var packs = _files.Keys.Where(p => p.StartsWith("Pack/", StringComparison.Ordinal)
                                           && p.EndsWith(".pack.zs", StringComparison.Ordinal)
                                           && p != "Pack/ZsDic.pack.zs")
                               .Order(StringComparer.Ordinal).ToArray();
        say.WriteLine($"tkmm: listing the files in the game's {packs.Length} packs (once for this build of the game)");
        foreach (var pack in packs) {
            using var data = Decompressed(ReadRaw(pack));
            foreach (var name in Sarc.Names(data.Span)) {
                nested.TryAdd(name, pack);   // a file shared by several packs: the first in path order
            }
        }

        Directory.CreateDirectory(Path.GetDirectoryName(cacheFile)!);
        var temporary = cacheFile + ".tmp";
        File.WriteAllLines(temporary, nested.Select(pair => $"{pair.Key}\t{pair.Value}"));
        File.Move(temporary, cacheFile, overwrite: true);
        return nested;
    }
}

/// <summary>Just enough of SARC to list and find files: SFAT nodes (hash, name attribute, data start, end), SFNT names.</summary>
internal static class Sarc
{
    public static IEnumerable<string> Names(ReadOnlySpan<byte> data)
    {
        var names = new List<string>();
        foreach (var (name, _, _) in Nodes(data)) {
            names.Add(name);
        }
        return names;
    }

    public static (int Start, int End)? Find(ReadOnlySpan<byte> data, string wanted)
    {
        foreach (var (name, start, end) in Nodes(data)) {
            if (name == wanted) {
                return (start, end);
            }
        }
        return null;
    }

    private static List<(string, int, int)> Nodes(ReadOnlySpan<byte> data)
    {
        if (data.Length < 0x20 || data[0] != 'S' || data[1] != 'A' || data[2] != 'R' || data[3] != 'C'
            || data[6] != 0xFF || data[7] != 0xFE) {   // little-endian, the only kind Tears of the Kingdom has
            throw new InvalidDataException("not a little-endian SARC");
        }
        var dataStart = (int)BinaryPrimitives.ReadUInt32LittleEndian(data[0xC..]);
        var sfat = BinaryPrimitives.ReadUInt16LittleEndian(data[4..]);
        if (data[sfat] != 'S' || data[sfat + 1] != 'F' || data[sfat + 2] != 'A' || data[sfat + 3] != 'T') {
            throw new InvalidDataException("SARC without SFAT");
        }
        int count = BinaryPrimitives.ReadUInt16LittleEndian(data[(sfat + 6)..]);
        var sfnt = sfat + 0xC + count * 0x10;
        var names = sfnt + 8;
        var result = new List<(string, int, int)>(count);
        for (var i = 0; i < count; i++) {
            var node = data[(sfat + 0xC + i * 0x10)..];
            var attribute = BinaryPrimitives.ReadUInt32LittleEndian(node[4..]);
            if (attribute >> 24 == 0) {
                continue;   // no name
            }
            var at = names + (int)(attribute & 0xFFFFFF) * 4;
            var length = data[at..].IndexOf((byte)0);
            var name = Encoding.UTF8.GetString(data.Slice(at, length));
            var start = dataStart + (int)BinaryPrimitives.ReadUInt32LittleEndian(node[8..]);
            var end = dataStart + (int)BinaryPrimitives.ReadUInt32LittleEndian(node[12..]);
            result.Add((name, start, end));
        }
        return result;
    }
}
