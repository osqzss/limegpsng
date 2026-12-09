# limegpsng

Real-time GPS L1 C/A signal simulator for the LimeSDR, built on the
native C++ API of [LimeSuiteNG](https://github.com/myriadrf/LimeSuiteNG).

limegpsng is a port of [LimeGPS](https://github.com/osqzss/LimeGPS) from the
legacy LimeSuite C API to LimeSuiteNG. It generates the baseband
signal on the host in real time and streams it to the LimeSDR TX at
2.5 MS/s, with the LO at 1575.42 MHz.

## Warning

Transmitting at the GPS L1 frequency is illegal in most countries and
can disturb GNSS receivers around you. Connect the LimeSDR TX to the
receiver by cable, through an attenuator, and never radiate the signal
over the air. The tested setup uses 50 dB of attenuation (see "Tested
setup" below).

## Requirements

- Linux. Tested on Ubuntu 24.04 with GCC 13 and CMake 3.28.
- CMake 3.16 or later, a C11/C++17 compiler.
- LimeSuiteNG v25.1.0 (commit cbcc0fd), built with libusb support.
- A LimeSDR. The LimeSDR Mini V2 is tested and has a measured default TX
  path. Other LimeSuiteNG boards need `--path`.

limegpsng also builds against LimeSuiteNG `main` (tested at f04cff7, build
only). The stream API differs between the two versions, and limegpsng
selects the right call at compile time.

## Building LimeSuiteNG

```
sudo apt install build-essential cmake pkg-config libusb-1.0-0-dev git
git clone https://github.com/myriadrf/LimeSuiteNG.git
cd LimeSuiteNG
git checkout v25.1.0
cmake -B build -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/usr/local \
      -DBUILD_GUI=OFF -DBUILD_PLUGINS=OFF -DBUILD_DOCS=OFF
cmake --build build -j$(nproc)
sudo cmake --install build
sudo ldconfig
```

- libusb-1.0 must be found at configure time; otherwise USB devices,
  including the Mini V2, are silently left out. Check the CMake output.
- Keep the udev rules (installed by default), so the device can be used
  without root.

## Building limegpsng

```
cmake -B build
cmake --build build -j$(nproc)
```

The binary is `build/limegpsng`. `sudo cmake --install build` installs it
to `/usr/local/bin`. If LimeSuiteNG is installed under another prefix, add
`-DCMAKE_PREFIX_PATH=<prefix>` to the first command.

## Usage

```
Usage: limegpsng [options]
Options:
  -e <gps_nav>      RINEX navigation file for GPS ephemerides (required)
  -y <yuma_alm>     YUMA almanac file for GPS almanacs
  -u <user_motion>  User motion file (dynamic mode)
  -g <nmea_gga>     NMEA GGA stream (dynamic mode)
  -l <location>     Lat,Lon,Hgt (static mode) e.g. 35.274,137.014,100
  -t <date,time>    Scenario start time YYYY/MM/DD,hh:mm:ss
  -T <date,time>    Overwrite TOC and TOE to scenario start time ('now' allowed)
  -d <duration>     Duration [sec] (max: 86400)
  -a <rf_gain>      Normalized TX gain [0.0 ... 1.0] (default: 0.1)
  -m <elv_mask>     Elevation mask [deg] (default: 0)
  -I                Disable ionospheric delay for spacecraft scenario
  -N                Disable tropospheric delay
  -p                Disable path loss and hold power level constant
  -v                Verbose output (device and stream status)
  --device <str>    Device filter (name, serial or handle string)
  --channel <n>     TX channel (default: 0)
  --path <name>     TX path name (default: measured board default, see --list)
  --gain-db <dB>    TX gain in dB (overrides -a)
  --list            List devices, TX paths and gain ranges, then exit
  -h, --help        Show this help
```

Without `-l`, `-u` or `-g`, the static location defaults to
40.7850916, -73.968285, 100 (the LimeGPS default). Without `-d`, the scenario
runs for 24 hours (static) or until the end of the motion file.

### Examples

List connected devices, their TX paths and gain ranges:

```
limegpsng --list
```

Static location, 5 minutes, with the example ephemeris (GPS broadcast
ephemeris of 2026-12-02; the scenario starts at its first entry,
2026/12/02 00:00:00 GPS time):

```
limegpsng -e brdc/brdc3360.26n -l 35.274,137.014,100 -d 300
```

Dynamic scenario from a user motion file (`t,x,y,z` per line, ECEF metres,
10 Hz) or an NMEA GGA file:

```
limegpsng -e brdc/brdc3360.26n -u circle.csv
limegpsng -e brdc/brdc3360.26n -g track_gga.txt
```

Current time, with an old ephemeris file (`-T` moves the ephemeris times to
the scenario start time, so the receiver accepts them):

```
limegpsng -e brdc/brdc3360.26n -l 35.274,137.014,100 -T now
```

For a realistic scenario at the current time, use the daily GPS broadcast
ephemeris file (`brdcDDD0.YYn`) of that day with `-t now`.

Stop at any time with Ctrl-C; limegpsng stops the stream and releases
the device.

### Output

limegpsng prints the device setup and the values read back from the
device, then the generator's satellite table and progress. With `-v` it
prints the stream status once a second, and a summary at the end:

```
Summary: FIFO   0.0%, FIFO underruns 1, stream underrun 0, loss 0, late 0, 7.53 MB/s
```

Stream underrun, loss and late should stay at 0. The FIFO underrun count
normally reaches 1 at the start of transmission and stays there.

At start-up LimeSuiteNG prints a "Low calibration test signal level"
warning during TX calibration. In testing it had no visible effect on
reception.

## TX gain and path

- `-a` maps 0.0 ... 1.0 linearly onto the device's TX gain range
  (0 ... 52 dB on the Mini V2). The default 0.1 requests 5.2 dB; the Mini
  V2 reads back 6.0 dB. `--gain-db` sets the gain in dB directly. Values
  outside the range are rejected.
- The TX path for the Mini V2 defaults to `Band2`. At the same gain it gave
  about 7 dB more C/N0 at L1 on a u-blox NEO-M8T than `Band1`. Other boards
  have no measured default; choose one with `--path` (names from `--list`,
  case is ignored).
- The TX low-pass filter is set to 5 MHz and the oversampling is left to
  LimeSuiteNG (32x at 2.5 MS/s, CGEN 320 MHz).

## Differences from LimeGPS

- LimeSuiteNG native C++ API instead of the legacy LimeSuite C API.
- The signal generator with new options: tropospheric delay
  (on by default, `-N` to disable), YUMA almanac (`-y`), elevation mask
  (`-m`), constant power level (`-p`).
- No interactive keyboard mode.
- `--device`, `--channel`, `--path`, `--gain-db` and `--list` options; the
  measured default TX path for the Mini V2.
- `-a` outside 0.0 ... 1.0 is an error instead of being clamped.
- Input files are checked before the device is opened.

## License

MIT License. See [LICENSE](LICENSE).
