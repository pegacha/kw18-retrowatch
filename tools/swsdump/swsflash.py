"""Put RetroWatch on a KW18 over SWS, through an M5StickS3 running swsdump_sticks3.

Usage:
    python swsflash.py COM5 ORIGINAL_DUMP --image kw18-retrowatch-33.bin --catalog catalog.txt
    python swsflash.py --plan ORIGINAL_DUMP --image kw18-retrowatch-33.bin --catalog catalog.txt target.bin

It writes the flash the watch would have if the stock firmware had just
installed RetroWatch through its own update: the original flash from
ORIGINAL_DUMP (firmware/stock/kw18-stock-2806.bin: the watch's flash before any
of our firmware ran, its private data blanked), with RetroWatch in the second
bank (0x20000) and the stock image's "KNLT" marker zeroed. The watch's own
Bluetooth address and calibration stay as they are on it. That is where every RetroWatch install has started from, and
the update-path tests too. RetroWatch then starts on trial: it makes the stock
firmware bootable again, so a restart brings stock back until the app keeps
RetroWatch.

Before writing, it saves what the watch holds now. It then writes only the
4 KB sectors that differ, each one erased, programmed and read back, and
reads the whole flash again at the end. If anything stops it, leave the
wires on and run it again: it carries on with the sectors still different.

--plan writes the target flash to a file instead, for the host test
(firmware/common/test, make test-kw18).
"""

import argparse
import hashlib
import pathlib
import sys
import time

from swsdump import Programmer, ProgrammerError, dump, flash_size_from_jedec, open_port, read_chunk

FLASH_SIZE = 0x80000
SECTOR_SIZE = 0x1000
PAGE_SIZE = 0x100
SECOND_BANK = 0x20000
BANK_ROOM = 0x1C000         # an image's bank, up to the stock graphics at 0x3C000
FLAG_OFFSET = 8             # "KNLT": the boot flag is the K
SIZE_OFFSET = 0x18
VALID_FLAG = 0x4B
CHIP_ID = 0x5316            # TLSR8232
RETROWATCH_SIGNATURE = b"KW18-retro-"
OUR_SIGNATURE = b"KW18-"
SECTOR_ATTEMPTS = 3
STATUS_PROTECT = 0x1C       # BP0-BP2, as restore.c checks: with these clear nothing is protected

# firmware/stock/kw18-stock-2806.bin: the KW18's flash as read on 2026-12-16 with
# the stock firmware 2806 on it, its private data blanked.
KNOWN_ORIGINAL_SHA256 = "1f1ea55aab628477e535ceae109563c18bfe2d733f6f52129cdccf70cbfa4f19"

# Each watch's own Bluetooth address and crystal calibration, which the original doesn't have.
OWN_SECTORS = (0x76000, 0x77000)


class PlanError(Exception):
    pass


def read_word(data, offset):
    return int.from_bytes(data[offset:offset + 4], "little")


def check_original(dump_bytes, allow_other_dump):
    """The original flash: 512 KB, the stock firmware valid in bank 0, nothing of ours there."""
    if len(dump_bytes) != FLASH_SIZE:
        raise PlanError(f"the dump is {len(dump_bytes)} bytes, not 512 KB")
    sha = hashlib.sha256(dump_bytes).hexdigest()
    if sha != KNOWN_ORIGINAL_SHA256 and not allow_other_dump:
        raise PlanError(f"the dump's SHA-256 is {sha}, not the KW18's original dump "
                        f"({KNOWN_ORIGINAL_SHA256}); use --allow-other-dump for another watch")
    if dump_bytes[FLAG_OFFSET:FLAG_OFFSET + 4] != b"KNLT":
        raise PlanError("the dump's bank 0 doesn't hold a bootable image (no KNLT at offset 8)")
    stock_size = read_word(dump_bytes, SIZE_OFFSET)
    if not 2 * SECTOR_SIZE <= stock_size <= BANK_ROOM:
        raise PlanError(f"the dump's bank 0 image size {stock_size:#x} looks wrong")
    if OUR_SIGNATURE in dump_bytes[:stock_size]:
        raise PlanError("the dump's bank 0 holds one of our images, not the stock firmware")


