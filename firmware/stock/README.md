# KW18 stock firmware

`kw18-stock-2806.bin` is the KW18's own firmware, version 2806 (`0x0AF6`), as read from a watch's
flash on 2026-12-16 with our BLE dumper (`firmware/dumper`). The flash was read twice and both
reads matched.

It's a full 512 KB flash image, so every address in it is the address on the chip, and it holds
everything the stock firmware needs: written to a KW18, it brings the original firmware back as on a
new watch. The watch's private data is blanked to `FF`, which is also how erased flash reads. Kept:

| Flash range | Contents |
|---|---|
| `0x00000`–`0x1CFFF` | the firmware: the first 113,124 bytes (`KNLT` boot flag set, size field at `0x18`), then zeros |
| `0x3C000`–`0x6DFFF` | the graphics: faces, icons, labels and pictures, then zeros |
| `0x6E000`–`0x74FFF` | the 12×12 Unicode font, and one byte of the SDK's pairing storage, which the stock firmware doesn't use |

Blanked, and what the stock firmware does about it when it starts (read from its disassembly):

| Flash range | What was there | On a blank one |
|---|---|---|
| `0x1E000`–`0x1EFFF` | stored notifications | no notifications |
| `0x20000`–`0x3BFFF` | the update bank, which held our dumper | nothing: it's only used while updating |
| `0x76000`–`0x76FFF` | the watch's own Bluetooth address | it makes up an address (`A5:48:E3`, the prefix every KW18 shares, and three random bytes) and saves it |
| `0x78000`–`0x7BFFF` | settings and activity history | it erases them, and saves its default settings |

This has been checked in the code, not by starting a watch from this file.

## Restoring from it

- **The whole watch, as it was**: this file, with a programmer that writes the chip's flash over SWS.
  To keep a watch's own address, leave its sectors `0x76000` and `0x77000` as they are.
- **Only the firmware, over Bluetooth**: the update image below. It doesn't bring back the rest of the
  flash, where RetroWatch keeps its own data: sent watch faces go over the stock graphics and font
  (`0x3C000`–`0x73FFF`), and its settings and history over the stock ones (`0x78000` on).

SHA-256:
- this file: `1f1ea55aab628477e535ceae109563c18bfe2d733f6f52129cdccf70cbfa4f19`
- the firmware image alone (first 113,124 bytes): `33e2cd1dcdbfb288d4b94703fcde841d20450f94d30f2049845612bfcf93639e`

## The update image

`kw18-stock-2806-update.bin` is the same firmware packed for the watch's Bluetooth update path, the
way `firmware/common/pack.py` packs our own images: what the app sends to put the stock firmware
back if one of our images is ever stuck with the stock image broken (the dumper README's "Updates
while stuck"). Made with:

```
head -c 113124 kw18-stock-2806.bin > stock-image.bin
python ../common/pack.py stock-image.bin kw18-stock-2806-update.bin
```

It differs from the image above only where the update code needs it: bytes 6-7 (`5D 02`, the CRC
check on), the size field at `0x18` (113,140), and a 16-byte tail of 12 `FF` padding bytes and the
CRC-32. 7,072 packets. The app's checks accept it, and its packets, run through the model of the
watch's update code, leave the image in flash byte for byte (`StockUpdateImageTest` in the app's
protocol tests, and `common/test/test_pack.py`'s model).

SHA-256: `96a9a5c8d9076f55b0681427260a16bba723262fe9a75991fac1b95b776d11f1`

It has never been sent to a watch: the update path only opens when one of our images finds the
stock image broken, which hasn't happened. It is not a full flash image either: without a working
firmware on the watch it can't get there (see the wiki's Recovery section on the Dumper Firmware
page).

Chip: Telink TLSR8232F512ET32. Flash ID `0x134051`, chip ID `0x5316`. More in the wiki's Hardware
and Dumper Firmware pages.

The firmware is the watch maker's work, published here so the watch can still be restored and
studied now that its vendor's servers are gone.
