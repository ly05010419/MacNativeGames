"""What every game's build fetches instead of asking the player for Homebrew (user 2026-11-12: "玩家完全不用装 Homebrew",
"全部 24 款，用共用的 tools/deps"). One list for build_app.py and all games/*: a version is changed here, once.

Sources are pinned by SHA-256 (release archives; the .NET SDK by the SHA-512 Microsoft publishes) or by a git commit.
Where this Mac had Homebrew's build of one (opus, libvpx, dav1d, zstd, spirv-cross, glslang, xcodegen), the pin is
that version, so a game builds as before; each was released at least two weeks before it was pinned.
"""

# name: (version, url, digest). An archive URL is checked against the digest; a .git URL is fetched at that commit.
SOURCES = {
    # The games' audio (opus) and VP8 / VP9 movies (libvpx), linked statically by every runtime.
    'opus': ('1.6.1', 'https://downloads.xiph.org/releases/opus/opus-1.6.1.tar.gz',
             '6ffcb593207be92584df15b32466ed64bbec99109f007c82205f0194572411a1'),
    'libvpx': ('1.16.0', 'https://github.com/webmproject/libvpx.git', '1024874c5919305883187e2953de8fcb4c3d7fa6'),
    # Ocarina of Time's AV1 fallback decoder (games/oot/runtime/hle_movie_av1.c): the VideoLAN release.
    'dav1d': ('1.5.3', 'https://downloads.videolan.org/pub/videolan/dav1d/1.5.3/dav1d-1.5.3.tar.xz',
              '732010aa5ef461fa93355ed2c6c5fedb48ddc4b74e697eaabe8907eaeb943011'),
    # Ogg Vorbis audio (Animal Crossing, Super Smash Bros. Ultimate): Xiph's releases (SHA256SUMS on downloads.xiph.org).
    'ogg': ('1.3.6', 'https://downloads.xiph.org/releases/ogg/libogg-1.3.6.tar.gz',
            '83e6704730683d004d20e21b8f7f55dcb3383cdf84c0daedf30bde175f774638'),
    'vorbis': ('1.3.7', 'https://downloads.xiph.org/releases/vorbis/libvorbis-1.3.7.tar.gz',
               '0e982409a9c3fc82ee06e08205b1355e5c6aa4c36bca58146ef399621b0ce5ab'),
    # The zstd program (the nxnative builds unpack with it): the release tarball and its published .sha256.
    'zstd': ('1.5.7', 'https://github.com/facebook/zstd/releases/download/v1.5.7/zstd-1.5.7.tar.gz',
             'eb33e51f49a15e023950cd7825ca74a4a2b43db8354825ac24fc1b7ee09e6fa3'),
    # The spirv-cross program (nxnative's SPIR-V to MSL step): tag vulkan-sdk-1.4.363.0, what Homebrew had.
    'spirv-cross': ('1.4.363.0', 'https://github.com/KhronosGroup/SPIRV-Cross.git', 'f11ba9f0b21ba8fc15153d50a2a1ae31ab1cf8f7'),
    # glslangValidator (an OpenGL game's GLSL to SPIR-V): tag 16.6.0.
    'glslang': ('16.6.0', 'https://github.com/KhronosGroup/glslang.git', 'e1b562a8bed273a02f30b59b66a5d499793cede5'),
    # XcodeGen (the iPhone / iPad Xcode project): the release zip, a universal binary; the digest is GitHub's for the asset.
    'xcodegen': ('2.46.0', 'https://github.com/yonaskolb/XcodeGen/releases/download/2.46.0/xcodegen.zip',
                 '4d9e34b62172d645eed6457cac13fc222569974098ef4ee9c3368bedf0196806'),
    # The .NET SDK (nxnative's dmsh_xlate runs on it, nx_extract is built with it): Microsoft's tarball, SHA-512 from
    # builds.dotnet.microsoft.com/dotnet/release-metadata/10.0/releases.json.
    'dotnet': ('10.0.401', 'https://builds.dotnet.microsoft.com/dotnet/Sdk/10.0.401/dotnet-sdk-10.0.401-osx-arm64.tar.gz',
               '69f64eb00dc045398755c440b152225d544301a345a146a16e86a56a0c52b7c94b2c331520e976dbb821f18d31930aafbd25bb85961e3517e0665414ce0cbcff'),
}

