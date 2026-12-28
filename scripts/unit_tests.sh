#!/usr/bin/env bash
# Runs chiaki-ng's own unit tests against the patched library, so a change to the protocol code can't
# be released untested. The tests come from v1.10.1, whose fixes the patch carries (v1.10.0's takion
# test no longer fits the patched send buffer).
# Usage, in an MSYS2 MINGW64 shell after a build: scripts/unit_tests.sh <build dir> <chiaki-ng dir>
set -euo pipefail
SCRIPTS="$(cd "$(dirname "$0")" && pwd)"
BUILD="$(cd "$1" && pwd)"
CHIAKI="$(cd "$2" && pwd)"
OUT="$BUILD/unit"
rm -rf "$OUT"
mkdir -p "$OUT/obj"
git -C "$CHIAKI" rev-parse -q --verify "v1.10.1^{commit}" >/dev/null || git -C "$CHIAKI" fetch -q --depth 1 origin tag v1.10.1
# Next to lib/, as the tests include the patched sources by relative path
T="$CHIAKI/test-v1.10.1"
rm -rf "$T"
trap 'rm -rf "$T"' EXIT
mkdir -p "$T"
git -C "$CHIAKI" -c core.autocrlf=false archive v1.10.1 test | tar -x -C "$T" --strip-components=1 --exclude=test/munit
[ -f "$CHIAKI/test/munit/munit.c" ] || git -C "$CHIAKI" -c core.autocrlf=false submodule update --init --depth 1 test/munit
INC="-I$BUILD/chiaki/lib/protobuf -I$BUILD/chiaki/lib/include -I$CHIAKI/lib/include -I$CHIAKI/third-party/nanopb -I$CHIAKI/third-party/jerasure/include -I$CHIAKI/third-party/gf-complete/include -I$CHIAKI/test/munit -I$T"
# aia.c tests a v1.10.1 feature the patch doesn't take. Its suite is left out of main.c the way
# chiaki-ng's own mbedTLS builds leave it out.
rm "$T/aia.c"
for f in "$T"/*.c; do
	extra=""
	[ "$(basename "$f")" = main.c ] && extra="-DCHIAKI_LIB_ENABLE_MBEDTLS"
	gcc -O1 -DPB_C99_STATIC_ASSERT $extra $INC -c "$f" -o "$OUT/obj/$(basename "${f%.c}").o"
done
gcc -O1 -std=gnu11 -DMUNIT_NO_BUFFER -c "$CHIAKI/test/munit/munit.c" -o "$OUT/obj/munit.o"
gcc "$OUT"/obj/*.o "$BUILD/chiaki/lib/libchiaki.a" "$BUILD/chiaki/third-party/nanopb/libprotobuf-nanopb.a" \
	"$BUILD/chiaki/third-party/libjerasure.a" "$BUILD/chiaki/third-party/libgf_complete.a" \
	-lcrypto -lcurl -lminiupnpc -levent -ljson-c -lopus -lavcodec -lavutil -lws2_32 -liphlpapi -lbcrypt -o "$OUT/chiaki-unit.exe"
"$OUT/chiaki-unit.exe"

# What the video receiver reports in a frame loss loop. The test includes the patched videoreceiver.c itself.
cp "$SCRIPTS/video_loop_test.c" "$T/"
gcc -O1 -DPB_C99_STATIC_ASSERT $INC "$T/video_loop_test.c" -o "$OUT/video-loop-test.exe"
"$OUT/video-loop-test.exe"

# Packets and pictures that end too early
gcc -O1 -DPB_C99_STATIC_ASSERT $INC "$SCRIPTS/damaged_data_test.c" "$BUILD/chiaki/lib/libchiaki.a" "$BUILD/chiaki/third-party/libjerasure.a" \
	"$BUILD/chiaki/third-party/libgf_complete.a" "$BUILD/chiaki/third-party/nanopb/libprotobuf-nanopb.a" -lcrypto -lws2_32 -lbcrypt -o "$OUT/damaged-data-test.exe"
"$OUT/damaged-data-test.exe"

# Frame generation, on Windows' software graphics device, as a build machine has no graphics card
gcc -O2 -Wall "$SCRIPTS/framegen_test.c" -ld3d11 -ldxgi -luuid -o "$OUT/framegen-test.exe"
"$OUT/framegen-test.exe" warp

# The network that enlarges the picture, the same way
gcc -O2 -Wall -Wno-unused-function "$SCRIPTS/upscale_test.c" -ld3d11 -ldxgi -luuid -o "$OUT/upscale-test.exe"
"$OUT/upscale-test.exe" warp
