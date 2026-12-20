# Firmware images for the app

The app's firmware screen (Settings → Watch firmware) downloads from here.
It reads `catalog.txt`, offers each image it lists, and downloads the one
the user picks from `raw.githubusercontent.com`, from this branch (`main`).

| Image | What |
|---|---|
| `kw18-retrowatch-30.bin` | RetroWatch, our own firmware: `firmware/retrowatch` |
| `../stock/kw18-stock-2806-update.bin` | the stock firmware 2806, packed for the update path: `firmware/stock` |
| `kw18-dumper-2.bin` | the dumper, which backs up and probes the watch: `firmware/dumper` |

All are `pack.py` output (`firmware/common`). Our two are packed with a
blank identity block; the app fills in the watch's own address and device
info before it sends one.

The app checks a download three ways before it can be sent:

- its size and SHA-256 must match its line in `catalog.txt`;
- the image must check out as the watch would check it (Telink header, size
  field, CRC-32);
- it must be the kind its line says: RetroWatch, the dumper, or not ours.

The send checks then decide whether the watch, in its current state, can
take it.

## Adding or replacing an image

1. Build it and run `make check` in its own folder, then pack it:
   `python3 ../common/pack.py _build/retrowatch.bin ../images/kw18-retrowatch-30.bin`.
2. Edit its line in `catalog.txt` (version and path).
3. Run `python update_catalog.py` to fill in the size and SHA-256.
4. Run the app's protocol tests (`FirmwareCatalogTest` checks every listed
   image), then commit and push. The app sees the new image once it's on
   `main`.