def check_image(image, catalog_text, image_name):
    """The RetroWatch image: listed in the catalog with this size and SHA-256, and well formed."""
    sha = hashlib.sha256(image).hexdigest()
    listed = False
    for line in catalog_text.splitlines():
        parts = line.split()
        if len(parts) == 5 and parts[0] == "retrowatch" and parts[4].endswith("/" + image_name):
            listed = True
            if int(parts[2]) != len(image) or parts[3].lower() != sha:
                raise PlanError(f"{image_name} doesn't match its catalog line (size or SHA-256)")
    if not listed:
        raise PlanError(f"{image_name} isn't a RetroWatch image in the catalog")
    if image[FLAG_OFFSET:FLAG_OFFSET + 4] != b"KNLT" or read_word(image, SIZE_OFFSET) != len(image):
        raise PlanError(f"{image_name} doesn't have a Telink header with its own size")
    if len(image) > BANK_ROOM:
        raise PlanError(f"{image_name} doesn't fit a bank")
    if RETROWATCH_SIGNATURE not in image:
        raise PlanError(f"{image_name} isn't RetroWatch (no signature)")


def plan_target(original, image):
    """The original flash with RetroWatch installed as the stock update would leave it."""
    target = bytearray(original)
    end = SECOND_BANK + len(image)
    last_sector_end = (end + SECTOR_SIZE - 1) // SECTOR_SIZE * SECTOR_SIZE
    target[SECOND_BANK:last_sector_end] = b"\xff" * (last_sector_end - SECOND_BANK)
    target[SECOND_BANK:end] = image
    target[SECOND_BANK + FLAG_OFFSET] = VALID_FLAG
    target[FLAG_OFFSET:FLAG_OFFSET + 4] = b"\x00\x00\x00\x00"  # the stock update zeroes the old marker
    return bytes(target)


def keep_own_sectors(target, current):
    """The target with the watch's own address and calibration, as it holds them now."""
    kept = bytearray(target)
    for address in OWN_SECTORS:
        kept[address:address + SECTOR_SIZE] = current[address:address + SECTOR_SIZE]
    return bytes(kept)


def differing_sectors(flash, target, first, last):
    return [address for address in range(first, last, SECTOR_SIZE)
            if flash[address:address + SECTOR_SIZE] != target[address:address + SECTOR_SIZE]]


def count_sectors(current, target):
    return len(differing_sectors(current, target, 0, FLASH_SIZE))


