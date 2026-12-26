# RetroWatch firmware

Our own firmware for the KW18 (TLSR8232, 512 KB flash). It runs the watch
and keeps the stock command protocol, so the app works with it as it does
with the stock firmware. The app tells the two apart from the version in the
device-info reply. The stock firmware reports 2806. Our images report
something below 100: the dumper 1, RetroWatch `FIRMWARE_VERSION` from
`version.h`. Features only RetroWatch has are offered only while it runs.

What it does so far (version 32; 31 went on the watch on 2026-12-20; 27
was kept before it, 28 ran on trial; 11,
13, 15 and 17 to 26 ran before it, 22 and 25 kept):

- the display: the 160 × 80 pixels the stock firmware uses, a 10 ms pulse
  on its reset line, then the init tables copied from the stock firmware,
  each with the stock firmware's offset. It starts with the stock firmware's panel
  type 9, the one our KW18 has (pins in `board.h`);
- the clock screen is a **watch face**: the stock face 2 rebuilt as a face
  file (`face.c`, format in `firmware/faces/README.md`), with every element
  live: time, seconds, date, today's steps, the weather icon and temperature
  from the phone, Bluetooth and battery. Its colours (digits and background)
  are set from the app; from 30 the weather icons (Uicons by Flaticon,
  see the main README) are drawn in the digits' colour;
- the clock, set by the app's time sync;
- notifications from the app, shown as pages, with the stock firmware's
  buzz (a longer pattern for calls);
- the vibration motor (PA5), also for "find my watch";
- the battery level (`battery.c`), measured as the stock firmware measures it
  and, from 35, with our own table: 100 % is where a full battery settles,
  and the middle follows a Li-Po's curve instead of a straight line;
- steps, from the accelerometer (an SC7A20 on I2C, `accel.c`) through our
  own step counter (`pedometer.c`), counted from midnight;
- the button (PC7) and the touch key (PC2), and the charger input (PB2,
  high on the charger; up to 31 it was read the other way round, so the bolt
  showed when the watch came off the charger):
  being put on the charger shows a lightning bolt over the whole screen
  for 3 s (from 23);
- the stock command channel, and the maintenance commands our images share
  (`firmware/common/maintenance.h`);
- its own update path (below);
- sleep between Bluetooth events, as the stock firmware does (below);
- from 25 (24 restarted 30 s in, most likely its stack running into its
  variables; see the notes below), what the app schedules (`schedule.c`), with the stock firmware's
  vibration patterns:
  - **alarms**: five, on their days or once, with a label (ASCII only):
    the time and label on screen and ten buzzes, as "find my watch", until
    a press or the touch key;
  - **the move reminder**: in its window, on its days, fewer than 50 steps
    in an hour gives three buzzes and "TIME TO MOVE!" for 6 s; like the
    stock firmware, only while the screen is off;
  - **do not disturb**: in its window a notification neither buzzes nor
    lights the screen; it waits on the message screen. Alarms still ring;
  - **raise to wake** (`raise.c`), in its window: the watch turns about 25
    degrees or more from where it pointed over the last second and is held
    still with its screen up, tilted up to 56 degrees. Lying on a table never
    counts. It shows the face, or a message that has just come. Up to 32 the
    screen had to face sideways first and then lie nearly flat, which didn't
    work on a wrist;
  - **drink-water and breathing reminders**, at the app's times: two
    lines of text for 6 s and three buzzes;
- from 24, the phone from the watch, with the stock packets the app
  already reads:
  - a **music** screen: a 3 s hold plays or pauses (`33 01`, then `33 00`)
    and opens a menu with the next and previous track (`33 03`, `33 02`): a
    press moves, a hold does it;
  - a **find phone** screen: a 3 s hold rings the phone (`06 01 01`), another
    one or leaving the screen stops it (`06 01 00`);
  - on an incoming call, a 3 s hold rejects it (`1F`);
  - the **disconnect alert**, when on in the app: "PHONE LOST" and three
    buzzes once the phone has been gone 10 s, outside do not disturb;
  - the **screen-on time** from the app, 5 to 30 s (`2A 01 seconds`).
