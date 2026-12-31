#!/bin/bash
# Compila el programa para la Raspberry Pi desde cualquier PC con Linux, con zig
# como compilador cruzado (pip install ziglang). No hace falta correrlo en la Pi:
# los programas ya compilados están en retropie/bin/.
#   armhf   RetroPie normal (32 bits, glibc 2.19 = Raspbian Jessie en adelante)
#   arm64   sistemas de 64 bits
# Requiere en $DEPS:  quickjs/ (quickjs-ng 0.11.0)  y  SDL/ (SDL 2.0.10, solo los .h)
set -e
cd "$(dirname "$0")"
DEPS="${DEPS:-/tmp/mk-deps}"; OBJ="$DEPS/obj"; mkdir -p "$DEPS" "$OBJ"
get() { [ -d "$DEPS/$1" ] || { mkdir -p "$DEPS/$1"; curl -fsSL "https://codeload.github.com/$2/tar.gz/refs/tags/$3" | tar xz -C "$DEPS/$1" --strip-components=1; }; }
get quickjs quickjs-ng/quickjs v0.11.0
get SDL libsdl-org/SDL release-2.0.10
ZIG="python3 -m ziglang"
SDL_FUNCS=$(grep -ohE '\bSDL_[A-Z][A-Za-z_0-9]*\(' src/*.c | tr -d '(' | grep -vE '^SDL_[A-Z_0-9]+$' | sort -u)
build() { # nombre, target de zig, cpu
  local o="$OBJ/$1"; mkdir -p "$o"
  # libSDL2 de mentira, solo para enlazar: en la Pi se usa la de RetroPie
  { for f in $SDL_FUNCS SDL_RWFromFile SDL_GameControllerAddMappingsFromRW; do echo "void $f(void){}"; done; } | sort -u > "$o/stub.c"
  $ZIG cc -target $2 -mcpu=$3 -shared -fno-builtin -Wl,-soname,libSDL2-2.0.so.0 "$o/stub.c" -o "$o/libSDL2.so"
  local F="-target $2 -mcpu=$3 -O3 -DNDEBUG -D_GNU_SOURCE -fno-sanitize=undefined -ffast-math -I$DEPS/quickjs -I$DEPS/SDL/include -I$DEPS/SDL/src/video/khronos -Isrc/third_party -w"
  local Q="${F/-ffast-math/}"
  for f in cutils dtoa libregexp libunicode quickjs; do $ZIG cc $Q -c "$DEPS/quickjs/$f.c" -o "$o/$f.o" & done
  for f in main gfx media input; do $ZIG cc $( [ $f = gfx ] || [ $f = media ] && echo "$F" || echo "$Q" ) -c src/$f.c -o "$o/$f.o" & done
  local r=0; for j in $(jobs -p); do wait $j || r=1; done; [ $r = 0 ]
  # -z lazy: con BIND_NOW (lo normal en zig) el cargador de Raspbian Jessie (glibc 2.19)
  # se cae antes de empezar, porque da por hecho que .rel.dyn y .rel.plt están pegadas
  $ZIG cc -target $2 -mcpu=$3 -s -Wl,-z,lazy "$o"/*.o "$o/libSDL2.so" -lm -lpthread -ldl -o "bin/mortal-kompa-$1"
}
mkdir -p bin
build armhf arm-linux-gnueabihf.2.19 cortex_a7
build arm64 aarch64-linux-gnu.2.28 cortex_a53
ls -la bin
