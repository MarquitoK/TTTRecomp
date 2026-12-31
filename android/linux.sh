#!/bin/sh
# Test build without Windows or a phone: the same runtime with the OpenGL ES engine drawing in memory.
#   GEN=generated/src android/linux.sh     -> $OUT/ttt, to run from an install's generated/src:
#   EGL_PLATFORM=surfaceless TTT_BENCHMARK=1 TTT_SHOTS=700,900 TTT_FRAMES_MAX=905 ./ttt ../../game/EBOOT.OLD --window
# TTT_PLAY, TTT_SHOTS, TTT_FRAMES_MAX: ui/window_test.h; TTT_ES_DESKTOP=1 the PC's OpenGL, TTT_ES_TWO=0|1|2 how the fighters' layers are written
set -e
H=$(cd "$(dirname "$0")" && pwd); R=$H/../runtime; GEN=${GEN:-$H/../generated/src}; OUT=${OUT:-$H/../generated/linux}; J=${J:-$(nproc)}
mkdir -p "$OUT/o"; cd "$OUT"; F="-O1 -std=c++17 -fno-strict-aliasing -ffp-contract=off -w -Wno-narrowing -DTTT_LINUX -I$R -I$GEN"
{ for f in core/hooks core/boot core/threads core/mod_code cpu/vfpu gpu/ge gpu/gpu gpu/backend ui/window net/udp net/online; do echo "${CXX:-g++} $F -c $R/$f.cpp -o o/$(basename $f).o"; done
echo "${CC:-gcc} -O1 -w -c $R/third_party/lua/lua.c -o o/lua.o"
for f in "$GEN"/f_*.cpp "$GEN"/b*.cpp "$GEN"/tablas.cpp "$GEN"/game_data.cpp; do b=o/g_$(basename "$f" .cpp).o; [ "$b" -nt "$f" ] || echo "${CXX:-g++} $F -c $f -o $b"; done; } | xargs -P "$J" -I{} sh -c "{}"
${CXX:-g++} o/*.o -o ttt -lEGL -ldl -lpthread
