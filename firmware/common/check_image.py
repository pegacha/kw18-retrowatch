"""Checks a build of one of our images (the dumper, RetroWatch) before it can
go anywhere near a watch.

Run by `make check`, which feeds it the disassembly (objdump -dr, with the
relocations kept by --emit-relocs), the symbol table (nm -S -n) and the
binary. Fails loudly when:

- any function other than the expected ones refers to a flash write or erase
  primitive, directly or through the SDK routines that wrap them;
- the flash driver's inner routines, or anything they call, aren't in RAM:
  while the chip talks to its flash it can't fetch code from it, so a call
  out of RAM there would crash in the middle of an erase or write;
- the backup area isn't three whole sectors inside the image;
- code could run from the image's first sector: restore_keep() rewrites it,
  so the RAM code copied at start-up must cover all of it;
- the image header, signature or identity block isn't where the firmware and
  pack.py expect it;
- the image is too big to sit at 0x20000 without reaching the stock
  firmware's graphics at 0x3C000;
- a function guarded here is gone, inlined or renamed, so its guard would
  check nothing;
- the variables leave the stack less than MIN_STACK bytes.

Usage: python3 check_image.py image.dis image.sym image.bin
"""

import re
import struct
import sys

SECTOR = 0x1000

# RAM ends here, and the stack grows down from it to the variables. The
# deepest chain of calls takes a little over 1,000 bytes with an interrupt on
# top (command 72 reports how much was never used).
RAM_END = 0x80C000
MIN_STACK = 1200

# The stock update writes our image at 0x20000, and the stock firmware's
# graphics start at 0x3C000, so an image must stay below 0x1C000 bytes.
MAX_IMAGE_SIZE = 0x1C000

# Who may refer to each flash-writing function. Anything else is an error.
# The SDK's update and pairing code is linked in, but only reachable through
# the gates listed further down.
ALLOWED_REFERRERS = {
    # Primitives (SDK flash driver).
    "flash_erase_sector": {"erase_sector", "smp_erase_flash_sector", "otaWrite",
                           "bls_ota_procTimeout", "records_flash_erase"},
    # .data: the SDK's pointer flash_write_page, guarded in the next line.
    "flash_page_program": {"program_and_verify", "records_flash_program", ".data"},
    "flash_write_page": {"smp_write_flash_page", "ota_set_flag", "otaWrite"},
    "flash_mspi_write_ram": {"flash_page_program", "flash_erase_sector"},
    "flash_write_status": set(),
    # Our checked wrappers (restore.c).
    "erase_sector": {"save_backup", "rewrite_first_sector", "copy_own_first_sector",
                     "restore_erase_released"},
    "program_and_verify": {"save_backup", "rewrite_first_sector", "clear_own_flag",
                           "copy_own_first_sector", "zero_marker", "restore_keep",
                           "restore_release_previous"},
    # RetroWatch's saved data (records.c), which only writes inside its data
    # area at 0x78000-0x7FFFF, and who may write it.
    "records_flash_erase": {"erase_ring_sector", "erase_face_sector"},
    "records_flash_program": {"program_checked", "program_face"},
    "erase_ring_sector": {"records_begin", "records_clear"},
    "program_checked": {"records_write", "records_commit"},
    "records_begin": {"settings_remember", "write_slot", "start_message"},
    "records_write": {"write_entry", "write_slot", "start_message", "add_text", "finish_message"},
    "records_commit": {"settings_remember", "write_slot", "finish_message"},
    "records_clear": {"settings_clear", "history_clear", "messages_clear"},
    # The face the app sends (face_store.c), only inside its two slots at
    # 0x3C000-0x73FFF, and who may write it.
    "erase_face_sector": {"face_store_poll"},
    "program_face": {"face_store_write", "face_store_finish", "face_store_drawn", "face_store_forget"},
    "face_store_write": {"handle_face_data"},
    "face_store_finish": {"handle_face_end"},
    "face_store_forget": {"handle_face_reset"},
    "settings_clear": {"handle_restart"},
    "history_clear": {"handle_restart"},
    "messages_clear": {"handle_restart"},
    "write_entry": {"settings_remember"},
    # restore.c's entry points that write, and who may start them.
    "restore_keep": {"keep_image"},
    "restore_go_back": {"go_back", "go_back_or_restart"},
    "restore_release_previous": {"update_gate_prepare"},
    "restore_erase_released": {"update_gate_poll"},
    # Gates into SDK code that writes.
    "otaWrite": {"on_ota_write"},
    "ota_set_flag": {"otaWrite"},
    "smp_erase_flash_sector": {"blc_smp_param_Cleanflash", "blc_smp_param_initFlashAddr"},
    "smp_write_flash_page": {"blc_smp_param_Cleanflash", "blc_smp_param_initFlashAddr",
                             "blc_smp_param_deleteByIndex", "blc_smp_param_add"},
    "blc_smp_param_initFlashAddr": {"blc_smp_paramInit"},
    # Only reached when pairing is enabled; our images pass 0 (disabled),
    # which returns before this call.
    "blc_smp_paramInit": {"bls_smp_enableParing"},
    "blc_smp_param_Cleanflash": {"blc_smp_param_initFlashAddr", "bls_smp_enableParing"},
}

