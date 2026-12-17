# Tyre pressure plugin for the BMW CIC

A plugin for HmiMain, the user interface of the BMW CIC head unit, that shows
the four tyre pressures of the tyre pressure monitor (RDC) on a page of its
own. Written for HmiMain `B1107-501-1121A` (E60 LCI build), QNX 6.3.2 on SH4.

Plugins load only with `REMOTE_HMI` coded active in the CIC.

## Status

Stage 1 works on the author's E63 (2026-12-15): the entry is the last one of
the vehicle information menu (`applicationType="VehicleInformation"`), and
every page opening and press of Refresh reaches the plugin.

Stage 2: when the page is first opened, the plugin registers a listener on
HmiMain's `CRDCValues` property, which the CIC fills from the tyre pressure
monitor's bus message `0x31C`, and shows the pressures, 25 mbar per step. The
status line shows the update count and the seven raw bytes. Before calling
into HmiMain the plugin compares the code at every address it uses with the
bytes in `src/hmimain.h`; on another HmiMain build it calls nothing and says
so. Its log is `/mnt/hbdebug/rdc/plugin.log`.

Version 0.2 called HmiMain from the page handler and restarted the unit each
time the page opened: HmiMain keeps its services per thread, and that thread
has none. Version 0.3 queues the registration to HmiMain's own thread
through its executor, as the CarPlay plugin does, and checks for a service
manager before the first call. Since 0.3.1 (the executor wants a non-null
object) it works on the car: parked, the page showed 2.05 / 2.10 / 2.20 /
2.23 bar on 2026-12-16.

## Plan

All of it for E-series cars, which have no stock tyre pressure display.

1. **1.0, the minimum: a menu entry with the four pressures.** 0.4 brings
   0.3.2's start-up reasons, values that update on the page by themselves
   (Refresh stays until that is seen while driving) and a plain status line
   instead of the raw bytes, and the pressure unit the driver set in the
   CIC (bar, kPa or psi): HmiMain gives plugins `mmi.units`, whose
   `airPressure` is that setting. The install stick also codes `REMOTE_HMI` active
   when it is not, with the CIC's own `codingtool` and after saving the
   coding to the stick, so nothing else has to be done to the car. It checks
   that on every run, also when the plugin is already installed: coding the
   CIC again with NCS Expert puts `REMOTE_HMI` back to its default unless it
   is among the manual changes (FSW/PSW), and then plugins stop showing in
   the menu until the stick is put in once more. The remove stick is a
   separate one and leaves `REMOTE_HMI` as it is: other plugins need it too. Before 1.0: the wheel order checked
   on the car (let one tyre down a little), install and remove sticks, a
   licence.
2. **The stock vehicle status screen.** The pressures in the text fields the
   stock tyre display uses (`CPeerL6VehicleCheckRDC`), as on cars that have
   it from the factory.
3. **Temperatures.** They are not in `0x31C`; the RDC unit gives them in its
   diagnosis data blocks, to be read from inside the CIC through its
   diagnosis path.

## Layout

| Path | What |
|---|---|
| `src/plugin.cpp` | the plugin: `pluginAppInfo`, create and destroy, handlers |
| `src/framework.h` | the framework classes used, declared by hand |
| `src/hmimain.h` | the HmiMain functions and offsets used, with code fingerprints |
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
