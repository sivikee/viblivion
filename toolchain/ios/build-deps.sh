#!/bin/sh
# Static SDL2 (with SDL2main), OpenAL Soft, glslang and the Bink-only FFmpeg for the iOS build, and MoltenVK as the
# framework the app carries (SDL loads it, as the Vulkan loader elsewhere: linked in, its vk* functions would collide
# with volk's function pointers of the same names). Licence texts in <dest>/licenses.
#   toolchain/ios/build-deps.sh <iphoneos|iphonesimulator> [dest]     (default dest: build/ios-deps-<sdk>)
# Needs Xcode, CMake, Ninja, curl. Apple silicon simulators only (arm64).
set -e

SDL_VER=2.30.12
SDL_SHA=ac356ea55e8b9dd0b2d1fa27da40ef7e238267ccf9324704850d5d47375b48ea
OAL_VER=1.24.3
OAL_SHA=7e1fecdeb45e7f78722b776c5cf30bd33934b961d7fd2a11e0494e064cc631ce
GLSLANG_VER=16.6.0
GLSLANG_SHA=9c09b901149c729df745057dafa815278aaa101b84d2b6e14f16a42de52f97f2
FFMPEG_VER=7.1.5
FFMPEG_SHA=de668509caf9e35e3cd162473441fdb29538c6d96ed080292b3cf9e6fc5d558f
MVK_VER=1.4.2
MVK_SHA=562a15a29bc358446a56a4091c5f7e08f604184187c1d34f712148b61ef17276
IOS_MIN=16.3

SDK="${1:?usage: build-deps.sh <iphoneos|iphonesimulator> [dest]}"
HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
ROOT=$(CDPATH= cd -- "$HERE/../.." && pwd)
DEST="${2:-$ROOT/build/ios-deps-$SDK}"
CACHE="${IOS_DEPS_CACHE:-$HOME/.cache/viblivion-ios}"
case $SDK in
iphoneos)        MIN_FLAG=-miphoneos-version-min=$IOS_MIN; MVK_SLICE=ios-arm64 ;;
iphonesimulator) MIN_FLAG=-mios-simulator-version-min=$IOS_MIN; MVK_SLICE=ios-arm64_x86_64-simulator ;;
*) echo "build-deps.sh: unknown SDK $SDK" >&2; exit 2 ;;
esac
SYSROOT=$(xcrun --sdk "$SDK" --show-sdk-path)
W=$(mktemp -d)
trap 'rm -rf "$W"' EXIT INT TERM
mkdir -p "$CACHE"
JOBS=$(sysctl -n hw.ncpu)

# fetch <url> <sha256> <cache name>: the file in the cache, checked.
fetch() {
    f="$CACHE/$3"
    if [ ! -f "$f" ] || [ "$(shasum -a 256 "$f" | cut -d' ' -f1)" != "$2" ]; then
        curl -sSfL -o "$f.part" "$1"
        [ "$(shasum -a 256 "$f.part" | cut -d' ' -f1)" = "$2" ] || { echo "build-deps.sh: $3 checksum mismatch" >&2; rm -f "$f.part"; exit 1; }
        mv "$f.part" "$f"
    fi
    echo "$f"
}
build() {
    src=$1 name=$2
    shift 2
    cmake -G Ninja -S "$src" -B "$W/build-$name" -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$W/install" \
        -DCMAKE_SYSTEM_NAME=iOS -DCMAKE_OSX_SYSROOT="$SDK" -DCMAKE_OSX_ARCHITECTURES=arm64 \
        -DCMAKE_OSX_DEPLOYMENT_TARGET=$IOS_MIN -DCMAKE_POSITION_INDEPENDENT_CODE=ON \
        -DCMAKE_XCODE_ATTRIBUTE_CODE_SIGNING_ALLOWED=NO "$@" >"$W/$name.log" 2>&1 || { tail -30 "$W/$name.log"; exit 1; }
    cmake --build "$W/build-$name" >>"$W/$name.log" 2>&1 || { grep -m20 'error:' "$W/$name.log" | cut -c1-300; exit 1; }
    cmake --install "$W/build-$name" >/dev/null
}

echo "SDL2 $SDL_VER"
tar -xzf "$(fetch "https://github.com/libsdl-org/SDL/releases/download/release-$SDL_VER/SDL2-$SDL_VER.tar.gz" $SDL_SHA SDL2-$SDL_VER.tar.gz)" -C "$W"
build "$W/SDL2-$SDL_VER" sdl2 -DSDL_SHARED=OFF -DSDL_STATIC=ON -DSDL_TEST=OFF