# SDK functions the linker leaves out of some images.
LINKED_AWAY = {"flash_write_status"}

# The SDK flash driver's inner routines: each does a whole flash command with
# interrupts off and the flash unavailable for code, including the wait for
# an erase or write to finish (drivers/5316/flash.c). They and everything they
# call must run from RAM. The outer functions only prepare and call them.
FLASH_DRIVER = ["flash_mspi_read_ram", "flash_mspi_write_ram"]

SECTION_LINE = re.compile(r"^Disassembly of section (\S+):$")
CALL_LINE = re.compile(r"^\s+[0-9a-f]+: R_TC32_CALL\s+(\S+)$")
BRANCH_LINE = re.compile(r"\ttjl\t[0-9a-f]+ <([^>+]+)")
FUNCTION_LINE = re.compile(r"^([0-9a-f]+) <([^>]+)>:$")
DATA_SECTION_LINE = re.compile(r"^RELOCATION RECORDS FOR \[(\S+)\]:$")
DATA_RELOCATION_LINE = re.compile(r"^[0-9a-f]+ R_TC32_\w+\s+(\S+)$")
RELOCATION_LINE = re.compile(r"^\s+[0-9a-f]+: R_TC32_\w+\s+(\S+)$")


def referrers(disassembly_path):
    """Maps each referenced symbol to the set of functions referring to it,
    or the data section holding its address."""
    found = {}
    current = None
    with open(disassembly_path, encoding="utf-8", errors="replace") as lines:
        for line in lines:
            line = line.rstrip("\n")
            match = FUNCTION_LINE.match(line)
            if match:
                current = match.group(2)
                continue
            match = DATA_SECTION_LINE.match(line)
            if match:
                current = match.group(1)
                continue
            match = RELOCATION_LINE.match(line) or DATA_RELOCATION_LINE.match(line)
            if match and current:
                target = match.group(1).split("+")[0]
                found.setdefault(target, set()).add(current)
    return found


def sections_and_calls(disassembly_path):
    """Maps each function to its section, and to the functions it calls."""
    section_of, calls = {}, {}
    section = current = None
    with open(disassembly_path, encoding="utf-8", errors="replace") as lines:
        for line in lines:
            line = line.rstrip("\n")
            match = SECTION_LINE.match(line)
            if match:
                section = match.group(1)
                continue
            match = FUNCTION_LINE.match(line)
            if match:
                current = match.group(2)
                section_of[current] = section
                continue
            match = CALL_LINE.match(line) or BRANCH_LINE.search(line)
            if match and current:
                target = match.group(1).split("+")[0]
                if target != current:
                    calls.setdefault(current, set()).add(target)
    return section_of, calls


def check_flash_driver_in_ram(section_of, calls, problems):
    pending = [name for name in FLASH_DRIVER if name in section_of]
    if len(pending) != len(FLASH_DRIVER):
        problems.append("the flash driver's inner routines are missing")
    seen = set()
    while pending:
        name = pending.pop()
        if name in seen:
            continue
        seen.add(name)
        if section_of.get(name) != ".ram_code":
            problems.append(f"{name} runs from flash ({section_of.get(name)}) but the flash driver needs it")
        pending.extend(calls.get(name, ()))


