"""Offline test of swsflash.py's writing, against a simulated StickS3 and watch flash.

Run: python test_swsflash.py

The flash is made up, laid out like the KW18's now: RetroWatch 13 in bank 0, an
older RetroWatch with a zeroed marker in the second bank, and zero-filled data
at 0x30000. The test checks that:
- after every single erase and program, the boot ROM would start a complete image;
- a run stopped at any erase or program (the StickS3 unplugged, the watch's
  battery running out) finishes the job when run again;
- reads that sometimes come back wrong are outvoted, and the result is exact;
- the watch keeps its own Bluetooth address, which the original doesn't have.
"""

import concurrent.futures
import contextlib
import io
import os
import random
import sys
import tempfile

import swsflash
from swsdump import FIRMWARE_VERSION, Programmer, ProgrammerError

FLASH_SIZE = swsflash.FLASH_SIZE
BANK_B = swsflash.SECOND_BANK
SECTOR = swsflash.SECTOR_SIZE


class Stopped(Exception):
    """The run was cut off: the StickS3 was unplugged, or the watch lost power."""


def make_image(rng, size, marker=b"KNLT"):
    image = bytearray(rng.randbytes(size))
    image[0:8] = bytes.fromhex("0e80000000005d02")
    image[8:12] = marker
    image[0x18:0x1C] = size.to_bytes(4, "little")
    return image


class Images:
    def __init__(self, rng):
        self.stock = make_image(rng, 0x1B9E4)
        self.rw13 = make_image(rng, 0x125C4)
        self.rw11 = make_image(rng, 0x125C4)
        self.rw15 = make_image(rng, 0x125C4)
        self.rw15[0x12008:0x12008 + 11] = swsflash.RETROWATCH_SIGNATURE

    def original(self, rng):
        flash = bytearray(b"\xff" * FLASH_SIZE)
        flash[0:len(self.stock)] = self.stock
        old = make_image(rng, 0xC914, b"\x00NLT")
        flash[BANK_B:BANK_B + len(old)] = old
        flash[0x40000:0x40019] = bytes(0x19)
        flash[0x60000:0x61000] = rng.randbytes(SECTOR)
        flash[0x70000:0x72000] = rng.randbytes(2 * SECTOR)
        return flash

    def now(self, original):
        """The KW18 today: RetroWatch 13 in bank 0, RetroWatch 11 zeroed in the second."""
        flash = bytearray(original)
        flash[0:0x1C000] = b"\xff" * 0x1C000
        flash[0:len(self.rw13)] = self.rw13
        flash[BANK_B:BANK_B + 0x13000] = b"\xff" * 0x13000
        flash[BANK_B:BANK_B + len(self.rw11)] = self.rw11
        flash[BANK_B + 8:BANK_B + 12] = bytes(4)
        flash[0x30000:0x30019] = bytes(0x19)
        flash[0x74000:0x74100] = b"\x5a" * 0x100   # pairing data written since
        flash[0x76000:0x76006] = bytes.fromhex("332211ccbbaa")   # its own address
        return flash

    def boots(self, flash):
        """What the boot ROM would start, or None: bank 0 first, then the second bank."""
        for bank in (0, BANK_B):
            if flash[bank + 8] == swsflash.VALID_FLAG:
                for image in (self.stock, self.rw13, self.rw11, self.rw15):
                    have = flash[bank:bank + len(image)]
                    if have[:8] == image[:8] and have[12:] == image[12:]:
                        return image
                return None
        return None


