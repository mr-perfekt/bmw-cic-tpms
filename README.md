# Tyre pressure plugin for the BMW CIC

A plugin for HmiMain, the user interface of the BMW CIC head unit, that shows
the four tyre pressures of the tyre pressure monitor (RDC) on a page of its
own. Written for HmiMain `B1107-501-1121A` (E60 LCI build), QNX 6.3.2 on SH4.

Plugins load only with `REMOTE_HMI` coded active in the CIC.

## Status

Stage 1: a page with fixed text ("-- bar" for each wheel), reached from the
vehicle information menu (`applicationType="VehicleInformation"`). It shows
that HmiMain loads the library, lists the entry and calls the handlers: the
status line counts how often the page was shown and how often Refresh was
pressed. No vehicle data yet. Works on the author's E63 (2026-12-15): the
entry is the last one of the Vehicle info menu and every page opening and
button press reaches the plugin.

## Layout

| Path | What |
|---|---|
| `src/plugin.cpp` | the plugin: `pluginAppInfo`, create and destroy, handlers |
| `src/framework.h` | the framework classes used, declared by hand |
| `stubs/libAppFramework.A.so.syms` | the framework exports used; the build links against a stub made from it |
| `package/RDC/` | the manifest and the page description |
| `stick/` | the USB stick script that installs or removes the plugin |
| `tools/check_imports.py` | checks the plugin's imports against the car's libraries |
| `tools/copiescr.py` | encodes a stick script as the CIC expects it |

## Build

Needs the QNX Momentics 6.3.2 SDK (gcc 3.3.5 for SH4), installed for a Linux
host, and Docker (on a Mac, Colima will do): the SDK's tools are 32-bit x86
Linux programs and run in a `linux/386` container.

```sh
QNX=~/Documents/QNX/qnx632 ./build.sh
```

`build/RDC/` is the plugin folder. With `CIC_LIBS` pointing at a folder with
the car's `libAppFramework.A.so`, `libCoreFramework.A.so`, `libecpp-ne.so.4`
and `libc.so.2`, the build also checks that each imported symbol exists there.

## Install and remove

A FAT32 stick (the CIC does not read exFAT):

```sh
stick/make-stick.sh /Volumes/STICK           # installs build/RDC
stick/make-stick.sh /Volumes/STICK remove    # removes it
```

Insert it with the CIC running. Before the first install the script copies
the whole flash, `/dev/fs0` (128 MB), to `RDCBACKUP/fs0.img` on the stick, and
installs nothing without that copy: with a programmer it restores the unit.
It holds the owner's data, so keep it private. Then the script writes the
files to `/mnt/EFS_RO/Hmi/data/ro/Plugins/RDC` and restarts the unit when
something changed. Its report is `RDCLOG.TXT` on the stick; the plugin's own log
(`/mnt/hbdebug/rdc/plugin.log`) is copied to `RDCPLUGIN.TXT` on every run.

The CIC runs a stick's script when the stick is put in while it is up; a stick
left in during a restart is not run again. A plugin that makes HmiMain fail
while loading can put the unit into a restart loop that ends before the
stick's script gets its turn. So the plugin does
nothing at start-up beyond what working third-party plugins do, and anything
riskier will wait until its page is opened.

## Licence

Not chosen yet.
