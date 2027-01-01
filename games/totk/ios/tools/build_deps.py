#!/usr/bin/env python3
"""Build the audio and VP9 static libraries for a physical iOS device, or a Vision Pro (second argument xros).
--vorbis also builds libogg and libvorbis (Animal Crossing's movie_host.c; games/acnh/ios/tools/build_ipa.py), with CMake
from the archives tools/deps pins for the Mac builds.
--dav1d also builds libdav1d.a (Ocarina of Time's runtime/hle_movie_av1.c) with meson and ninja."""
import os, shutil, subprocess, sys, tempfile
from pathlib import Path

vorbis = '--vorbis' in sys.argv
if vorbis: sys.argv.remove('--vorbis')
dav1d_opt = '--dav1d' in sys.argv
if dav1d_opt: sys.argv.remove('--dav1d')
# cmake, ninja (and meson for --dav1d) come from build_app.py, which puts its pinned copies (PyPI wheels in the deps cache) first on PATH
missing = [tool for tool in (('cmake', 'meson', 'ninja') if dav1d_opt else ('cmake', 'ninja')) if not shutil.which(tool)]
if missing: sys.exit(f'build_deps.py: {", ".join(missing)} not on PATH; run it through build_app.py, which provides them')
out = Path(sys.argv[1]).resolve(); out.mkdir(parents=True, exist_ok=True)
# libvpx's configure splits its compiler path and flags on spaces: when the work folder has one
# (e.g. "Tears of the Kingdom/TOTK_build"), sources and build trees go under a space-free root instead.
platform = sys.argv[2] if len(sys.argv) > 2 else 'iphoneos'
if platform not in ('iphoneos', 'xros'): sys.exit(f'unknown platform {platform}')
# Never reuse iOS objects for visionOS, including the space-free fallback used by libvpx.
# CMake cannot read back a path with non-ASCII characters (it escapes them in its own CMakeCCompiler.cmake, 2026-11-09:
# a volume with a non-ASCII name), so the same fallback covers those, and the developer directory gets an ASCII link there.
fallback = Path(tempfile.gettempdir()).resolve()/f'macnativegames-{platform}-deps'
root = out if ' ' not in str(out) and str(out).isascii() else fallback
developer = os.environ.get('DEVELOPER_DIR') or subprocess.check_output(['xcode-select','-p'], text=True).strip()
if not developer.isascii():
    fallback.mkdir(parents=True, exist_ok=True)
    developer_link = fallback/'xcode-developer'
    if developer_link.is_symlink(): developer_link.unlink()
    developer_link.symlink_to(developer)
    os.environ['DEVELOPER_DIR'] = str(developer_link)
sdk = subprocess.check_output(['xcrun','--sdk',platform,'--show-sdk-path'], text=True).strip()
# libvpx's configure asks xcrun for the iphoneos SDK whatever the target; the wrapper below answers with sdklink, which
# points at the selected SDK. Its iOS flags (-miphoneos-version-min) are overridden by the -target given here.
ios_sdk = subprocess.check_output(['xcrun','--sdk','iphoneos','--show-sdk-path'], text=True).strip()
target = 'arm64-apple-xros26.0' if platform == 'xros' else 'arm64-apple-ios26.0'
src = root/'src'; build = root/'build'; src.mkdir(parents=True, exist_ok=True); build.mkdir(exist_ok=True)
# A work folder moved to another path (2026-11-09, from one external drive to another) keeps build trees whose CMake caches and
# Makefiles name the old path: CMake refuses them ("CMakeCache.txt directory ... is different than the directory ...",
# 2026-11-19, Breath of the Wild's iPhone build). They are remade when this folder was built elsewhere, or by an
# older script that kept no record of where (one rebuild of the libraries, a minute or two).
_where = build/'.built-at'
if (_where.read_text() if _where.is_file() else None) != str(build.resolve()) and any(p != _where for p in build.iterdir()):
    __import__('shutil').rmtree(build); build.mkdir()