class FlashWriter:
    """Writes the target in an order that keeps a complete image bootable at every step:

    1. RetroWatch into the second bank, its boot flag left blank (the image there now
       has a zeroed flag, so nothing boots from it meanwhile);
    2. the second bank's boot flag: from here both banks are bootable, and the boot
       ROM still picks bank 0;
    3. bank 0's marker zeroed, as the stock update does: the ROM now starts RetroWatch;
    4. bank 0's sectors, its first one (the marker stays zero or blank) last;
    5. the rest of the flash.

    A flag or a marker changes by programming bits to zero, without an erase. Every
    write is read back; `flash` is what the watch holds, as far as was read.
    """

    def __init__(self, programmer, current, target):
        self.programmer = programmer
        self.flash = bytearray(current)
        self.target = target
        self.written = 0
        self.total = count_sectors(current, target)

    def write(self):
        target = self.target
        for address in differing_sectors(self.flash, target, SECOND_BANK + SECTOR_SIZE,
                                         SECOND_BANK + BANK_ROOM):
            self.write_sector(address, target[address:address + SECTOR_SIZE])

        first = bytearray(target[SECOND_BANK:SECOND_BANK + SECTOR_SIZE])
        if self.flash[SECOND_BANK:SECOND_BANK + SECTOR_SIZE] != first:
            first[FLAG_OFFSET] = 0xFF
            if self.flash[SECOND_BANK:SECOND_BANK + SECTOR_SIZE] != first:
                self.write_sector(SECOND_BANK, bytes(first))
            self.program_bytes(SECOND_BANK + FLAG_OFFSET, bytes([VALID_FLAG]))

        zeros = b"\x00" * 4
        if self.flash[FLAG_OFFSET:FLAG_OFFSET + 4] != zeros and self.flash[FLAG_OFFSET] != 0xFF:
            self.program_bytes(FLAG_OFFSET, zeros)

        for address in differing_sectors(self.flash, target, SECTOR_SIZE, BANK_ROOM):
            self.write_sector(address, target[address:address + SECTOR_SIZE])
        if self.flash[:SECTOR_SIZE] != target[:SECTOR_SIZE]:
            self.write_sector(0, target[:SECTOR_SIZE])

        for address in differing_sectors(self.flash, target, 0, FLASH_SIZE):
            self.write_sector(address, target[address:address + SECTOR_SIZE])

    def write_sector(self, address, wanted):
        """Erases one sector, programs its non-blank pages and reads it back until it matches."""
        self.written += 1
        print(f"\r  sector {address:06X}  ({self.written} of about {self.total})  ",
              end="", flush=True)
        for attempt in range(1, SECTOR_ATTEMPTS + 1):
            try:
                self.programmer.erase_sector(address)
                for offset in range(0, SECTOR_SIZE, PAGE_SIZE):
                    page = wanted[offset:offset + PAGE_SIZE]
                    if page != b"\xff" * PAGE_SIZE:
                        self.programmer.program(address + offset, page)
                written = self.read(address, SECTOR_SIZE)
            except ProgrammerError as error:
                print(f"\n  {address:06X}: {error} (try {attempt})")
                continue
            if written == wanted:
                return
            print(f"\n  {address:06X}: read back different (try {attempt})")
        raise ProgrammerError(f"sector {address:06X} wouldn't take its data after "
                              f"{SECTOR_ATTEMPTS} tries")

    def program_bytes(self, address, data):
        """Programs a few bytes that only need bits cleared, and reads them back."""
        for attempt in range(1, SECTOR_ATTEMPTS + 1):
            try:
                self.programmer.program(address, data)
                written = self.read(address, len(data))
            except ProgrammerError as error:
                print(f"\n  {address:06X}: {error} (try {attempt})")
                continue
            if written == data:
                return
            print(f"\n  {address:06X}: read back {written.hex()} (try {attempt})")
        raise ProgrammerError(f"{address:06X} wouldn't take {data.hex()} after {SECTOR_ATTEMPTS} tries")

    def read(self, address, length):
        data = b"".join(read_chunk(self.programmer, part, min(PAGE_SIZE, address + length - part))
                        for part in range(address, address + length, PAGE_SIZE))
        self.flash[address:address + length] = data
        return data


def parse_args():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("port_or_dump", help="the StickS3's port (or, with --plan, the original dump)")
    parser.add_argument("dump_or_output", nargs="?",
                        help="the original dump (or, with --plan, the output file)")
    parser.add_argument("--image", help="the RetroWatch image (firmware/images)")
    parser.add_argument("--catalog", help="firmware/images/catalog.txt")
    parser.add_argument("--plan", action="store_true", help="only write the target flash to a file")
    parser.add_argument("--check-stick", action="store_true",
                        help="only check that the StickS3 runs the right firmware")
    parser.add_argument("--allow-other-dump", action="store_true",
                        help="accept a dump that isn't the KW18's known original")
    parser.add_argument("--yes", action="store_true", help="don't ask before writing")
    parser.add_argument("--resume", metavar="BACKUP",
                        help="start from the backup an earlier run saved, instead of reading "
                             "the whole flash first")
    args = parser.parse_args()
    if not args.check_stick and (args.dump_or_output is None or args.image is None
                                 or args.catalog is None):
        parser.error("give the port, the original dump, --image and --catalog")
    return args


def load_plan(args, dump_path):
    original = pathlib.Path(dump_path).read_bytes()
    image_path = pathlib.Path(args.image)
    image = image_path.read_bytes()
    check_original(original, args.allow_other_dump)
    check_image(image, pathlib.Path(args.catalog).read_text(encoding="utf-8"), image_path.name)
    return plan_target(original, image)


def connect(programmer):
    programmer.wait_until_ready()
    # RetroWatch never sleeps, and the button shares the SWS pin: pressing it would pull
    # the line low in the middle of a transfer.
    print("Connecting. Don't press the watch's button: it shares the SWS pin...")
    chip_id = programmer.connect()
    if chip_id != CHIP_ID:
        raise ProgrammerError(f"chip ID {chip_id:04X}, expected {CHIP_ID:04X}")
    jedec = programmer.flash_id()
    if flash_size_from_jedec(jedec) != FLASH_SIZE:
        raise ProgrammerError(f"flash JEDEC ID {jedec.hex().upper()} isn't a 512 KB flash")
    status = programmer.flash_status()
    print(f"Chip {chip_id:04X}, flash {jedec.hex().upper()} (512 KB), status {status:02X}")
    if status & STATUS_PROTECT:
        # Writing the status register isn't something this tool does: a wrong value
        # there can lock the flash for good.
        raise ProgrammerError(f"the flash is write-protected (status {status:02X}); "
                              "nothing was written")


