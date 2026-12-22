#!/bin/ksh
# Installs, updates or removes the tyre pressure plugin on a BMW CIC from a USB
# stick. The unit's script launcher runs copie_scr.sh from the stick's root
# (encoded, see tools/copiescr.py) when the stick is attached, with the stick's
# mount point as the argument.
#
# - RDC/ on the stick, with TyrePressure.so, .xml and .manifest: those files go
#   to /mnt/EFS_RO/Hmi/data/ro/Plugins/RDC where they differ. If one fails, the
#   folder is removed again: no plugin is better than half of one.
# - REMOVE.TXT on the stick: that folder is deleted.
#
# Before the first install from a stick, the whole flash, /dev/fs0 (128 MB),
# is copied raw to RDCBACKUP/fs0.img on it; without that copy nothing is
# installed. With a programmer it puts the unit back as it was. It also holds
# the owner's data (the persistence partitions): keep it private.
#
# The flash filesystem is made writable only for the change and read-only
# again right after it. Only when the flash changed is the unit restarted, by
# ending HmiMain: the root application then resets the unit. Left in after the
# restart, the stick finds nothing to change and does not restart it again.
#
# Every run appends its report to RDCLOG.TXT on the stick, and copies the
# plugin's own log, /mnt/hbdebug/rdc/plugin.log, to RDCPLUGIN.TXT. The unit's
# dumper writes a core file of every crashing process to /mnt/hbdebug/core;
# HmiMain's are copied to RDCCORE/ on the stick, each once, for a debugger.
#
# A new version removes the mark of a failed use of the tyre view
# (src/plugin.cpp, mark_first_use), so that the plugin tries it again.
#
# The unit's coding is only read, with its own codingtool: REMOTE_HMI, which
# plugins need, on every run into RDCLOG.TXT, and the whole coding once into
# RDCCODING.TXT (keep it private). Each call is stopped after 20 s.
PATH=/bin:/usr/bin:/sbin:/usr/sbin:/opt/bin:/mnt/EFS_RO/opt/bin:/mnt/EFS_RO/bin:/proc/boot
export PATH
USB=/fs/usb0
[ -n "$1" ] && [ -d "$1" ] && USB=$1
EFS=/mnt/EFS_RO
DST=$EFS/Hmi/data/ro/Plugins/RDC
FILES="TyrePressure.so TyrePressure.xml TyrePressure.manifest"
BACKUP=RDCBACKUP
PLUGIN_LOG=/mnt/hbdebug/rdc/plugin.log
SCREEN_MARK=/mnt/hbdebug/rdc/screen.mark
CORES=/mnt/hbdebug/core
CODING=RDCCODING.TXT
EEPROM=RDCEEPROM
RESTART=0

flush() { sync 2>/dev/null; /bin/sync 2>/dev/null; }
writable() { mount -uw $EFS || mount -u -w /dev/fs0p3 $EFS; }
readonly_again() { flush; mount -ur $EFS || mount -u -r /dev/fs0p3 $EFS; flush; }

[ -d "$USB" ] || exit 0
exec >> "$USB/RDCLOG.TXT" 2>&1 || exit 80
echo "== tyre pressure plugin stick, at $USB"
date
pidin info 2>&1 | head -4

# Runs codingtool with the arguments given, ended after 20 s. No arithmetic or
# kill -0 (not sure on the unit's shell): a file marks the end.
coding() {
    DONE=/tmp/rdc_coding.done
    rm -f $DONE
    ( codingtool "$@"; echo > $DONE ) &

    for N in 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16 17 18 19 20; do
        [ -f $DONE ] && break
        sleep 1
    done

    if [ ! -f $DONE ]; then
        slay -f codingtool > /dev/null 2>&1
        echo "codingtool $* did not end in 20 s: ended" >&2
    fi

    rm -f $DONE
}

read_coding() {
    if ! whence codingtool > /dev/null; then
        echo "no codingtool on this unit"
        return
    fi

    ls -l $(whence codingtool)
    echo "coding, read only:"
    coding get gHMI fREMOTE_HMI 2>&1
    coding list gHMI fREMOTE_HMI 2>&1

    if [ ! -f "$USB/$CODING" ]; then
        coding get > "$USB/$CODING" 2>&1
        ls -l "$USB/$CODING"
    fi

    # The raw coding blocks and their signature, to learn at the desk what the signature covers.
    ls -lR /dev/eeprom/Coding 2>&1
    if [ ! -d "$USB/$EEPROM" ]; then
        cp -R /dev/eeprom/Coding "$USB/$EEPROM" 2>&1
        ls -lR "$USB/$EEPROM" 2>&1
    fi
}

