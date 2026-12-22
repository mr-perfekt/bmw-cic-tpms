#!/bin/sh
# Builds build/RDC/: the plugin folder as it goes to /usr/Hmi/data/ro/Plugins/RDC.
#
# The QNX Momentics 6.3.2 SDK (gcc 3.3.5 for SH4) runs in a 32-bit x86 Linux
# container; on a Mac, Colima or Docker Desktop provides it. QNX points at the
# installed SDK. C++ is Dinkum Embedded without exceptions (libecpp-ne.so.4),
# as HmiMain's; specs/ecpp-ne.specs keeps the driver from putting the GNU
# libstdc++ headers first. The framework library is linked as a stub made from
# stubs/libAppFramework.A.so.syms, so no file of the car is needed to build.
#
# With CIC_LIBS set to a folder holding the car's libAppFramework.A.so,
# libCoreFramework.A.so, libecpp-ne.so.4, libsocket.so.2 and libc.so.2, every symbol the
# plugin imports is checked against them afterwards.
#
# Usage: ./build.sh
set -eu

QNX=${QNX:-$HOME/Documents/QNX/qnx632}
HERE=$(cd "$(dirname "$0")" && pwd)

rm -rf "$HERE/build"
mkdir -p "$HERE/build/RDC"

docker run --rm --platform linux/386 \
    -v "$QNX":/opt/qnx632:ro -v "$HERE":/work -w /work \
    -e QNX_HOST=/opt/qnx632/host/linux/x86 -e QNX_TARGET=/opt/qnx632/target/qnx6 \
    debian:bookworm-slim sh -euc '
        GCC="$QNX_HOST/usr/bin/ntosh-gcc-3.3.5 -m4 -ml -fno-delayed-branch -fpic"
        n=0
        while read -r name; do
            n=$((n + 1))
            echo "void stub$n(void) __asm__(\"$name\"); void stub$n(void) {}"
        done < stubs/libAppFramework.A.so.syms > build/stub.c
        $GCC -shared -nostdlib -Wl,-soname,libAppFramework.A.so -o build/libAppFramework.A.so build/stub.c
        $GCC -O2 -Wall -fno-exceptions -fno-builtin -specs=specs/ecpp-ne.specs -shared \
            -o build/RDC/TyrePressure.so src/*.cpp build/libAppFramework.A.so \
            -L$QNX_TARGET/shle/lib/gcc/3.3.5 -lecpp-ne -lcxa -lecpp-ne -lsocket
    '

cp "$HERE/package/RDC/"* "$HERE/build/RDC/"

if [ -n "${CIC_LIBS:-}" ]; then
    python3 -I "$HERE/tools/check_imports.py" "$HERE/build/RDC/TyrePressure.so" \
        "$CIC_LIBS/libAppFramework.A.so" "$CIC_LIBS/libCoreFramework.A.so" \
        "$CIC_LIBS/libecpp-ne.so.4" "$CIC_LIBS/libsocket.so.2" "$CIC_LIBS/libc.so.2"
fi

ls -l "$HERE/build/RDC"