- from 29, **heart rate** (`heart.c`, `heart_rate.c`): on the heart-rate
  screen (from 32, a 3 s hold there; up to 31, arriving there) a 30 s measurement (lit while it runs, "KEEP
  STILL"), then shows the result or NO READING; the app's "Measure now"
  (`38 01 seconds`) starts one too and gets `38 01 seconds bpm 0 0 0` every
  few seconds (0 until there is a reading; blood pressure and SpO₂ aren't
  measured). The sensor runs as the stock firmware sets it up, but with its
  calibration's 12-samples-a-second period, its FIFO on and the LED at full
  drive; the rate comes by autocorrelation (the pulse is too weak for single
  beats) over the 30 s, and a pulse that doesn't repeat well enough gives no
  reading. On a resting wrist it read 70-76 where a hand count gave about 81;
  a cheap sensor.
- from 30, what the stock firmware did that was still missing:
  - **saved data**, in flash at `0x78000`-`0x7FFFF`, where the stock
    firmware kept its own settings and logs (it is only a backup now: going
    back means rewriting the whole flash). Three rings of records
    (`records.c`), each record's header written last, so a power cut leaves
    the last good one: the app's **settings**, kept as the newest packet of
    each kind and replayed through the command handler at start-up
    (`settings.c`); the **messages**, the newest 15 readable again
    (`messages.c`); and the **history** (`history.c`), one record a day of
    96 fifteen-minute slots: steps, a sleep state for each minute, the
    heart rate. A restart loses at most the slot under way, and today's
    steps come back once the app sets the clock;
  - the stock **history** commands answered: `03` today's steps, distance,
    kcal and last night's sleep; `0F` the days that hold history; `24` a
    day's slots, as the stock firmware sends them;
  - **distance and calories** (`profile.c`): the stride as 0.415 × the
    height, 0.75 kcal per kg per km (the stock firmware's own sum isn't
    traced well enough to copy);
  - **sleep**, inside the app's sleep window (`09`; 21:00-09:00 until it
    says): each minute awake, restless, light, or deep after 10 still
    minutes, from the steps and a movement count. A watch lying still in
    the window counts as asleep; the thresholds are first guesses;
  - new screens: **activity** (steps, distance, kcal, the goal),
    **sleep**, the **message reader**, a **stopwatch**, **power** (switch
    off, restart); the **step goal** celebrated once a day; **battery low**
    at 10 %, and switched off after a minute at 0 %;
  - **switching off** (`power.c`): Bluetooth off, the panel asleep, the chip
    asleep 2 s at a time (inside the watchdog's 3 s). Nothing restarts, so
    the clock keeps going; a 3 s hold or the charger switches it on again;
  - the app's **camera remote** (`07`): a press takes a photo (`06 02`), a
    hold closes it (`06 03`); **restart** and **clear data** (`0E 01`,
    `0E 02`); the watch's **name** (`2C`), which it advertises (its GATT name
    stays KW18).