def resume_from_backup(programmer, backup_path):
    """Returns the flash as an earlier run saved it, if the watch still matches it.

    Only this tool may have written the flash since. Sectors it rewrote are written
    again, which is harmless; the two first sectors are read again, because the boot
    flag and marker in them are programmed without an erase. Returns None when they
    no longer match, so the caller reads everything.
    """
    saved = pathlib.Path(backup_path).read_bytes()
    if len(saved) != FLASH_SIZE:
        print(f"\n{backup_path} isn't 512 KB, so it can't be used.")
        return None
    print(f"\n== Starting from {backup_path}, checking the two first sectors")
    for address in (0, SECOND_BANK):
        if dump(programmer, address, SECTOR_SIZE) != saved[address:address + SECTOR_SIZE]:
            print(f"  sector {address:06X} changed since then.")
            return None
    return saved


def install(programmer, target, backup_path, ask=True, resume_path=None):
    """Saves the flash to backup_path, writes the target and checks the whole flash.

    With resume_path, starts from a backup an earlier run saved instead of reading
    the whole flash first.
    """
    current = None
    if resume_path:
        current = resume_from_backup(programmer, resume_path)
    if current is None:
        print("\n== Saving what the watch holds now")
        current = dump(programmer, 0, FLASH_SIZE)
        pathlib.Path(backup_path).write_bytes(current)
        print(f"Saved {backup_path} (SHA-256 {hashlib.sha256(current).hexdigest()})")

    target = keep_own_sectors(target, current)
    sectors = count_sectors(current, target)
    if sectors == 0:
        print("\nThe flash already matches: nothing to write.")
    else:
        print(f"\n== {sectors} sectors to write (4 KB each)")
        if ask:
            input("Press Enter to write them, or Ctrl+C to stop without writing. ")
        began = time.monotonic()
        FlashWriter(programmer, current, target).write()
        print(f"\n  done in {int(time.monotonic() - began)} s")

    print("\n== Reading the whole flash back")
    final = dump(programmer, 0, FLASH_SIZE)
    if final != target:
        wrong = differing_sectors(final, target, 0, FLASH_SIZE)
        raise ProgrammerError(f"{len(wrong)} sectors still differ "
                              f"({', '.join(f'{address:06X}' for address in wrong[:8])})")
    print("The flash matches the target exactly.")


def main():
    args = parse_args()
    if args.check_stick:
        with open_port(args.port_or_dump) as port:
            try:
                Programmer(port).wait_until_ready(attempts=3)
            except ProgrammerError as error:
                sys.exit(f"StickS3: {error}")
        print("The StickS3 runs the right firmware.")
        return

    try:
        if args.plan:
            target = load_plan(args, args.port_or_dump)
            pathlib.Path(args.dump_or_output).write_bytes(target)
            print(f"Target flash written to {args.dump_or_output}")
            return
        target = load_plan(args, args.dump_or_output)
    except (OSError, PlanError) as error:
        sys.exit(f"Error: {error}")

    backup_path = f"kw18-flash-before-sws-{time.strftime('%Y%m%d-%H%M%S')}.bin"
    with open_port(args.port_or_dump) as port:
        programmer = Programmer(port)
        try:
            connect(programmer)
            install(programmer, target, backup_path, ask=not args.yes, resume_path=args.resume)
            programmer.reset_watch()
        except ProgrammerError as error:
            sys.exit(f"\nError: {error}\nThe watch is left halted. Leave the wires on and run "
                     "this again: it carries on from where it stopped.")
        except KeyboardInterrupt:
            sys.exit("\nStopped. Run this again to carry on.")

    print("\nDone: the watch restarted into RetroWatch, on trial. Open the app, let it "
          "connect, and keep RetroWatch on the firmware screen.")


if __name__ == "__main__":
    main()