# Sources a development tool compiles a program from that the repository then carries prebuilt: no build fetches them, so
# they have no recipe here and no Launcher carries them. (version, url, git commit)
DEV_SOURCES = {
    # TkSharp, TKMM's mod reader and merger (MIT): tools/tkmm/build.py compiles tkmm_merge from it (prebuilt, so a Launcher
    # carries no .NET). The commit TKMM-Team/Tkmm c51e258e pins as its submodule lib/TkSharp (2026-11-30).
    'tksharp': ('2026-11-30', 'https://github.com/TKMM-Team/TkSharp.git', '7e90148826d293cd79d92bdcc8decb7beb078cb7'),
}
PACKAGES = {}   # LibHac 0.19.0 was the last one, for the nxnative-runtime ports removed on 2026-12-07

# meson and ninja build dav1d; cmake builds glslang and the iPhone / iPad libraries (games/*/ios/tools/build_deps.py).
# PyPI wheels pinned by SHA-256, in a virtual environment under the cache. The folder name is a hash of exactly this
# mapping for the tools asked for (build-tools-7678300352e8 = meson + ninja): keep the values (version, sha256) tuples.
BUILD_TOOLS = {'meson': ('1.12.1', '930bc7542cbd9f57009e182fd014eba48cf1a0180a7b9006d2d32d8f168d8b02'),
               'ninja': ('1.13.2', 'fd82e26c0706ad4ab88e5fdd26f3fab0a987a90f810160f6c322e752c6af298b'),
               'cmake': ('4.4.4', '883962a72b1b3a16ff445427f24c8caca9797dd9e563bbe208cbcd89e877f9d3')}

# Open-source stand-ins for the six nn::pl shared fonts (tools/deps/open_fonts.py), for a game whose player has no firmware
# fonts (Ocarina of Time: a Switch 2 dump holds none). google/fonts at a fixed commit (2026-10-30), SIL OFL 1.1; each
# file by the SHA-256 of its bytes. (slot, slot name build_app.py expects, file under ofl/, sha256)
OPEN_FONTS_COMMIT = '6c1dbe27dcf7d817d4b62cec033ba77fa8e2a5ec'
OPEN_FONTS = (
    (0, 'standard', 'notosansjp/NotoSansJP[wght].ttf', 'c2f3b4d463500a2ddcd3849cded1fceeb9fd6d1c32e6cbecd568453ba50fc68f'),
    (1, 'chinese-simplified', 'notosanssc/NotoSansSC[wght].ttf', 'a3041811a78c361b1de50f953c805e0244951c21c5bd412f7232ef0d899af0da'),
    (2, 'chinese-simplified-extension', 'notosanssc/NotoSansSC[wght].ttf', 'a3041811a78c361b1de50f953c805e0244951c21c5bd412f7232ef0d899af0da'),
    (3, 'chinese-traditional', 'notosanstc/NotoSansTC[wght].ttf', '864727d210d54f2537bbe23b3a839436c3992af72de9322af5270897246bd44f'),
    (4, 'korean', 'notosanskr/NotoSansKR[wght].ttf', '194018e6b2b293a7964f037b25c0249ce1418bc9ab3c971060a03aa57861e252'),
    (5, 'nintendo-extension', 'notosanssymbols2/NotoSansSymbols2-Regular.ttf', '7d5fb73b7ca67a6798101741f5d280a3d016a56a197afcd4199dbb57b4b82a21'),
)
OPEN_FONTS_LICENSE = ('notosanssc/OFL.txt', '1c05c68c34f9708415aada51f17e1b0092d2cea709bf4a94cd38114f9e73d7d9')
# fontTools pins the variable fonts at Regular: the pure-Python wheel (released 2025-09-29), any Python 3.9 or later.
FONTTOOLS = ('fonttools-4.60.1-py3-none-any.whl',
             'https://files.pythonhosted.org/packages/c7/93/0dd45cd283c32dea1545151d8c3637b4b8c53cdb3a625aeb2885b184d74d/fonttools-4.60.1-py3-none-any.whl',
             '906306ac7afe2156fcf0042173d6ebbb05416af70f6b370967b47f8f00103bbb')