class FakeStick(Programmer):
    """Answers the StickS3's commands from a simulated NOR flash."""

    def __init__(self, flash, images, rng, stop_at=None, glitch_rate=0.0):
        super().__init__(port=None)
        self.flash = flash
        self.images = images
        self.rng = rng
        self.stop_at = stop_at
        self.glitch_rate = glitch_rate
        self.writes = 0

    def command(self, text, timeout=None):
        name, *arguments = text.split()
        if name == "version":
            return FIRMWARE_VERSION
        if name == "connect":
            return "connected, chip ID 5316"
        if name == "flashid":
            return "C86013"
        if name == "flashstatus":
            return "00"
        if name == "reset":
            return ""
        if name == "read":
            address, length = int(arguments[0], 16), int(arguments[1])
            data = bytearray(self.flash[address:address + length])
            if self.rng.random() < self.glitch_rate:
                data[self.rng.randrange(length)] ^= 1 << self.rng.randrange(8)
            return f"{address:06X} {data.hex()}"
        if name == "erase":
            address = int(arguments[0], 16)
            self.change(address, b"\xff" * SECTOR, erase=True)
            return f"{address:06X}"
        if name == "write":
            address, data = int(arguments[0], 16), bytes.fromhex(arguments[1])
            if address % 0x100 + len(data) > 0x100:
                raise ProgrammerError("write crossed a page")
            self.change(address, data, erase=False)
            return f"{address:06X}"
        raise ProgrammerError(f"unknown command {name}")

    def change(self, address, data, erase):
        self.writes += 1
        stopping = self.writes == self.stop_at
        for i, value in enumerate(data):
            if stopping and self.rng.random() < 0.5:
                continue   # cut off halfway: some bytes changed, some not
            self.flash[address + i] = value if erase else self.flash[address + i] & value
        if self.images.boots(self.flash) is None:
            raise AssertionError(f"nothing complete would boot after a write at {address:06X}")
        if stopping:
            raise Stopped()


def run(flash, images, target, rng, stop_at=None, glitch_rate=0.0, resume_from=None):
    """Runs an install; resume_from is the flash as an earlier run saved it."""
    stick = FakeStick(flash, images, rng, stop_at, glitch_rate)
    with tempfile.TemporaryDirectory() as folder, contextlib.redirect_stdout(io.StringIO()):
        resume_path = None
        if resume_from is not None:
            resume_path = os.path.join(folder, "earlier-backup.bin")
            with open(resume_path, "wb") as file:
                file.write(resume_from)
        swsflash.install(stick, target, os.path.join(folder, "backup.bin"), ask=False,
                         resume_path=resume_path)
    return stick.writes


def stop_and_run_again(images, now, planned, target, stop_at):
    """Stops a run at one write, then runs again. Returns what went wrong, or None."""
    rng = random.Random(stop_at)
    flash = bytearray(now)
    try:
        run(flash, images, planned, rng, stop_at=stop_at)
        return f"the run wasn't stopped at write {stop_at}"
    except Stopped:
        pass
    # Every second time, carry on from the backup the stopped run saved.
    resume_from = bytes(now) if stop_at % 2 == 0 else None
    run(flash, images, planned, rng, resume_from=resume_from)
    if flash != target:
        return f"after a stop at write {stop_at}, running again didn't finish"
    return None


def main():
    rng = random.Random(2026)
    images = Images(rng)
    original = images.original(rng)
    target = swsflash.plan_target(bytes(original), bytes(images.rw15))
    now = images.now(original)
    if target[0x76000:0x77000] != b"\xff" * SECTOR:
        sys.exit("FAIL: the original has an address of its own")
    planned, target = target, bytearray(target)
    target[0x76000:0x77000] = now[0x76000:0x77000]

    if images.boots(now) is not images.rw13 or images.boots(target) is not images.rw15:
        sys.exit("FAIL: the made-up flash doesn't start where it should")

    flash = bytearray(now)
    writes = run(flash, images, planned, rng)
    if flash != target:
        sys.exit("FAIL: a clean run didn't reach the target")
    print(f"ok   a clean run: {writes} erases and programs, every step bootable")

    with concurrent.futures.ProcessPoolExecutor() as pool:
        stops = [pool.submit(stop_and_run_again, images, now, planned, target, stop_at)
                 for stop_at in range(1, writes + 1)]
        for stop in concurrent.futures.as_completed(stops):
            if stop.result():
                pool.shutdown(cancel_futures=True)
                sys.exit(f"FAIL: {stop.result()}")
    print(f"ok   stopped at each of the {writes} writes, then run again (half of them "
          "from the saved backup): always finished")

    flash = bytearray(now)
    run(flash, images, planned, rng, glitch_rate=0.05)
    if flash != target:
        sys.exit("FAIL: glitchy reads left the flash wrong")
    print("ok   one read in 20 wrong: outvoted, the flash is exact")
    print("all passed")


if __name__ == "__main__":
    main()