backup_flash() {
    if [ -f "$USB/$BACKUP/fs0.img" ]; then
        echo "flash backup on the stick already"
        return 0
    fi

    mkdir -p "$USB/$BACKUP"
    echo "copying /dev/fs0 to $BACKUP/fs0.img"
    flush

    # Through a temporary name, so an interrupted copy never counts as a backup.
    if cp /dev/fs0 "$USB/$BACKUP/fs0.part" && mv "$USB/$BACKUP/fs0.part" "$USB/$BACKUP/fs0.img"; then
        ls -l "$USB/$BACKUP/fs0.img"
        flush
        return 0
    fi

    rm -f "$USB/$BACKUP/fs0.part"
    echo "FAILED: no flash backup, nothing installed"
    return 1
}

install_files() {
    TODO=
    for F in $FILES; do
        cmp -s "$USB/RDC/$F" "$DST/$F" || TODO="$TODO $F"
    done

    if [ -z "$TODO" ]; then
        echo "installed already, the same files"
        return 0
    fi

    backup_flash || return 1
    WAS_THERE=0
    [ -d "$DST" ] && WAS_THERE=1
    writable || { echo "FAILED: the flash filesystem did not become writable, nothing changed"; return 1; }
    mkdir -p "$DST"
    OK=1

    for F in $TODO; do
        rm -f "$DST/$F.new"
        if cp "$USB/RDC/$F" "$DST/$F.new" && cmp -s "$USB/RDC/$F" "$DST/$F.new" &&
            chmod 555 "$DST/$F.new" && mv -f "$DST/$F.new" "$DST/$F"; then
            echo "installed $F"
        else
            echo "FAILED: $F"
            OK=0
            break
        fi
    done

    if [ "$OK" = 0 ]; then
        rm -rf "$DST"
        echo "removed $DST again"
        RESTART=$WAS_THERE
    else
        RESTART=1
        if [ -f "$SCREEN_MARK" ]; then
            rm -f "$SCREEN_MARK" && echo "mark of the last version removed"
        fi
    fi

    readonly_again
}

remove_files() {
    if [ ! -d "$DST" ]; then
        echo "not installed, nothing to remove"
        return 0
    fi

    writable || { echo "FAILED: the flash filesystem did not become writable, nothing changed"; return 1; }
    rm -rf "$DST"
    [ -d "$DST" ] && echo "FAILED: $DST is still there" || echo "removed $DST"
    RESTART=1
    readonly_again
}

read_coding

if [ -f "$USB/REMOVE.TXT" ]; then
    remove_files
elif [ -d "$USB/RDC" ]; then
    MISSING=
    for F in $FILES; do
        [ -f "$USB/RDC/$F" ] || MISSING="$MISSING $F"
    done
    if [ -n "$MISSING" ]; then
        echo "FAILED: not on the stick:$MISSING"
    else
        install_files
    fi
else
    echo "neither RDC/ nor REMOVE.TXT on the stick: nothing to do"
fi

ls -l "$DST" 2>&1
df -k $EFS 2>&1
df -k /mnt/hbdebug 2>&1
ls -l /mnt/hbdebug/rdc 2>&1
if [ -f "$SCREEN_MARK" ]; then
    echo "mark present: HmiMain ended while the plugin first used the tyre view"
fi

if [ -f "$PLUGIN_LOG" ]; then
    cp "$PLUGIN_LOG" "$USB/RDCPLUGIN.TXT" && echo "plugin log copied to RDCPLUGIN.TXT"
else
    echo "no plugin log at $PLUGIN_LOG"
fi

ls -lR $CORES 2>&1
mkdir -p "$USB/RDCCORE"
for C in $(find $CORES -name 'HmiMain*' -type f 2>/dev/null); do
    N=${C##*/}
    cmp -s "$C" "$USB/RDCCORE/$N" && continue
    cp "$C" "$USB/RDCCORE/$N" && echo "core copied: $N"
done

if [ "$RESTART" = 1 ]; then
    echo "restarting the unit: ending HmiMain"
    flush
    slay -f HmiMain > /dev/null 2>&1
else
    echo "no restart"
fi

flush
