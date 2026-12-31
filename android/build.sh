#!/bin/sh
# Builds the app. NDK and SDK: folders of the tools; GEN: generated/src; OUT: work folder; KS: signing key (made the first time)
set -e
H=$(cd "$(dirname "$0")" && pwd); R=$H/../runtime; GEN=${GEN:-$H/../generated/src}; OUT=${OUT:-$H/../generated/android}; KS=${KS:-$OUT/clave.jks}; J=${J:-$(nproc)}
N=$NDK/toolchains/llvm/prebuilt/linux-x86_64/bin; CXX=$N/aarch64-linux-android26-clang++; AJ=$PLATFORM/android.jar
mkdir -p "$OUT/o" "$OUT/lib/arm64-v8a"; cd "$OUT"
BASE="-std=c++17 -fno-strict-aliasing -fsigned-char -ffp-contract=off -w -Wno-c++11-narrowing -fPIC -fvisibility=hidden -I$R -I$GEN"
for f in core/hooks core/boot core/threads core/mod_code cpu/vfpu gpu/ge gpu/gpu gpu/backend ui/window net/udp net/online platform/android_jni platform/android_data; do echo "$CXX -O2 $BASE -Dmain=ttt_main -c $R/$f.cpp -o o/$(basename $f).o"; done > trabajos
echo "$N/aarch64-linux-android26-clang -O2 -w -fPIC -c $R/third_party/lua/lua.c -o o/lua.o" >> trabajos
for f in "$GEN"/f_*.cpp "$GEN"/b*.cpp "$GEN"/tablas.cpp "$GEN"/game_data.cpp; do b=g_$(basename "$f" .cpp).o; [ "o/$b" -nt "$f" ] && [ "o/$b" -nt "$R/psp.h" ] || echo "$CXX -O2 $BASE -c $f -o o/$b"; done >> trabajos
xargs -P "$J" -I{} sh -c "{}" < trabajos
$CXX -shared -static-libstdc++ -Wl,-z,max-page-size=16384 -Wl,--no-undefined -Wl,--gc-sections o/*.o -o lib/arm64-v8a/libttt.so -lEGL -landroid -laaudio -llog -lz -ldl -lm
cp lib/arm64-v8a/libttt.so libttt_simbolos.so; $N/llvm-strip lib/arm64-v8a/libttt.so
rm -rf c r; mkdir c r; "$TOOLS/aapt2" compile --dir "$H/res" -o r/r.zip; "$TOOLS/aapt2" link -o a.apk -I "$AJ" -A "$H/assets" --manifest "$H/AndroidManifest.xml" --java r r/r.zip
javac -nowarn -source 8 -target 8 -classpath "$AJ" -d c $(find "$H/java" r -name "*.java") 2>&1 | grep -A3 error && exit 1
"$TOOLS/d8" --min-api 26 --lib "$AJ" --output . $(find c -name "*.class"); zip -q a.apk classes.dex; zip -q -r a.apk lib; "$TOOLS/zipalign" -f -p 4 a.apk b.apk
[ -f "$KS" ] || keytool -genkeypair -keystore "$KS" -storepass tttrecomp -alias ttt -keyalg RSA -keysize 2048 -validity 12000 -dname "CN=Los ijue30s"
"$TOOLS/apksigner" sign --ks "$KS" --ks-pass pass:tttrecomp --min-sdk-version 26 --out TTTRecomp.apk b.apk; ls -la TTTRecomp.apk