_where.write_text(str(build.resolve()))
# CMake chooses the platform's flags from this path: iPhoneOS.platform gives -miphoneos-version-min even for visionOS
sdklink=root/'sdkroot/Platforms'/('XROS.platform' if platform=='xros' else 'iPhoneOS.platform')/'Developer/SDKs'/Path(sdk).name
if sdklink.is_symlink(): sdklink.unlink()
sdklink.parent.mkdir(parents=True,exist_ok=True)
if not sdklink.exists(): sdklink.symlink_to(sdk)
def run(cmd, cwd=None, env=None): subprocess.run(cmd, cwd=cwd, env=env, check=True)
def checkout(url, tag, dest):
    if not (dest/'.git').exists(): run(['git','clone','--depth','1','--branch',tag,url,str(dest)])

opus=src/'opus'; checkout('https://github.com/xiph/opus.git','v1.6.1',opus)
opus_build=build/'opus-ninja'
run(['cmake','-G','Ninja','-S',str(opus),'-B',str(opus_build),'-DCMAKE_SYSTEM_NAME='+('visionOS' if platform=='xros' else 'iOS'),f'-DCMAKE_OSX_SYSROOT={sdklink}',
     '-DCMAKE_OSX_ARCHITECTURES=arm64','-DCMAKE_OSX_DEPLOYMENT_TARGET=26.0','-DOPUS_BUILD_SHARED_LIBRARY=OFF',
     '-DOPUS_BUILD_TESTING=OFF','-DOPUS_BUILD_PROGRAMS=OFF','-DOPUS_INSTALL_PKG_CONFIG_MODULE=OFF','-DCMAKE_BUILD_TYPE=Release'])
run(['cmake','--build',str(opus_build),'--config','Release','-j'])

vpx=src/'libvpx'; checkout('https://chromium.googlesource.com/webm/libvpx.git','v1.16.0',vpx)
vpxout=build/'libvpx'; vpxout.mkdir(exist_ok=True)
bindir=build/'ios-bin'; bindir.mkdir(exist_ok=True)
real_sdk=ios_sdk; real_tools=Path(os.environ.get('DEVELOPER_DIR',subprocess.check_output(['xcode-select','-p'],text=True).strip()))/'Toolchains/XcodeDefault.xctoolchain/usr/bin'
for tool in ('clang','clang++','ar','as','strip'):
    link=bindir/tool
    if link.is_symlink(): link.unlink()
    if not link.exists(): link.symlink_to(real_tools/tool)
wrapper=bindir/'xcrun'
wrapper.write_text(f'''#!/usr/bin/env python3
import subprocess,sys
r=subprocess.run(["/usr/bin/xcrun",*sys.argv[1:]],capture_output=True,text=True)
s=r.stdout.replace({real_sdk!r},{str(sdklink)!r}).replace({str(real_tools)!r},{str(bindir)!r})
sys.stdout.write(s);sys.stderr.write(r.stderr);sys.exit(r.returncode)
''')
wrapper.chmod(0o755)
vpx_env=dict(os.environ,PATH=str(bindir)+os.pathsep+os.environ.get('PATH',''))
if platform=='xros': vpx_env['LDFLAGS']=f'-target {target} -Wno-overriding-option'   # its link checks pass only the iOS minimum
run([str(vpx/'configure'),'--target=arm64-darwin-gcc','--disable-examples','--disable-tools',
     '--disable-docs','--disable-unit-tests','--disable-webm-io','--enable-pic','--disable-shared','--enable-static',
     f'--extra-cflags=-target {target} -isysroot {sdklink}'+(' -Wno-overriding-option -Wno-incompatible-sysroot' if platform=='xros' else ' -miphoneos-version-min=26.0')], cwd=vpxout, env=vpx_env)