- from 31, **faces of any design** (format version 2, `firmware/faces/README.md`):
  pictures in 1-bit, 16-colour or full colour, fonts as glyph strips, and
  elements for numbers, glyphs picked by a value (weekday and month names,
  levels, icons), analog hands, arcs (polar clocks, rings), bars and
  rectangles, from 25 sources (the time in several forms, the date and
  weekday, steps, distance, kcal, the goal, heart rate, sleep, battery,
  weather). `face.c` builds each changed area a row at a time, every element
  painting over the ones before it, in strips 48 pixels wide (the stack has
  no room for more). The app sends a face with `79`-`7B`; it goes into one of
  two 112 KB slots at `0x3C000`-`0x73FFF` (the stock firmware's pictures) and
  takes over only once whole and checked (`face_store.c`); the built-in face
  is the fallback.

- from 33:
  - a **message** stays on the button for 15 s after it came (a call for the
    minute it can be rejected); after that the dark watch goes back to the
    face, and a press shows the time. The messages screen is still there to
    step to;
  - a **rescue** erases its bank first, as an update does, so it no longer
    needs one that is already blank;
  - a new face is tried once before it counts: one the watch doesn't get
    through is skipped after the restart;
  - no sleep is recorded on the charger or switched off;
- from 34:
  - **what a message shows** when it comes is the app's choice (`7E 02`):
    which app sent it, as before; its first three lines, ending in "..." if
    there is more; or the whole text, scrolling a line every 1.5 s with the
    screen lit until its end. A hold opens the reader in all three, or
    rejects a call;
  - once dark, **every screen goes back to the face**, so a press always
    shows the time first. A message for its 15 s, a call, a running stopwatch
    and a phone being rung stay.

From 30 a restart keeps the settings, the weather, the messages and the
history (above); the clock and the slot under way are lost until the app
connects. Up to 29 all of it was in RAM only. From 32 nothing kept in flash
is copied into RAM as well: a message is drawn by reading its text from
flash, and the schedule reads the alarms, reminders and windows from the
settings each time it checks them (the stack is RAM's tightest part).

| File | What |
|---|---|
| `main.c` | start-up and the main loop |
| `screens.c` | what's shown: the face, messages, the info screen, alarms and reminders; the inputs |
| `schedule.c`, `raise.c` | alarms, the move reminder, do not disturb, raise to wake |
| `heart.c`, `heart_rate.c`, `i2c_bus.c` | the heart-rate sensor and its measurements; the rate from its samples; the I2C bus it shares with the accelerometer |
| `face.c` | checks and draws a face file; `face_builtin.c` is the built-in one, generated |
| `lcd.c` | the display: init tables, rectangles, 1-bit and RGB332 pictures, text |
| `commands.c` | the phone's commands |
| `records.c`, `records_flash.c` | records kept in flash, in rings of sectors inside the data area |
| `settings.c`, `history.c`, `profile.c` | the app's settings kept across restarts; the day's slots and sleep; height, weight, goal, distance and kcal |
| `stopwatch.c` | the stopwatch |
| `face_store.c` | the face the app sent, in two flash slots |
| `accel.c`, `pedometer.c`, `activity.c` | the accelerometer, the step counter, the step and movement counts |
| `battery.c` | the battery level |
| `motor.c` | the vibration motor and its patterns |
| `weather.c` | the weather and temperature unit from the phone |
| `power.c` | when the chip may sleep, and what wakes it |
| `messages.c`, `inputs.c`, `wall_clock.c`, `bluetooth.c`, `font.c` | notifications, button and touch, the clock, the Bluetooth side, the text font |

## Sleep

From version 16 the chip sleeps between Bluetooth events when nothing is
going on, as the stock firmware does (traced in the notes, Hardware,
"Power saving"). The SDK suspends it between connection or advertising
events; the button (on low), the touch key (on high) and the charger (on the
next change) wake it, and so does the next accelerometer read (every
400 ms; its FIFO holds 640 ms). Up to version 15 it never slept.

It stays awake:

- **on trial**: an image that wasn't kept when it started never sleeps, so
  installing and keeping work exactly as with version 15;
- **for two minutes after every start**: a restart (the 10 s hold) always
  gives a window that behaves as version 15 did, to connect and start an
  update in;
- **through updates**: from the moment the app asks for one (the gate is
  preparing, then open) until the restart, and in a rescue;
- while the maintenance channel streams flash or a restart is pending, the
  screen is lit, the motor runs, or an input is changing or the button held.

The button is the SWS pin as well: it keeps its SWS function, and only its
GPIO wake bits are set. The info screen shows `SLEEP ON` or `SLEEP OFF`.
`test/test_power.c` checks each of these rules.

## Buttons

| Input | What |
|---|---|
| Button press | on a dark watch, lights the face; then the next screen: face, activity, sleep, heart rate, messages, music, find phone, stopwatch, power, info. In the message reader, the next page; in the power menu, the next choice; on the camera screen, a photo |
| Button held 3 s | the screen's action (`screens.h`): read the messages, play or pause, ring the phone, start/stop/reset the stopwatch, open the power menu, measure the heart rate; in the reader or a menu, leave it or do it. Switched off, it switches the watch on |
| Button held 10 s | go back to the previous firmware, or restart if there's nothing to go back to |
| Touch | as a 3 s hold (the KW18's touch key reads nothing, though: see the notes) |
| Any input during "find my watch" | stops it (screen and motor) |

## Installing, keeping, going back

The first RetroWatch goes in through the stock firmware's own update, from
the app's firmware screen, which downloads it from `firmware/images`. The stock update writes the new image into the
second bank (`0x20000`), marks it valid and zeroes the stock image's boot
flag. The boot ROM then starts it.

1. **On trial.** At start-up, before anything else, RetroWatch runs the
   restore the dumper uses (`common/restore.c`). It makes the previous
   firmware bootable again and zeroes its own flag. RetroWatch runs, but any
   restart goes back to the previous firmware.
2. **Kept.** From the app, *Keep RetroWatch* (opcode `6B`) makes it the
   firmware that starts after every restart. The previous firmware stays in
   its bank with its first sector saved, so it can come back.
3. **Going back.** *Go back* in the app (opcode `6C`), or the button held
   10 s, puts the saved first sector back and restarts into the previous
   firmware.

Keep it only once it has stayed connected for a while: if a kept image's
Bluetooth breaks, the button is the only way back.

## Updates

A kept RetroWatch takes its own updates, into the other bank. There is no
spare flash for a staging area: the two banks (`0x00000` and `0x20000`, up
to `0x1C000` bytes each) and the stock firmware's graphics and data fill the
rest. So the update replaces the previous firmware.

From 18, nothing that writes flash starts below 20% battery: keep, go back
and the update preparation answer error 20, the 10 s hold only restarts,
and the app doesn't send. The SDK's `flash.c` warns that writes at a low
supply voltage can corrupt the flash. An update already running isn't cut
short.

1. The app sends `6D` (prepare). RetroWatch forgets its saved copy of the
   previous firmware and zeroes that bank's flag. RetroWatch's own flag
   stays valid throughout.
2. It erases the other bank, one sector every 150 ms. An erase holds the
   flash, and with it the Bluetooth interrupts, for tens of milliseconds;
   spacing them out keeps the link well inside its supervision timeout. The
   app repeats `6D` and shows the progress until the reply says the gate is
   open (about 5 s).
3. The app sends the packed image over the Telink update service, exactly
   as for the stock firmware. The SDK writes it with the first page's flag
   byte blank, checks the CRC, then sets the new flag and zeroes the old
   image's marker, and restarts.
4. The new image starts **on trial**, as in step 1 above: a restart goes
   back to the RetroWatch that sent it, until it's kept.

If the transfer stops or fails its check, the SDK erases what it wrote and
restarts. The old RetroWatch is still valid and starts again.

### The update screen

From RetroWatch 17 (built as 16, never sent), an update takes over the watch. From the first `6D`,
or the first update packet if the app skips it, the watch shows only the
update screen, lit and awake until it restarts:

- **PREPARING n%** while it erases the other bank;
- **RECEIVING n%** with a bar, counted from the packets that arrived and
  the image size in packet 1;
- **WAITING FOR THE PHONE** when no packet has come for 3 s;
- **DONE, RESTARTING** or **FAILED: …** with the SDK's reason (packet lost,
  bad data, flash write, incomplete, timed out, image check).

The SDK restarts the watch as soon as its result callback returns, so the
result is drawn in that callback and held for 2 s, as the SDK's samples do.
The face, presses, notifications and "find my watch" all wait. Holding the
button 10 s still restarts it: the half-written bank isn't valid, so the
RetroWatch that was running starts again. `common/update_progress.c` reads
the packets after the SDK has handled them and never changes them.

To go back to the stock firmware after it was replaced, send
`firmware/stock/kw18-stock-2806-update.bin` the same way. It lands in the
other bank and starts from there; RetroWatch then stays in its bank, retired.

## Why it's safe

The boot ROM starts bank 0 if byte 8 is `0x4B`, else the second bank. Every
step keeps one rule: **before a write that could leave an image
half-finished, another complete image is the one the ROM would start.**

| Step | Order | A power cut leaves |
|---|---|---|
| Keep | copy own first sector to the backup area's third sector, rewrite the first sector from it with the flag valid, zero the previous image's flag, write the "kept" mark | the previous image starting (its flag is valid until the rewrite is done), or this image unkept: the restore runs again |
| Go back | rewrite the previous image's first sector from the saved copy, flag last; then, from bank 0, zero own flag | this image starting, still kept |
| Update | zero the other bank's flag, erase it, write the image with its flag blank, set its flag, zero this image's marker | this image starting; or, between the last two writes, the new image starting with the old one still valid: the restore treats the old one as the previous image |

More details:

- **Rewriting its own first sector.** The CPU never runs code from there:
  the start-up code copies the vectors and RAM code to RAM, and register
  `0x60C` makes the CPU fetch that range from RAM. `check_image.py` checks
  that the RAM code covers the whole first sector. Interrupts stay off while
  the sector is blank.
- **Two RetroWatch versions.** They carry the same signature, so the
  restore finds its own bank from the boot register first, then checks the
  signature there.
- **Saved copies.** A saved copy of a first sector is only put back into
  the image it came from. Its header records the CRC of that image's second
  sector, which nothing writes, and a copy that no longer matches is
  ignored.
- **Erases.** Erases go only to the sectors each step unlocks, and to the
  other bank once it's released, never past `0x1C000` into it. The stock
  firmware's data at `0x1C000–0x1FFFF` and the graphics from `0x3C000` are
  never touched.

### Tests

`make test` (in `firmware/common` or here) runs `test/test_update_path.c`
next to the dumper's restore test. It runs the real `restore.c` against
simulated flash and the ROM model through a whole history:

- install from stock;
- keep in the second bank;
- go back to stock;
- update into bank 0;
- keep in bank 0;
- go back;
- update into the second bank;
- keep;
- send the stock firmware back.

Each phase has the power cut at every flash operation, then again at every
operation of the next start-up. After every operation the ROM must start a
complete image. The watch must then settle on one the phase allows, and
nothing outside the two banks may change. All images in the test share one
signature and layout, the worst case. A deliberately wrong keep order (zero
the previous image first) fails at once.

On the KW18's own flash (the original in `firmware/stock`, its private data blanked), from
`firmware/common`:

- `make test-kw18`: the install `swsflash.py` writes, with the catalog's
  RetroWatch, then a next version of the same layout;
- `make test-kw18-next`: the update the watch takes next, RetroWatch 15 as
  it was installed sending the catalog's RetroWatch into bank 0, with each
  image's own layout.

- `make test-kw18-rescue WATCH_FLASH=… STUCK_IMAGE=…`: a watch stuck in
  rescue mode, from a copy of its flash read over Bluetooth. The model must
  first see what the watch reports; then the catalog's RetroWatch is sent
  as from 33 on, into a bank erased first, and kept in its first start.

All run every phase with every single power cut, and with double power cuts
where the phase is short enough.

`test/test_update_progress.c` feeds the update screen's progress the
packets of the real image: the start command, the size from packet 1,
resends, a sender that skips the start, results.

`test/test_power.c` runs `power.c` against stand-ins for the SDK and the
other modules: awake on trial, in the first two minutes, through an update
or a rescue and for every other reason, asleep otherwise, and the wake pins
and timer it sets.

`test/test_watch.c` runs the whole watch: the real main loop, screens,
commands, schedule, history, faces and update gate, with only the hardware,
the Bluetooth stack and `restore.c` simulated. It presses the button, sends
packets and reads the screen. `test/flash_sim.c` is the flash under the
tests of saved data: it only clears bits, refuses writes over a page's end,
and can lose power or fail at any write.

`make check` adds the update path's functions to the list of code allowed to
write flash, each with the callers allowed to start it.

### Risks that remain

- **RAM.** The SRAM is 16 KB; about 1.3 KB is left for the stack (the
  `.bss` ends at `0x80BAA0`). Keep big buffers off the stack.
- **The sensors.** The accelerometer and the battery reading follow the
  stock firmware's set-up, but haven't run under this firmware. A missing or
  silent accelerometer only stops the step count: every I2C wait gives up
  after 2 ms.
- **The start-up search from bank 0.** Run from bank 0, the restore looks
  for the previous image in every 64 KB bank: one whose `KNLT` marker has
  been cleared (zeros pass, as the stock update clears all four bytes) and
  whose size fits in the flash. Up to version 14 the size test added the
  size to the bank's address in 32 bits, so data starting with zeros and a
  size word of `FFFFFF00` wrapped round and passed. On the KW18, 0x30000
  and 0x50000 look like that: RetroWatch 13, the first of ours to run from
  bank 0, found three "previous images" and stopped in its rescue mode
  (error 6), where an update can't land (2026-12-17). Version 15 compares
  the size with the room left in the flash. Version 16 grew past 64 KB and
  its backup area landed at 0x10000 into the image: run from bank 0, it saw
  the copy of the previous image's first sector there as a second previous
  image, the same error 6. `make test-kw18-next` caught it before release,
  by sending 16 from 15 on the KW18's own flash. The search now skips every
  bank inside this image or inside an image it already found, and
  `make test` also runs the update path with 16's layout.
- **The display's ribbon cable.** On 2026-12-17 the backlight came on over
  a blank panel on 15, 17 and 18 alike, while Bluetooth, commands and the
  motor worked. Reseating the display's ribbon cable brought the picture
  back. A blank panel with a working backlight is a connection fault first.
  18 drove PB3 high as a guess (the stock firmware sets PB3 from a stored
  setting before each display set-up, `0xEEF4`); 19 leaves it alone again,
  as every RetroWatch whose display worked did.
  On 2026-12-18 the panel went blank again without the watch being moved:
  under 19 on trial, and under 17 after the restart back to it. 20 reads the
  panel the way the stock firmware reads its ID (command `71`), to tell a
  panel that doesn't answer (the connection) from one that answers but shows
  nothing (its set-up). It answers: ID `33 30 25 80` (type 9), status
  `D0 53 04 00`: set up as sent (landscape, 16-bit colour), awake, display
  on, and still blank; setting it up again changed nothing. On 21, 10 ms
  low on the reset line (PA0) before the set-up brought the picture back:
  the panel can get stuck where only its reset line or a power cut clears
  it, and neither a restart nor the software reset reaches that. **From 22
  every set-up starts with that pulse**, which the stock firmware never
  gives.
- **Writes must take their data from RAM.** The SDK's flash driver reads
  the data while the flash is busy taking the write command, so data that
  sits in flash comes back as garbage in mid-command (its `flash.c` says
  so). Up to 16, keep and the update preparation wrote three constants
  straight from flash. On the KW18 that zeroed RetroWatch 15's kept mark and
  25 bytes over its backup header, so after the next restart 15 came up in
  rescue mode, error 10 (2026-12-17). The other writes came from RAM. From
  17, `program_and_verify()` copies every write into a RAM buffer first, and
  the host tests fail any write that doesn't come from that buffer.
- **Rescue mode can take an update only into a blank bank.** With
  the banks unknown, the SDK writes to its own default (the other bank)
  without erasing it. Its receiver forces byte 8 of the first packet to
  `FF`, writes, reads back and compares: over a cleared flag (`00`) the
  first packet always fails, before anything was written, so nothing is
  ever erased and the watch restarts. Keep, go back and the update
  preparation all need the image on trial or kept. So an image stuck this
  way can't change its flash over Bluetooth at all: RetroWatch 13 on the
  KW18 got into exactly that state. From 33 the rescue has the update gate
  erase that bank first. Up to 32, when that bank is
  already blank (an update preparation erased it), the rescue works: the
  SDK writes it packet by packet and, if a packet fails, erases what it
  wrote and restarts, blank again. The app sends a rescue only after the
  watch's own CRCs show every sector of that bank erased. RetroWatch 15 on
  the KW18 was put right that way (2026-12-17). Otherwise the only way out for
  such a watch is opening it and writing over SWS (`tools/swsdump/README.md`,
  "Putting RetroWatch back on"), which brought the KW18 back to RetroWatch 15
  on 2026-12-17. That is an emergency recovery, never a plan.
- **A half-finished erase.** As with the dumper, a cell caught halfway
  through an erase could in theory read `0x4B`. The keep's rewrite of its
  own first sector and the go-back rewrite are the two short erases where
  that matters.
- **A kept image that breaks.** If a kept RetroWatch crashes before its
  start-up code, or its Bluetooth and button both fail, nothing gets the
  watch out: there is no working SWS route. That's why an image starts on
  trial and is kept only from the app, which shows the link works.

## Commands

The stock opcodes RetroWatch answers: `01` time sync, `02` user info (height,
weight, step goal; byte 16, °C or °F), `03` activity (the time, today's steps,
distance and kcal, last night's sleep), `04` find the watch, `07` camera
screen, `09` sleep window, `0C` device info, `0E` restart or clear data, `0F`
data days, `12` notification, `15` hour format, `1D` weather (the "now"
packet: temperature and icon), `24` day history (`A4 FF` for a day with
nothing), `2C` name; from 24 `08` move reminder, `0D` alarm, `1B` raise to
wake, `1C` alarm label, `21` do not disturb, `05` disconnect alert, `27` water
reminders, `2A` screen-on time, `31` breathing reminders (no reply to any of
them, as on the stock firmware). It sends `06 01` (find phone), `06 02` and
`06 03` (camera shutter, camera closed), `1F` (reject call) and `33` (music
keys) to the phone. Other stock
commands are ignored. Like the stock firmware it sends `0B percent
charging` on its own: once the phone has switched on the reply channel's
notifications after connecting, and whenever either changes. The standard
battery level (service `0x180F`, `0x2A19`) can be read as on the stock
firmware.

Maintenance (shared with the dumper; layouts in `firmware/dumper/README.md`):
`60` status, `61` read flash, `62` CRC, `63` restart, `64` pin report
(registers only: for each port, input level, input enable, output enable
with 1 = off, output latch, plain-GPIO bits; from 18), `69` chip IDs. Then
RetroWatch's own:

| Op | Command | Reply |
|---|---|---|
| `6B` | keep | `6B error` (0 = kept) |
| `6C` | go back | `6C error`, then a restart 0.3 s later |
| `6D` | prepare an update | `6D error gate erased total`: gate 0 closed, 1 open, 2 erasing, 3 failed |
| `70` | face colours: `70 n (slot r g b) × n`, up to 4; slot 0 is the background, 1 the main colour | `70 n`; `F0 1` for a bad packet, `F0 2` for a slot the face hasn't got (then nothing changes) |
| `71` | display (from 20): `71 00` reads the panel; `71 01` also runs the display's whole set-up again (from 22 with the reset pulse) and redraws, once the reply is sent | `71` then 15 bytes: the panel ID (command `04`, 4 bytes) read at start-up, the ID now, the display status (`09`, 5 bytes), the power mode (`0A`, 2 bytes). All `FF` or all `00` means nothing answered |
| `72` | motion (from 25): the accelerometer's latest sample, and the stack's margin | `72 x y z unused`: x, y, z signed 16-bit little-endian in milli-g; then the bytes of stack never touched since start-up, 16-bit (`stack_check.c`) |
| `73` | a test for the touch key (from 26): `73 pin level` drives PB3 (`03`) or PB5 (`05`), the two lines the stock firmware drives high while awake and low for sleep, low (`00`) or high (`01`), or lets it float again (`02`), as RetroWatch leaves them | `73 pin level`; `F3 01` for any other pin or level |
| `74` | a test for the touch key (from 27): `74 pull` sets PC2's pull resistor, `00` none (as RetroWatch leaves it), `01` up 1 MΩ, `02` up 10 kΩ, `03` down 100 kΩ (the stock firmware's, set before it sleeps). With a pull-up, a pin nothing drives reads high | `74 pull`; `F4 01` for anything else |
| `75` | the heart-rate sensor (from 28), a test: `75 reg value` writes one of its registers | `75 reg value`; `F5 01` if it didn't answer |
| `76` | the heart-rate sensor, a test: `76 reg count` reads 1 to 16 registers from `reg` on | `76 reg count` then the bytes; `F6 01` |
| `77` | the heart-rate sensor, a test: `77 01` starts it the stock way (`heart.c`) and streams its raw samples; `77 00` stops it | `77 present running`; then, while on, `78 n` and n samples of 3 bytes (high, low, the sensor's tag), n up to 6 |
| `79` | a face (from 31): `79 size(4)` starts a transfer into the slot not in use; send it again for the progress | `79 error erased needed`: sectors erased so far and needed (one every 150 ms); bytes may follow once they're equal. Errors: 1 size, 2 battery below 20 %, 3 flash |
| `7A` | `7A offset(3)` then up to 16 bytes of the face, in order (the last packet padded) | nothing while they fit; else `FA error next(3)`, once, with where the watch is (4: out of order) |
| `7B` | the face is all there: check it and draw it | `7B 00`; or 5 for missing bytes, 6 + the face's error (`face.h`) for a face that doesn't check out |
| `7C` | which face is drawn | `7C 01` for one the app sent, `7C 00` for the built-in one |
| `7D` | back to the built-in face; the stored ones are marked unusable | `7D error`: 0, or 3 if the flash didn't take it |
| `7E` | the screens a press steps through (from 32): `7E 01 mask(2)`, bit n for screen n from the face (0) to info (9): activity 1, sleep 2, heart rate 3, messages 4, music 5, find phone 6, stopwatch 7, power 8. The face is always on. From 34, `7E 02 style`: what a message shows, 0 the app, 1 its text cut short, 2 its text scrolling. Both kept with the settings. `7E 00` asks | `7E mask(2) style` |

## Building

As for the dumper: the Telink TLSR8232 SDK and the TC32 toolchain, neither
of which is in this repository.

```
make TC32_HOME=… SDK=…      # _build/retrowatch.bin
make check TC32_HOME=… SDK=…
make -j6 test    # every host test, side by side
python3 ../common/pack.py _build/retrowatch.bin retrowatch-update.bin
```

The app fills in the identity block (the watch's address and device info)
when it sends the packed image. The published build is in `firmware/images`, where the
app downloads it from; see the README there.
