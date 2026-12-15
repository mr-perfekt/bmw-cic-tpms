#!/bin/sh
# Prepares a FAT32 stick that installs the plugin built in build/RDC, or with
# "remove", one that removes it. Nothing else on the stick is deleted. Another
# project's copie_scr.sh is renamed to the first free copie_scr.sh.keep,
# copie_scr.sh.keep2, ..., where the unit ignores it; renaming it back
# restores it.
#
# Usage: stick/make-stick.sh /Volumes/STICK [remove]
set -eu

STICK=${1:?usage: make-stick.sh /Volumes/STICK [remove]}
HERE=$(cd "$(dirname "$0")/.." && pwd)
MARK='tyre pressure plugin stick'

[ -d "$STICK" ] || { echo "no such folder: $STICK"; exit 1; }

if [ -f "$STICK/copie_scr.sh" ]; then
    DECODED=$(mktemp)
    python3 -I "$HERE/tools/copiescr.py" "$STICK/copie_scr.sh" "$DECODED" > /dev/null

    if ! grep -q "$MARK" "$DECODED"; then
        KEEP="$STICK/copie_scr.sh.keep"
        N=1

        while [ -e "$KEEP" ]; do
            N=$((N + 1))
            KEEP="$STICK/copie_scr.sh.keep$N"
        done

        mv "$STICK/copie_scr.sh" "$KEEP"
        echo "the stick's other copie_scr.sh is now ${KEEP##*/}"
    fi

    rm -f "$DECODED"
fi

python3 -I "$HERE/tools/copiescr.py" "$HERE/stick/copie_scr.plain.sh" "$STICK/copie_scr.sh"
rm -rf "$STICK/RDC"

if [ "${2:-}" = remove ]; then
    : > "$STICK/REMOVE.TXT"
    echo "removal stick"
else
    for F in TyrePressure.so TyrePressure.xml TyrePressure.manifest; do
        [ -f "$HERE/build/RDC/$F" ] || { echo "build/RDC/$F missing: run ./build.sh first"; exit 1; }
    done

    rm -f "$STICK/REMOVE.TXT"
    mkdir "$STICK/RDC"
    # -X: no ._ files with macOS metadata on the FAT stick
    cp -X "$HERE/build/RDC/"* "$STICK/RDC/"
    echo "install stick"
fi

ls -la "$STICK" "$STICK/RDC" 2>/dev/null || true