echo "OpenAL Soft $OAL_VER"
tar -xzf "$(fetch "https://github.com/kcat/openal-soft/archive/refs/tags/$OAL_VER.tar.gz" $OAL_SHA openal-soft-$OAL_VER.tar.gz)" -C "$W"
build "$W/openal-soft-$OAL_VER" openal -DLIBTYPE=STATIC -DALSOFT_UTILS=OFF -DALSOFT_EXAMPLES=OFF -DALSOFT_TESTS=OFF \
    -DALSOFT_INSTALL_CONFIG=OFF -DALSOFT_INSTALL_HRTF_DATA=OFF -DALSOFT_INSTALL_AMBDEC_PRESETS=OFF \
    -DALSOFT_INSTALL_UTILS=OFF -DALSOFT_EMBED_HRTF_DATA=OFF -DALSOFT_RTKIT=OFF -DALSOFT_BACKEND_SDL2=OFF \
    -DALSOFT_REQUIRE_COREAUDIO=ON

echo "glslang $GLSLANG_VER"
tar -xzf "$(fetch "https://github.com/KhronosGroup/glslang/archive/refs/tags/$GLSLANG_VER.tar.gz" $GLSLANG_SHA glslang-$GLSLANG_VER.tar.gz)" -C "$W"
build "$W/glslang-$GLSLANG_VER" glslang -DBUILD_SHARED_LIBS=OFF -DENABLE_OPT=OFF -DENABLE_HLSL=OFF \
    -DENABLE_GLSLANG_BINARIES=OFF -DENABLE_SPVREMAPPER=OFF -DGLSLANG_TESTS=OFF -DGLSLANG_ENABLE_INSTALL=ON \
    -DENABLE_PCH=OFF

echo "FFmpeg $FFMPEG_VER (Bink only)"
tar -xJf "$(fetch "https://ffmpeg.org/releases/ffmpeg-$FFMPEG_VER.tar.xz" $FFMPEG_SHA ffmpeg-$FFMPEG_VER.tar.xz)" -C "$W"
mkdir "$W/build-ffmpeg"
( cd "$W/build-ffmpeg" && "$W/ffmpeg-$FFMPEG_VER/configure" --prefix=/ \
    --disable-everything --disable-programs --disable-doc --disable-network --disable-autodetect \
    --disable-avdevice --disable-avfilter --disable-postproc --disable-swresample --disable-debug \
    --enable-static --disable-shared \
    --enable-decoder=bink,binkaudio_rdft,binkaudio_dct --enable-demuxer=bink --enable-protocol=file --enable-swscale \
    --enable-cross-compile --target-os=darwin --arch=aarch64 --enable-pthreads \
    --cc="xcrun --sdk $SDK clang" --sysroot="$SYSROOT" \
    "--extra-cflags=-arch arm64 $MIN_FLAG" "--extra-ldflags=-arch arm64 $MIN_FLAG" >"$W/ffmpeg.log" 2>&1 &&
  make -j"$JOBS" >>"$W/ffmpeg.log" 2>&1 && make install DESTDIR="$W/install" >>"$W/ffmpeg.log" 2>&1 ) ||
    { tail -30 "$W/ffmpeg.log"; exit 1; }

echo "MoltenVK $MVK_VER"
tar -xf "$(fetch "https://github.com/KhronosGroup/MoltenVK/releases/download/v$MVK_VER/MoltenVK-all.tar" $MVK_SHA MoltenVK-$MVK_VER-all.tar)" -C "$W" \
    "MoltenVK/MoltenVK/dynamic/MoltenVK.xcframework/$MVK_SLICE" MoltenVK/LICENSE

rm -rf "$DEST"
mkdir -p "$DEST/lib" "$DEST/licenses"
cp -R "$W/install/include" "$DEST/include"
cp "$W/install/lib/libSDL2.a" "$W/install/lib/libSDL2main.a" "$W/install/lib/libopenal.a" \
    "$W/install/lib/libavformat.a" "$W/install/lib/libavcodec.a" "$W/install/lib/libavutil.a" \
    "$W/install/lib/libswscale.a" "$DEST/lib/"
cp -R "$W/MoltenVK/MoltenVK/dynamic/MoltenVK.xcframework/$MVK_SLICE/MoltenVK.framework" "$DEST/"
set --
for a in "$W"/install/lib/libglslang*.a "$W"/install/lib/libSPIRV*.a "$W"/install/lib/libGenericCodeGen.a \
    "$W"/install/lib/libMachineIndependent.a "$W"/install/lib/libOSDependent.a; do
    [ -f "$a" ] && set -- "$@" "$a"
done
libtool -static -o "$DEST/lib/libglslang-all.a" "$@" 2>/dev/null
cp "$W/SDL2-$SDL_VER/LICENSE.txt" "$DEST/licenses/SDL2-LICENSE.txt"
cp "$W/openal-soft-$OAL_VER/COPYING" "$DEST/licenses/openal-soft-COPYING.txt"
cp "$W/glslang-$GLSLANG_VER/LICENSE.txt" "$DEST/licenses/glslang-LICENSE.txt"
cp "$W/ffmpeg-$FFMPEG_VER/COPYING.LGPLv2.1" "$DEST/licenses/FFmpeg-LGPL-2.1.txt"
cp "$W/MoltenVK/LICENSE" "$DEST/licenses/MoltenVK-LICENSE.txt"
ls -l "$DEST/lib"