# UI reconstruction, CPython 3.14 / Apple silicon. PyPI wheels, all released before 2026-10-31.
PYTHON_ENVIRONMENTS = {
    'ui-pack': (
        ('numpy-2.5.4-cp314-cp314-macosx_14_0_arm64.whl',
         'https://files.pythonhosted.org/packages/d5/b2/c6ce165acffceb15a82c07b9cc77d391f86b3f379ba62911908ae5d34b91/numpy-2.5.4-cp314-cp314-macosx_14_0_arm64.whl',
         '956555e0603a4d38019ae6925711cb9dc43195c076a928accf7ea5d50bddfe53'),
        ('scipy-1.18.1-cp314-cp314-macosx_14_0_arm64.whl',
         'https://files.pythonhosted.org/packages/70/e8/6b0c288c50942d78193696c9f15f9a0874f5178aa0ddf40f83d9924b3e8d/scipy-1.18.1-cp314-cp314-macosx_14_0_arm64.whl',
         '011413b7426b75012840e35649e00fe0a2c3bae89fed433876e3a99251572efc'),
        ('pillow-13.0.0-cp314-cp314-macosx_11_0_arm64.whl',
         'https://files.pythonhosted.org/packages/b5/f4/0bf6f1ac9ba7ee2ffe9914aeb410a1035a0c1a3c42f122388d7fc950bc4b/pillow-13.0.0-cp314-cp314-macosx_11_0_arm64.whl',
         'd9b0a2bee3f3e03e9f29057aedb807dbf1e1d96ee1b9d0f422d9db6c8583271d'),
        ('contourpy-1.4.0-cp314-cp314-macosx_11_0_arm64.whl',
         'https://files.pythonhosted.org/packages/04/5a/513484208742f65af2648c519f0b7ab034616e183c4403538024c136a1ab/contourpy-1.4.0-cp314-cp314-macosx_11_0_arm64.whl',
         '072a702e2e178f4fcf96f04775d0c059e4c917925abf0d3208ebb6865df3c23d'),
    ),
    # OoT Character Select's own tool (build-from-your-game/player.py) makes the mod's models from the player's game; the
    # Launcher carries these wheels (tools/deps/offline.py CARRIED_ENVIRONMENTS; user 2026-12-07: "做 Launcher 带上那几个
    # 包"), the tool's README names the four packages (archspec: astc_encoder's requirement). pyzstd 0.20 on 3.14 is pure Python over the standard library's zstd.
    'oot-characters': (
        ('numpy-2.5.4-cp314-cp314-macosx_14_0_arm64.whl',
         'https://files.pythonhosted.org/packages/d5/b2/c6ce165acffceb15a82c07b9cc77d391f86b3f379ba62911908ae5d34b91/numpy-2.5.4-cp314-cp314-macosx_14_0_arm64.whl',
         '956555e0603a4d38019ae6925711cb9dc43195c076a928accf7ea5d50bddfe53'),
        ('pyzstd-0.20.0-py3-none-any.whl',
         'https://files.pythonhosted.org/packages/b9/92/e924ae7de1d3fdbfed9022e78085e5028d8b5c7bc6c98b2fbf8b4def5f98/pyzstd-0.20.0-py3-none-any.whl',
         '9c6aff5aa9b12bb14d51f724915f176db9b187214d66d93d990c75ff054483c6'),
        ('astc_encoder_py-0.1.12-cp37-abi3-macosx_11_0_arm64.whl',
         'https://files.pythonhosted.org/packages/96/6c/096111aa3b31149edf384f24272086ca91d224f0fb2dcdeb2c21cf47ffd7/astc_encoder_py-0.1.12-cp37-abi3-macosx_11_0_arm64.whl',
         'b7fdd11d997610da9e64a91bb031a5e18f41cfd20315763019fb14227b461c85'),
        ('archspec-0.2.7-py3-none-any.whl',   # astc_encoder's one requirement (it picks the build for this CPU)
         'https://files.pythonhosted.org/packages/8a/51/ef383bb83ed9018413d3a9259c3d0535c9fb2c05ebce13a7ada259b20a0b/archspec-0.2.7-py3-none-any.whl',
         'b6d97c2d840d8538d3f63b70c7c45ace2d26b3d9591d7c93d5fb33e50b1bc592'),
        ('texture2ddecoder-1.0.6-cp311-abi3-macosx_11_0_arm64.whl',
         'https://files.pythonhosted.org/packages/af/39/e95286fdff39227eef8741c3138dfec22bbbaf4bea966ae081df1e664ba5/texture2ddecoder-1.0.6-cp311-abi3-macosx_11_0_arm64.whl',
         'ebb12555f8774a2e497c92803102224546abe4d9bb8d10c77c2f300f07ce6ed9'),
    ),
}
