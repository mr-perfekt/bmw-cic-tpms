# bmw-cic-tpms

Tyre pressures on E-series BMWs with the CIC head unit.

E-series cars never show the tyre pressures, not even with the tyre pressure
monitor (RDC) fitted at the factory, as on US cars, or retrofitted: the CIC
gets the four pressures on the bus but only ever shows warnings. This is a
plugin for HmiMain, the CIC's user interface, that shows them on a page of its
own in the vehicle information menu.

![The plugin's page on an E63 with a CIC: four tyre pressures in bar](docs/tyre-pressure-page.jpg)

**Work in progress. There is no release yet.** Use it only if you can bring a
CIC back on your own: keep the flash backup the stick makes, and have a way to
write it back.

## Status

- Runs on the author's car: version 0.5 fills the page by itself a few
  seconds after it is opened (2026-12-17, above). The pressures are always in
  bar for now.
- HmiMain build `B1107-501-1121A` only (E6x LCI, QNX 6.3.2 on SH4). Before it
  calls into HmiMain, the plugin compares the code at every address it uses
  with the bytes in `src/hmimain.h`; on any other build it calls nothing and
  the page says "RDC: other HmiMain build".
- Plugins load only with `REMOTE_HMI` coded active in the CIC. Code it with
  NCS Expert. Coding the CIC again later puts it back to its default unless
  it is in your manual changes (FSW/PSW).
- The pressures come from the RDC unit's bus message `0x31C`. Tested with the
  third-generation unit (RDC LC). The second generation (RDC60/RDC72, US
  cars) fills `0x31C` the same way in its firmware; not tried on a car yet.

## Plan

1. **1.0:** the page with the four pressures in the unit set in the CIC (bar,
   kPa or psi), the texts in the CIC's language, install and remove sticks.
2. **More CIC builds:** find the same functions in other HmiMain builds, by
   exported names where HmiMain has them and by code patterns where not.
3. **The stock vehicle status screen:** the pressures in the fields the stock
   tyre display has (`CPeerL6VehicleCheckRDC`).
4. **Temperatures**, where the RDC unit gives them: not in `0x31C`, but in
   its diagnosis data, to be read from inside the CIC.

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
It also saves the car's coding once, as `RDCCODING.TXT` and the raw blocks in
`RDCEEPROM/`. All of these hold the car's data, the VIN among it: keep them
private and do not attach them to public reports. Then the script writes the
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

GPL-3.0, see `LICENSE`.
