# swsdump: the watch's flash over SWS, with an M5StickS3

Reads, and when asked writes, the TLSR8232's whole flash (512 KB) over its SWS
debug pin, using an M5StickS3 as the programmer. `swsdump.py` only reads.
`swsflash.py` puts RetroWatch back on a watch that can't take an update over
Bluetooth. The StickS3 firmware sends the flash only read, status, write
enable, 4 KB sector erase and page program: never a status-register write
(the protection bits) or a whole-chip erase.

**Status: not proven on the watch yet.** On the first try (2026-12-14), with
the stock firmware, the KW18's SWS line sat at 0 V and the chip never
answered. RetroWatch is easier: it never sleeps and leaves the SWS pin to the
SWS hardware (it only reads the button on it). Details are on the wiki's
Firmware Backup page.

## Putting RetroWatch back on

**Emergency recovery only.** It means opening the watch and soldering to it.
It brought the KW18 back from RetroWatch 13 to RetroWatch 15 on 2026-12-17,
and it is not part of any plan: every firmware change has to be safe over
Bluetooth on its own, with a proven way back.

For a KW18 stuck on a RetroWatch that can't take updates (RetroWatch 13 was,
see `firmware/retrowatch/README.md`, Risks). It writes the flash the watch
would have if the stock firmware had just installed the newest RetroWatch: the
original flash (`firmware/stock/kw18-stock-2806.bin`), with RetroWatch in the second bank and the stock
image's marker zeroed. RetroWatch then starts on trial, so a restart brings
the stock firmware back until the app keeps RetroWatch. The original has no
Bluetooth address in it: the watch keeps its own. That flash is tested, with every power cut, by `make test-kw18` in
`firmware/common`.

You need:
- a Windows PC with Python 3 on the PATH (python.org, tick "Add to PATH");
- the M5StickS3 and its USB-C cable;
- the watch opened, with a thin wire soldered to its SWS pad and one to GND.

Steps:
1. Charge the watch first: it runs on its own battery throughout.
2. Wire it as below: G1 to SWS, GND to GND. Nothing else is needed. G10 to
   RESETB is optional.
