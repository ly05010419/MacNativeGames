# tkmm_merge: license and source

`tkmm_merge` is a separate program. The Mods tool runs it as its own process to merge TKMM mod packages (`.tkcl`) and plain
Tears of the Kingdom mods with the player's own game files. It links three libraries under the GNU Affero General Public
License 3.0 or later, so **this program as a whole is distributed under AGPL-3.0-or-later** (`AGPL-3.0.txt` here). The
rest of the repository stays under MIT and does not link it. The user decided on 2026-12-05 to carry it this way, as a
separate AGPL program.

## Corresponding source

The program is built by `python3 tools/tkmm/build.py` (NativeAOT, osx-arm64) from:

| Part | Source | License |
|---|---|---|
| `tools/tkmm/Program.cs`, `MngRom.cs`, `MngMals.cs`, `MngEnumArrays.cs`, `MngTables.cs`, `TkmmMerge.csproj`, `no_game_data.targets`, `build.py` | this repository | MIT (as the repository); AGPL-3.0-or-later in this combined program |
| TkSharp | [TKMM-Team/TkSharp](https://github.com/TKMM-Team/TkSharp) at `7e90148826d293cd79d92bdcc8decb7beb078cb7` (`tools/deps/pins.py` DEV_SOURCES) | MIT (`TkSharp.LICENSE`) |
| Tkmm.BymlLibrary 1.2.3 | [TKMM-Team/Tkmm.BymlLibrary](https://github.com/TKMM-Team/Tkmm.BymlLibrary) at `6f6ac2d38410d8e797262b7132fde08982938e53` | AGPL-3.0-or-later |
| SarcLibrary 3.3.4 | [EPD-Libraries/SarcLibrary](https://github.com/EPD-Libraries/SarcLibrary) at `7d1b8679273b20f36bcde3df517055cf9928e0da` | AGPL-3.0-or-later |
| MessageStudio 1.1.1 | [EPD-Libraries/MessageStudio](https://github.com/EPD-Libraries/MessageStudio) at `055702a8723ef260c470eead8e4448b194ad5774` | AGPL-3.0-or-later |
| BfresLibrary, RstbLibrary, Revrs, LanguageExt.Core, SharpCompress, ZstdSharp.Port, Syroot (NuGet, the versions TkSharp's projects name) | their NuGet packages | MIT |
| .NET runtime libraries compiled in by NativeAOT | Microsoft .NET 10 | MIT (`games/totk/prebuilt/macos-arm64/dotnet-runtime.LICENSE`) |

The NuGet packages are the versions in TkSharp's project files at the commit above. Their package metadata names the
source commits listed here. TkSharp's embedded tables made from the game are left out of the build
(`no_game_data.targets`), and `MaterialDiff.json` is replaced by an empty one. `build.py` compiles a copy of TkSharp in
which `MngTables.cs` is added to TkSharp.Merging and its five reads of those tables call `MngTables.Open` (the one change
to TkSharp's source): `tkmm_merge --tables <folder>` reads the tables the Mods tool downloads on the player's Mac from
TkSharp's repository at the commit above (`tools/builder/mod_tkmm.py`, each checked by SHA-256).