def symbols(symbol_path):
    """Maps symbol names to (address, size); size is None when nm gives none."""
    table = {}
    with open(symbol_path, encoding="utf-8") as lines:
        for line in lines:
            parts = line.split()
            if len(parts) == 4:
                table[parts[3]] = (int(parts[0], 16), int(parts[1], 16))
            elif len(parts) == 3:
                table[parts[2]] = (int(parts[0], 16), None)
    return table


def check_guarded_names(table, problems):
    """Every function guarded above has to be in the image under that name.
    The dumper has no saved data, so without records.c only the rest count."""
    names = set(ALLOWED_REFERRERS) | set().union(*ALLOWED_REFERRERS.values()) - {".data"}
    if "records_flash_erase" in table:
        missing = sorted(names - set(table) - LINKED_AWAY)
        if missing:
            problems.append(f"guarded functions not in the image (inlined or renamed?): {missing}")


def check_stack(table, problems):
    variables_end = table.get("_end_bss_", (None, None))[0]
    if variables_end is None:
        problems.append("no _end_bss_ symbol")
    elif "records_flash_erase" in table and RAM_END - variables_end < MIN_STACK:
        problems.append(f"only {RAM_END - variables_end} bytes left for the stack, under {MIN_STACK}")


def check_writers(found, problems):
    for target, allowed in ALLOWED_REFERRERS.items():
        unexpected = found.get(target, set()) - allowed
        if unexpected:
            problems.append(f"{target} is referred to by unexpected code: {sorted(unexpected)}")
    for target in ("erase_sector", "program_and_verify"):
        if target not in found:
            problems.append(f"{target} not found: was it inlined? Update this check")


def check_layout(table, image, problems):
    backup_address, backup_size = table.get("backup_area", (None, None))
    if backup_address is None:
        problems.append("no backup_area symbol")
    elif backup_address % SECTOR or backup_size != 3 * SECTOR \
            or backup_address + backup_size > len(image):
        problems.append(f"backup area at {backup_address:#x}, size {backup_size}: "
                        "must be three whole sectors inside the image")
    elif image[backup_address:backup_address + backup_size] != b"\xff" * backup_size:
        problems.append("backup area isn't blank (0xFF) in the image")

    # The start-up code copies the vectors and RAM code (the start of the
    # image) to RAM and has the CPU fetch that range from there (register
    # 0x60c, in 256-byte units), so nothing runs from flash below it.
    ram_units = table.get("_ramcode_size_div_256_", (None, None))[0]
    if ram_units is None:
        problems.append("no _ramcode_size_div_256_ symbol")
    elif ram_units * 256 < SECTOR:
        problems.append(f"RAM code ends at {ram_units * 256:#x}: code in the first sector "
                        "would run from flash while restore_keep() rewrites it")

    if len(image) > MAX_IMAGE_SIZE:
        problems.append(f"image is {len(image):#x} bytes: over {MAX_IMAGE_SIZE:#x}, it would "
                        "overwrite the stock graphics at 0x3C000")

    if image[8:12] != b"KNLT":
        problems.append("no KNLT marker at offset 8")
    size_field = struct.unpack_from("<I", image, 0x18)[0]
    if size_field != len(image):
        problems.append(f"size field {size_field:#x} doesn't match the binary ({len(image):#x})")

    signature_address = table.get("kSignature", (None, None))[0]
    if signature_address is None:
        problems.append("no kSignature symbol")
    else:
        signature = image[signature_address:signature_address + 16]
        if not signature.startswith(b"KW18-") or image.count(signature) != 1:
            problems.append("the signature must appear exactly once")

    if image.count(b"KW18IDNT") != 1:
        problems.append("the identity block must appear exactly once")


def main():
    if len(sys.argv) != 4:
        sys.exit(__doc__)
    disassembly_path, symbol_path, binary_path = sys.argv[1:]
    with open(binary_path, "rb") as binary:
        image = binary.read()

    problems = []
    check_writers(referrers(disassembly_path), problems)
    check_flash_driver_in_ram(*sections_and_calls(disassembly_path), problems)
    table = symbols(symbol_path)
    check_guarded_names(table, problems)
    check_stack(table, problems)
    check_layout(table, image, problems)

    if problems:
        for problem in problems:
            print(f"FAIL: {problem}")
        sys.exit(1)
    print(f"OK: {binary_path} ({len(image)} bytes) passed every check")


if __name__ == "__main__":
    main()
