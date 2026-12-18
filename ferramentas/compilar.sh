#!/usr/bin/env bash
# Compila o stadium360 num escopo do systemd com teto de memória: se o build estourar, morre só ele, e não a sessão
# (um build -j14 já levou uma máquina de 32 GB ao OOM).
#   ferramentas/compilar.sh [jobs]      (padrão 8; reconfigura se build/ não existir)
set -u
cd "$(dirname "$0")/.."
JOBS=${1:-8}
BUILD=${BUILD:-build}            # BUILD=build_guarda CMAKE_EXTRA="-DSTADIUM360_GUARDA_MALLOC=ON" para o diagnóstico
export PATH=${XSDK_GCC:-$HOME/xsdk-gcc}/bin:$PATH
XENOSWORKS=${XENOSWORKS:-$PWD/../xenosworks}
if [ ! -f "$BUILD/build.ninja" ]; then
  cmake -S . -B "$BUILD" -GNinja ${CMAKE_EXTRA:-} -DCMAKE_TOOLCHAIN_FILE="$XENOSWORKS/xsdk/cmake/xsdk.cmake" -DXENOSWORKS="$XENOSWORKS" \
        -DCMAKE_BUILD_TYPE=Release > build_cmake.log 2>&1 || { tail -20 build_cmake.log; exit 1; }
fi
systemd-run --user --scope --quiet -p MemoryMax=16G -p MemorySwapMax=0 \
  gnutimeout 3600 cmake --build "$BUILD" -j "$JOBS" -- -k 0 > build.log 2>&1
rc=$?
echo "rc=$rc"
# Build que falha não pode deixar o .xex antigo com cara de novo: em 16/12 oito rodadas de teste usaram o binário velho
# sem ninguém ver (o compilar.sh estava num pipe com tail, que engole o código de saída).
if [ $rc -ne 0 ] && [ -f "$BUILD/stadium360.xex" ]; then
  mv -f "$BUILD/stadium360.xex" "$BUILD/stadium360.xex.velho"
  echo "BUILD FALHOU: $BUILD/stadium360.xex virou .xex.velho"
fi
grep -E "error:|undefined reference|FAILED|sem_rldic:" build.log | head -20
grep "instructions Xenia skips" build.log
ls -la "$BUILD"/*.xex 2>/dev/null
exit $rc
