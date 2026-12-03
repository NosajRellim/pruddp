# pruddp

Drive WS2812B / NeoPixel / SK6812 / WS2811 LED strips from a **BeagleBone Black**, fed over the
network with **DDP** (the protocol LedFx, xLights and WLED-style senders use). Pixel timing is done
by the BeagleBone's PRU0, so the strips stay glitch-free while Linux is busy.

- Up to 8 strips at once (7 usable pins on a stock BeagleBone Black), all updated in parallel.
- Runs on the **stock BeagleBoard.org Debian image** (5.10 kernel, PRUs under remoteproc). No
  custom kernel, no device-tree rebuild; for up to 4 strips no boot change at all.
- Free and open source (MIT). Written from scratch; no licence keys.

> Status: 0.1.0. Verified in simulation (the PRU firmware binary is run in a cycle-counting simulator
> and its output waveform decoded back to pixels) and on real hardware: running on a BeagleBone Black
> (stock BeagleBoard.org Debian 12) driving a WS2812B strip - first light, chase/comet/fill patterns,
> and live music-reactive playback via LedFx over DDP all confirmed on the bench. Parallel multi-output
> (up to 8 strips) is exercised in simulation; not yet all hardware-tested.

## How it fits together

```
music --> LedFx (PC/server, turns audio into effects) --DDP/UDP 4048--> pruddp (BeagleBone) --> PRU0 --> strips
```

## Hardware

| Header pin | PRU0 R30 bit | Notes |
|---|---|---|
| P9_30 | 2 | free; hardware-verified |
| P9_27 | 5 | NO output on the tested BBB (stock Debian 12) despite correct pruout mux - avoid; use P8_12 |
| P8_12 | 14 | free; hardware-verified (recommended) |
| P8_11 | 15 | free on the stock image |
| P9_31 | 0 | HDMI audio pin: needs `disable_uboot_overlay_audio=1` |
| P9_29 | 1 | HDMI audio pin: needs `disable_uboot_overlay_audio=1` |
| P9_28 | 3 | HDMI audio pin: needs `disable_uboot_overlay_audio=1` |
| P9_91, P9_92 | 6, 4 | second balls of P9_41 / P9_42; advanced |
| P9_25 | 7 | carries the 24.576 MHz audio clock on the BBB; avoid |

> Hardware-verified so far: **P9_30** (bit 2) and **P8_12** (bit 14). **P9_27** configures correctly (pruout,
> mode 5) but produced no output on the tested stock Debian 12 image, so avoid it; the P8-header pins (P8_12,
> P8_11) are the most reliable. The remaining bit assignments are inferred from the TRM, not yet hardware-checked.

- The BeagleBone drives 3.3 V. Most strips accept it over a short wire; for long runs or picky strips
  put a 3.3 V to 5 V buffer between the pin and the strip's data input.
- Power the strips from their own 5 V supply, sized for the strip (up to about 60 mA per pixel at
  full white), and join its ground to the BeagleBone's ground (P9_1 / P9_2).

## Install (on the BeagleBone)

```
git clone <this repository> pruddp
cd pruddp
sudo ./scripts/install.sh
```

The script installs `build-essential` and `binutils-pru`, builds, runs the unit tests, installs
`/usr/local/sbin/pruddp`, `/lib/firmware/pruddp-pru0.elf`, `/etc/pruddp.conf` (kept if present) and
the `pruddp` systemd service. Only when the configuration uses an HDMI-audio pin does it add
`disable_uboot_overlay_audio=1` to `/boot/uEnv.txt` (after a dated backup) and ask for a reboot.
`sudo ./scripts/uninstall.sh` removes it again (`--purge`, `--restore-uenv`).

## Configure

`/etc/pruddp.conf`, one `output` line per strip, in DDP order:

```
output = P9_30 300 GRB
output = P9_27 300 GRB
output = P8_12 300 GRB
ddp_port = 4048
brightness = 100
timing = ws2812
idle_timeout = 5
```

The DDP device is the strips back to back: here pixels 0-299 are the first strip, 300-599 the
second, 600-899 the third. `sudo systemctl restart pruddp` after a change.

Test the wiring without a sender:

```
sudo systemctl stop pruddp
sudo pruddp --test rainbow
```

## LedFx

Add a device of type DDP with the BeagleBone's IP address, port 4048 and the total pixel count
(900 in the example). Split it into one virtual strip per output if you want effects per strip.

## Limits

- Longest strip x number of strips <= 3008 pixels (PRU shared RAM), e.g. 3 x 1000 or 7 x 429.
- A frame takes about 30 us per pixel of the longest strip (300 pixels: 9 ms, so 60 fps is fine).
- RGB strips only for now; RGBW (SK6812 RGBW) is not supported yet.
- pruddp takes over PRU0. PRU1 is left alone.

## How it works

- `firmware/pruddp_pru0.S` (PRU assembly, GNU binutils) waits for a frame in PRU shared RAM and
  clocks it out on every active pin at once. Each bit's edges are scheduled from the PRU cycle
  counter, so timing does not depend on how long the work in between takes.
- `src/` is the daemon: DDP receiver, colour order and brightness, remoteproc firmware loading,
  pinmux through the cape-universal helpers, shared RAM through `/dev/mem`.
- `firmware/shared.h` is the shared RAM layout both sides use.

## Building and testing without a BeagleBone

```
make            # needs a C compiler, cpp and binutils for the PRU (pru-as, pru-ld)
make check      # unit tests, PRU simulation, end-to-end DDP -> simulated PRU -> pixels
```

`tools/build-binutils-pru.sh` builds the PRU binutils on hosts without a `binutils-pru` package.

## License

MIT, see `LICENSE`.