3. Plug the StickS3 into the PC.
4. In PowerShell, run:

   ```powershell
   irm https://raw.githubusercontent.com/pegacha/kw18-retrowatch/main/tools/swsdump/flash.ps1 | iex
   ```

   It always fetches the newest version, and so does a saved copy of
   `flash.ps1`: run as a file, it updates itself first. It downloads the tools
   and the newest RetroWatch image (from the repository's catalog) into
   `%USERPROFILE%\kw18-flash`, and checks the original flash by its SHA-256. Nothing
   already there is installed again:
   - pyserial is installed only if it's missing;
   - esptool is installed only if the StickS3 needs flashing;
   - the StickS3 is flashed only if it doesn't already run version 5. For
     that it may ask you to hold its side button for 2 s (green LED blinks)
     and then press it once.
5. It connects and checks the flash isn't write-protected. It never changes
   the protection itself. Then it saves the watch's flash as it is now
   (`kw18-flash-before-sws-*.bin`), shows how many sectors differ and waits
   for Enter. Ctrl+C there stops it without writing anything.
6. After Enter, it writes (a few minutes), reads the whole flash back, checks
   that it matches exactly, and restarts the watch. Don't press the watch's
   button meanwhile: it's on the SWS pin.
7. The watch starts RetroWatch on trial. Open the app, let it connect, and
   keep RetroWatch on the firmware screen. Then the wires can come off.

If it stops, leave the wires on and run the same line again: it carries on
with what still differs. Within 12 hours of a stopped run it starts from the
backup that run saved (`--resume`), after reading the two first sectors again
to check they haven't changed; otherwise it reads the whole flash afresh. The
full read-back at the end checks every byte either way. The order it writes in
keeps a complete image bootable after every single erase or program, so even
a watch that loses power halfway starts something:
1. RetroWatch into the second bank, with its boot flag blank. The watch still
   boots what it had.
2. That flag set. Both banks are bootable, and the ROM still picks bank 0.
3. Bank 0's marker zeroed. From here the ROM starts the new RetroWatch.
4. The stock firmware into bank 0, the sector with the marker last.
5. The rest of the flash, as in the original, except the watch's own address
   and calibration.

`test_swsflash.py` checks this against a simulated StickS3. It stops the run
at each erase and program, runs again (every second time from the saved
backup), and checks that it finishes. Page writes go to the StickS3 in 64-byte
pieces, since its USB serial port only buffers 256 bytes. If it doesn't connect, the script probes the SWS line; send its
output.

## Wiring

![Wiring](wiring.svg)

Two wires, from the StickS3's Hat header (the 16-pin header on top):

| StickS3 | Watch (TLSR8232, 32-pin) |
|---|---|
| GND (header pin 1) | GND (the board's -5V pad is probably ground: check with a meter) |
| **G1** (header pin 7) | **SWS, chip pin 1** |

- On the KW18 the SWS pad is on the back of the board, labelled `SWS`. The
  unlabelled pad by the right-hand screw is ground, not SWS. Otherwise, pin 1 is the
  corner next to the dot on the chip: solder a thin wire to the pin or to a
  via that leads to it.
- A 330 Ω to 1 kΩ resistor in series with SWS is safer, in case the watch's
  firmware drives that pin, but it isn't required: the StickS3 drives G1 at its
  weakest strength. Without one, don't leave the wire on while the watch runs
  normally.
- Leave the watch on its own battery. Don't connect the StickS3's 3V3 or 5V.
- Before wiring, check with a meter that G1 sits at 3.3 V or less with the
  StickS3 on.
- Optional: G10 (the Grove port's white wire) to RESETB, chip pin 26, lets the
  StickS3 reset the watch. Without it, the StickS3 keeps trying until it
  catches the watch awake. Pressing the watch's button helps.

## Dumping in one go

On a Windows PC with Python 3, wire the StickS3 to the watch, plug it in, and
run this in PowerShell:

```powershell
irm https://raw.githubusercontent.com/pegacha/kw18-retrowatch/main/tools/swsdump/dump.ps1 | iex
```

It downloads the StickS3 image and `swsdump.py` into `%USERPROFILE%\kw18-dump`,
installs pyserial and esptool, flashes the StickS3, dumps the watch twice and
checks that both dumps match. If flashing fails, hold the StickS3's side
button for 2 s (green LED blinks) and run it again. The sections below do the
same steps by hand.

## Flashing the StickS3

The ready-built image is `swsdump_sticks3.merged.bin`. Flashing it from a
browser needs nothing installed:

1. In Chrome or Edge, open Espressif's web flasher:
   <https://espressif.github.io/esptool-js/>
2. Put the StickS3 in download mode: hold its side button for about two seconds,
   until the green LED blinks. Plug it into the PC.
3. Click **Connect** and pick its port.
4. Add `swsdump_sticks3.merged.bin` at address **0x0** and click **Program**.
5. Press the side button once to restart it.

To build it yourself, use the Arduino IDE (M5Stack board package, board
**M5StickS3**) or arduino-cli with Espressif's core. It needs the M5Unified
library, version 0.3.1 or newer (for the screen):

```powershell
arduino-cli compile --fqbn "esp32:esp32:esp32s3:CDCOnBoot=cdc,USBMode=hwcdc" swsdump_sticks3
```

## Dumping

The PC side is the one file `swsdump.py`, with Python 3 and pyserial. Find the
StickS3's port in Device Manager, under Ports (COM & LPT).

```powershell
pip install pyserial
python swsdump.py COM5 kw18-flash-1.bin
python swsdump.py COM5 kw18-flash-2.bin
```

The StickS3's screen shows what it's doing: Ready, Connecting (with the
number of tries and whether the SWS line reads high or low), Connected,
Dumping, Done, or No reply in red.

It connects, prints the chip ID (5316) and the flash's JEDEC ID, then reads
the flash in 256-byte chunks. A clean chunk is read twice. If any read
differs, the chunk is read until the same data has come back three times. A
full dump takes a few minutes. At the end the watch restarts, unless you pass
`--keep-halted`.

If it sits at "Connecting", press the watch's button a few times: SWS only
answers while the watch is awake.

Both runs must print the same SHA-256. Keep the dumps somewhere private, in at
least two places. They hold the vendor's firmware, so they don't go in this
public repo (`backup/` is git-ignored).

## Talking to it by hand

Any serial terminal works. Send one command per line:

| Command | What it does |
|---|---|
| `connect` | resets the watch, halts its CPU, stops its watchdog |
| `id` | reads the chip ID |
| `flashid` | reads the flash's JEDEC ID |
| `flashstatus` | reads the flash's status register (bits 2-4 protect blocks) |
| `read ADDR LEN` | reads LEN (1-256) bytes at hex address ADDR |
| `erase ADDR` | erases the 4 KB sector at hex address ADDR |
| `write ADDR HEX` | programs 1-256 bytes inside one erased 256-byte page |
| `unit NS` | sets the short pulse length, default 400 ns |
| `speed N` | sets the chip's reply speed register (2-126) |
| `run` | lets the watch's CPU run again |
| `reset` | restarts the watch |
| `version` | prints the firmware version |

## If it doesn't connect

- `ERR no reply from the chip`: check ground and the SWS wire first. While
  connecting, the screen and the PC show whether the SWS line is high or low.
  It should be high: low all the time means the wire is on the wrong pin or
  shorted to ground. Then try a longer pulse (`unit 800`, then `connect`).
- "the StickS3 restarted": the screen and the error give the reason (a crash
  or a watchdog). Send it to whoever maintains this tool.
- It connects, but chunks keep disagreeing: try `speed 16` (slower replies)
  or a different `unit`.

## Credits

The SWS protocol was worked out by pvvx ([TlsrTools](https://github.com/pvvx/TlsrTools),
[TLSRPGM](https://github.com/pvvx/TLSRPGM)). rbaron dumped a TLSR8232 fitness band
with it ([m6-reveng](https://github.com/rbaron/m6-reveng)). David Given's
[telinkdebugger](https://github.com/davidgiven/telinkdebugger) gave the pulse timing.
The [FitPro LT715 project](https://github.com/e-labInnovations/FitPro-LT715-TLSR8232)
gave the flash read sequence for this chip. ngxson's Flipper Zero app
[Telink SWS](https://github.com/ngxson/flipper-telink) gave the reply handling, the
deselect before each flash command and the write-protection check.