# make takes the environment as its variables, and a DEVELOPER_DIR with a space ("/Volumes/x/Tears of the Kingdom /Xcode.app")
# ends up in a shell command unquoted (127, 2026-10-23); the tools are the links in ios-bin, so make does not need it.
run(['make','-j',str(os.cpu_count() or 4),'libvpx.a'],cwd=vpxout,env={k:v for k,v in vpx_env.items() if k!='DEVELOPER_DIR'})
lib=out/'lib'; include=out/'include'; lib.mkdir(exist_ok=True); include.mkdir(exist_ok=True)
import shutil
if vorbis:
    sys.path.insert(0, str(Path(__file__).resolve().parents[4]))
    from tools.deps import _source   # the pinned, hash-checked release archives of the Mac builds' ogg and vorbis
    prefix = build/'audio-prefix'
    def cmake_lib(name, source, extra=()):
        tree = build/f'{name}-ninja'
        run(['cmake','-G','Ninja','-S',str(source),'-B',str(tree),'-DCMAKE_SYSTEM_NAME='+('visionOS' if platform=='xros' else 'iOS'),
             f'-DCMAKE_OSX_SYSROOT={sdklink}','-DCMAKE_OSX_ARCHITECTURES=arm64','-DCMAKE_OSX_DEPLOYMENT_TARGET=26.0',
             '-DBUILD_SHARED_LIBS=OFF','-DBUILD_TESTING=OFF','-DINSTALL_DOCS=OFF','-DCMAKE_BUILD_TYPE=Release',
             '-DCMAKE_POLICY_VERSION_MINIMUM=3.5',f'-DCMAKE_INSTALL_PREFIX={prefix}',*extra])
        run(['cmake','--build',str(tree),'--config','Release','-j','--target','install'])
    cmake_lib('ogg', _source('ogg'))
    # the paths given: iOS CMake searches only the SDK
    cmake_lib('vorbis', _source('vorbis'), [f'-DOGG_INCLUDE_DIR={prefix/"include"}', f'-DOGG_LIBRARY={prefix/"lib/libogg.a"}'])
    for name in ('libogg.a', 'libvorbis.a'): shutil.copy2(prefix/'lib'/name, lib/name)
    shutil.copytree(prefix/'include', include, dirs_exist_ok=True)
if dav1d_opt:
    # AV1 for Ocarina of Time's movies on chips without a hardware decoder (below A17 Pro / M3; runtime/hle_movie_av1.c).
    dav1d=src/'dav1d'; checkout('https://github.com/videolan/dav1d.git','1.5.3',dav1d)
    dav1d_build=build/'dav1d'; cross=build/'dav1d-cross.txt'
    cross.write_text(f"""[binaries]
c = ['{real_tools/'clang'}', '-target', '{target}', '-isysroot', '{sdk}']
ar = '{real_tools/'ar'}'
strip = '{real_tools/'strip'}'
[host_machine]
system = 'darwin'
subsystem = 'ios'
kernel = 'xnu'
cpu_family = 'aarch64'
cpu = 'aarch64'
endian = 'little'
""")
    if not (dav1d_build/'build.ninja').exists():
        run(['meson','setup',str(dav1d_build),str(dav1d),'--cross-file',str(cross),'--buildtype','release','--default-library','static',
             '-Denable_tools=false','-Denable_tests=false','-Denable_examples=false'])
    run(['ninja','-C',str(dav1d_build)])
    shutil.copy2(dav1d_build/'src/libdav1d.a',lib/'libdav1d.a')
    shutil.copytree(dav1d/'include/dav1d',include/'dav1d',dirs_exist_ok=True)
    generated=dav1d_build/'include/dav1d/version.h'   # generated by some versions, a plain header in others (1.5.3)
    if generated.is_file(): shutil.copy2(generated,include/'dav1d/version.h')
shutil.copy2(opus_build/'libopus.a',lib/'libopus.a')
shutil.copy2(vpxout/'libvpx.a',lib/'libvpx.a')
shutil.copytree(opus/'include',include,dirs_exist_ok=True)
shutil.copytree(vpx/'vpx',include/'vpx',dirs_exist_ok=True)
shutil.copy2(vpxout/'vpx_config.h',include/'vpx_config.h')
print(f'IOS_DEPS={out}')
