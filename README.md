# bmw-cic-tpms

Tyre pressures and temperatures on E-series BMWs with the CIC head unit, on the
CIC's own vehicle status screen.

E-series cars never show the tyre pressures, not even with the tyre pressure
monitor (RDC) fitted at the factory, as on US cars, or retrofitted: the CIC
gets the four pressures on the bus but only ever shows warnings. Its tyre
screen has a field for a pressure and one for a temperature at each wheel, and
fills them on F-series cars only. This is a plugin for HmiMain, the CIC's user
interface, that fills them on an E-series car too.

![The CIC's tyre screen with a pressure and a temperature at each wheel](docs/tyre-screen.png)

The picture above is the CIC's firmware with the plugin in an emulator, fed with
the values of a real drive. In the car, an E63, it looks like this, in bar and
after switching the CIC to psi:

![The stock tyre screen on an E63, pressures in bar and temperatures at each wheel](docs/tyre-screen-bar.jpg)

![The same screen after switching the CIC to psi](docs/tyre-screen-psi.jpg)

Use it at your own risk, and only if you can bring a CIC back on your own: keep
the flash backup the stick makes, and have a way to write it back.

## What the car needs

- A tyre pressure monitor with a sensor in each wheel (RDC), from the factory
  or retrofitted, of the second (RDC60, RDC72) or third generation (RDC LC).
  The runflat indicator (RPA) measures no pressures.
- A CIC with the HmiMain build `B1107-501-1121A` (E6x LCI) or
  `B1107-501-1123L` (seen in an E84 and an E89). On any other build the plugin
  does nothing.
- **`REMOTE_HMI` coded active (`aktiv`) in the CIC. Without it the CIC loads no
  plugins at all, and this one stays invisible.** The install stick only reads
  this coding and writes it to `RDCLOG.TXT`; it does not change it. A later
  release is to set it by itself. Until then, one of:
  - NCS Expert. Keep it in your manual changes (FSW/PSW): coding the CIC again
    later puts it back to its default otherwise.
  - [EWESB Coder](https://github.com/Wozzify/EWESB-Coder-Cic), a USB stick by
    others that codes it, and four more parameters with it, from inside the
    CIC, without a laptop. Not tried by the author of this plugin.
- `RDC` and `RDC_SAFETY` coded active in the CIC. `RDC` brings up the tyre screen
  itself; `RDC_SAFETY` switches on the pressure and temperature fields in it.

## Status

- 1.0 is the first release. On the author's car, an E63 with the
  third-generation RDC unit (RDC LC), the same code (0.8, only the version
  number differs) showed pressures and temperatures with the car standing
  (2026-12-23). On a drive it was first
  watched on 2026-12-26: the pressures and temperatures were there.
- 1.1 adds the build `B1107-501-1123L`: its test version 1.0.1-rc1 showed
  pressures and temperatures in an owner's E84 (2026-12-28). The owner of a
  2013 US E89 with the same build reports that it works there too (2026-12-31).
- The owner of a 2011 US E70 with the third-generation RDC unit and
  `B1107-501-1121A` reports that 1.1 shows all four pressures and keeps them
  up to date (2026-12-31). On one drive the temperatures stayed at dashes,
  probably because another app kept the CIC's diagnosis server busy.
- 1.1 also adds the temperatures of the second-generation RDC unit. They work
  in an emulator of the CIC that runs the original firmware, with a stand-in
  for the RDC unit, and have not been in a car yet.
- Before it touches HmiMain, the plugin compares the code at every address it
  uses with the bytes in `src/hmimain.h`; if one differs, it does nothing.
- The pressures come from the RDC unit's bus message `0x31C`. The second
  generation (RDC60/RDC72, US cars) fills `0x31C` the same way in its firmware;
  not tried on a car yet.
- The temperatures are not on the bus. The plugin asks the RDC unit for them by
  diagnosis, through the CIC's own MOST-over-IP server: when the tyre screen is
  opened and every 15 seconds while it stays open, never otherwise. That
  server's protocol was worked out and documented by josemalm32
  (`cic-plugin-framework`). The second generation keeps them in other blocks
  than the third, which its unit refuses; the plugin then asks for its own.
  That is read from its firmware and works in an emulator, on a car only the
  RDC LC unit has been asked.
- While the car stands, the RDC unit gives the values of the last drive.

## Use

Vehicle information > Vehicle status, then the tyre icon. Switch the ignition
on: without it the screen stays grey and has no values, as the CIC's own. The
values are in the units set in the CIC (bar, kPa or psi; degrees Celsius or
Fahrenheit) and follow when you change them. The first time, dashes stand in
all fields until every value has come, for five seconds at most; a wheel
without a value keeps its dashes.

## Plan

1. **Coding from the stick:** the install stick sets `REMOTE_HMI` itself where
   it is not active.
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

1. Check that `REMOTE_HMI` is coded active, see
   [What the car needs](#what-the-car-needs).
2. Take a FAT32 stick (the CIC does not read exFAT) with at least 200 MB free.
   Unpack `bmw-cic-tpms-1.1-install.zip` from the
   [releases](https://github.com/mr-perfekt/bmw-cic-tpms/releases) into its
   root: `copie_scr.sh` and the folder `RDC` lie at the top.
3. Start the car's electronics and wait until the CIC is fully up, then put the
   stick in. The first time it copies the flash before anything else, which
   takes minutes. The CIC restarts by itself when it is done; take the stick
   out after that.
4. Nothing to see? `RDCLOG.TXT` on the stick has the report, with the line
   `fREMOTE_HMI vAKTIV` when the coding is right.

To remove the plugin, do the same with `bmw-cic-tpms-1.1-remove.zip`. Its
`REMOVE.TXT` always wins: delete that file from the stick before you install
again.

With your own build, a script prepares the stick:

```sh
stick/make-stick.sh /Volumes/STICK           # installs build/RDC
stick/make-stick.sh /Volumes/STICK remove    # removes it
```

Before the first install the script copies the whole flash, `/dev/fs0`
(128 MB), to `RDCBACKUP/fs0.img` on the stick, and installs nothing without
that copy: with a programmer it restores the unit.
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

## Reporting a problem

Please use the [issue form](https://github.com/mr-perfekt/bmw-cic-tpms/issues/new?template=problem.yml)
and attach the logs. The way to get them:

1. Install the release as above, even if your CIC has another build than the two
   listed. On a build it does not know the plugin does nothing and says so in
   its log.
2. Open the tyre screen with the ignition on.
3. Put the install stick in once more and leave it in for a minute or two. Only
   now is the plugin's log copied to it. The CIC does not restart this time.
4. Attach `RDCLOG.TXT` and `RDCPLUGIN.TXT`, and nothing else from the stick: the
   other files hold your car's data. No `RDCPLUGIN.TXT` on the stick means that
   the CIC did not load the plugin, most likely because `REMOTE_HMI` is not
   coded active.

Say also which build the CIC has, if you know it (the text that looks like
`B1107-501-1121A`), and which car it is. You do not have to compile anything.

## Licence

GPL-3.0, see `LICENSE`.
