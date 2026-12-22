# bmw-cic-tpms

Tyre pressures and temperatures on E-series BMWs with the CIC head unit, on the
CIC's own vehicle status screen.

E-series cars never show the tyre pressures, not even with the tyre pressure
monitor (RDC) fitted at the factory, as on US cars, or retrofitted: the CIC
gets the four pressures on the bus but only ever shows warnings. Its tyre
screen has a field for a pressure and one for a temperature at each wheel, and
fills them on F-series cars only. This is a plugin for HmiMain, the CIC's user
interface, that fills them on an E-series car too.

**Work in progress. There is no release yet.** Use it only if you can bring a
CIC back on your own: keep the flash backup the stick makes, and have a way to
write it back.

## Status

- Version 0.8 fills the stock screen in an emulator that runs the CIC's own
  firmware. Not tried in a car yet. The parts it is made of have been: up to
  0.6 the plugin had a page of its own, which showed the pressures on the
  author's car (0.5, 2026-12-17), and the RDC unit answered the same
  diagnosis requests from inside that car's CIC.
- HmiMain build `B1107-501-1121A` only (E6x LCI, QNX 6.3.2 on SH4). Before it
  touches HmiMain, the plugin compares the code at every address it uses with
  the bytes in `src/hmimain.h`; on any other build it does nothing.
- The CIC must be coded for the tyre screen: `RDC_SAFETY` active.
- Plugins load only with `REMOTE_HMI` coded active in the CIC. Code it with
  NCS Expert. Coding the CIC again later puts it back to its default unless
  it is in your manual changes (FSW/PSW).
- The pressures come from the RDC unit's bus message `0x31C`. Tested with the
  third-generation unit (RDC LC). The second generation (RDC60/RDC72, US
  cars) fills `0x31C` the same way in its firmware; not tried on a car yet.
- The temperatures are not on the bus. The plugin asks the RDC unit for them by
  diagnosis, through the CIC's own MOST-over-IP server: when the tyre screen is
  opened and every 15 seconds while it stays open, never otherwise. That
  server's protocol was worked out and documented by josemalm32
  (`cic-plugin-framework`). Only the RDC LC unit has been asked this way.
- While the car stands, the RDC unit gives the values of the last drive.

## Use

Vehicle information > Vehicle status, then the tyre icon. With the ignition on
the values are there, in the units set in the CIC (bar, kPa or psi; degrees
Celsius or Fahrenheit). The first time, dashes stand in all fields until every
value has come, for five seconds at most; a wheel without a value keeps its
dashes.

## Plan

1. **1.0:** the stock screen as it is now, once it has proved itself in the car,
   with install and remove sticks.
2. **More CIC builds:** find the same functions in other HmiMain builds, by
   exported names where HmiMain has them and by code patterns where not.

## Layout

| Path | What |
|---|---|
| `src/plugin.cpp` | the plugin: `pluginAppInfo`, create and destroy, the stock screen |
| `src/diagnosis.cpp` | diagnosis requests through the CIC's MOST-over-IP server |
| `src/log.cpp` | the log on the hard disk |
| `src/framework.h` | the framework classes used, declared by hand |
| `src/hmimain.h` | the HmiMain functions and offsets used, with code fingerprints |
| `stubs/libAppFramework.A.so.syms` | the framework exports used; the build links against a stub made from it |
| `package/RDC/` | the manifest and an empty page description |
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
the car's `libAppFramework.A.so`, `libCoreFramework.A.so`, `libecpp-ne.so.4`,
`libsocket.so.2` and `libc.so.2`, the build also checks that each imported symbol exists there.

## Install and remove

A FAT32 stick (the CIC does not read exFAT):

```sh
stick/make-stick.sh /Volumes/STICK           # installs build/RDC
stick/make-stick.sh /Volumes/STICK remove    # removes it
```

Insert it with the CIC running. Before the first install the script copies
the whole flash, `/dev/fs0` (128 MB), to `RDCBACKUP/fs0.img` on the stick, and
installs nothing without that copy: with a programmer it restores the unit.
It also saves the car's coding once, as `RDCCODING.TXT` and the raw blocks in
`RDCEEPROM/`. All of these hold the car's data, the VIN among it: keep them
private and do not attach them to public reports. Then the script writes the
files to `/mnt/EFS_RO/Hmi/data/ro/Plugins/RDC` and restarts the unit when
something changed. Its report is `RDCLOG.TXT` on the stick; the plugin's own log
(`/mnt/hbdebug/rdc/plugin.log`) is copied to `RDCPLUGIN.TXT` on every run.

The CIC runs a stick's script when the stick is put in while it is up; a stick
left in during a restart is not run again. A plugin that makes HmiMain fail
while loading can put the unit into a restart loop that ends before the
stick's script gets its turn. So at start-up the plugin only puts its own
functions into the method table of the tyre screen, and calls into HmiMain
wait until the driver opens that screen. If HmiMain ends during the first of
those calls, the plugin leaves the screen alone from the next start on, until
the stick installs another version.

## Licence

GPL-3.0, see `LICENSE`.
