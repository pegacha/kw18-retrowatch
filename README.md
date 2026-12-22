# KW18 watch revival

<p align="center"><img src="docs/kw18.png" alt="The KW18: a square, Casio-style smartwatch in silver metal on a steel link bracelet" width="220"></p>

Custom firmware and an Android companion app for the KW18 retro smartwatch
(Telink TLSR8232). The original vendor app (AdorHealth) and its server are dead.

**Documentation is in the [wiki](https://github.com/pegacha/kw18-retrowatch/wiki)**: the watch's hardware, its full BLE protocol, how the RetroWatch app works, the firmware plan and a dated log of findings.

## Layout

| Path | What |
|---|---|
| `tools/kw18tool/` | PC test console that talks to the watch over Bluetooth |
| `tools/swsdump/` | reads the watch's flash over its SWS pin, with an M5StickS3 as the programmer |
| `firmware/dumper/` | a small firmware sent through the watch's own update path: restores the stock firmware first, then offers the flash and board probes over Bluetooth. Has run on the watch |
| `tools/sync_wiki.py` | publishes the Obsidian notes to the GitHub wiki |
| `tools/stock_faces.py` | renders the stock firmware's three watch faces from its own graphics, with random values |
| `firmware/faces/` | RetroWatch's watch-face format and the built-in face (the stock face 2, rebuilt from the stock graphics) |
| `firmware/retrowatch/` | RetroWatch, our own firmware: the stock face 2 with a colour set from the app, or a face made in the app, steps, sleep, heart rate, alarms, weather, notifications; runs on trial until kept, then takes its own updates |
| `firmware/common/` | code every image of ours shares: the restore, the update gate, the maintenance commands, packing and checks, with their power-cut tests |
| `firmware/stock/` | the stock firmware 2806, cleaned of personal data, and packed for the update path |
| `firmware/images/` | the packed images the app downloads: RetroWatch, the dumper (and the stock one from `firmware/stock/`) |
| `android/` | RetroWatch Android app (Kotlin, Jetpack Compose). `protocol/` is a plain Kotlin module with the watch protocol and its tests |

Not in git (see `.gitignore`): Ghidra, jadx, the vendor APK and its decompiled sources, and flash dumps (`backup/`, `*.bin`, apart from the images above): they hold the watch's address and its owner's data.

## PC test tool

```powershell
python -m venv .venv
.venv\Scripts\pip install -r tools\requirements.txt
cd tools
..\.venv\Scripts\python -m kw18tool            # scans for the watch
..\.venv\Scripts\python -m kw18tool AA:BB:CC:11:22:33   # your watch's address skips the scan
```

Disconnect any phone from the watch first: it accepts only one connection.

## Android app

Needs JDK 17+ and the Android SDK (platform 36). From `android/`:

```powershell
.\gradlew :protocol:test        # protocol unit tests, no Android SDK needed
.\gradlew :app:testDebugUnitTest # app unit tests
.\gradlew :app:assembleDebug    # builds app/build/outputs/apk/debug/app-debug.apk
```

The releases here are the release build. The debug build also takes raw packets for the watch over adb.

## Credits

Libraries in the app and the StickS3 programmer: [THIRD_PARTY.md](THIRD_PARTY.md).

Icons by [juicy_fish](https://www.flaticon.com/authors/juicy-fish) on Flaticon, used under the [Flaticon licence](https://www.flaticon.com/legal), which requires this credit. They are recoloured to the app's own colours. The licence covers the drawings only for use in the app: they are not covered by anything else in this repository.

- App icon: [Casio icons created by juicy_fish - Flaticon](https://www.flaticon.com/free-icons/casio)
- In the app: [Today tab](https://www.flaticon.com/free-icon/heart_9427179) · [Watch tab](https://www.flaticon.com/free-icon/watch_5144540) · [Settings tab](https://www.flaticon.com/free-icon/settings_13330786) · [Phone tab](https://www.flaticon.com/free-icon/mobile_8622491) · [Steps](https://www.flaticon.com/free-icon/footprint_9421752) · [Last measured](https://www.flaticon.com/free-icon/heart-rate_10475963) · [Measure now](https://www.flaticon.com/free-icon/stopwatch_5144520) · [Sleep](https://www.flaticon.com/free-icon/sleep-mode_14382732) · [Connection](https://www.flaticon.com/free-icon/wrist-watch_9413725) · [Try it](https://www.flaticon.com/free-icon/haptic_2837864) · [Weather](https://www.flaticon.com/free-icon/clouds-and-sun_16809142) · [Notifications](https://www.flaticon.com/free-icon/notification_5134575) · [Health Connect](https://www.flaticon.com/free-icon/medical-heart_2750324) · [Display](https://www.flaticon.com/free-icon/brightness_9482209) · [Alarms](https://www.flaticon.com/free-icon/alarm-clock_4492084) · [Reminders](https://www.flaticon.com/free-icon/notification_3634898) · [Health](https://www.flaticon.com/free-icon/blood-pressure_10475892) · [You](https://www.flaticon.com/free-icon/user_9482082) · [App updates](https://www.flaticon.com/free-icon/update_4059726) · [About](https://www.flaticon.com/free-icon/info_9723285) · [Calls](https://www.flaticon.com/free-icon/incoming-call_9722896) · [Your data](https://www.flaticon.com/free-icon/download-file_6402129) · [Battery](https://www.flaticon.com/free-icon/battery-level_5556157)

The watch face's weather icons are [Uicons by Flaticon](https://www.flaticon.com/uicons) (solid rounded: [sun](https://www.flaticon.com/free-icon-font/sun_5070533), [smog](https://www.flaticon.com/free-icon-font/smog_6853978), [cloud drizzle](https://www.flaticon.com/free-icon-font/cloud-drizzle_6853830), [snowflake](https://www.flaticon.com/free-icon-font/snowflake_5070535), [cloud](https://www.flaticon.com/free-icon-font/cloud_3916986), [cloud sun](https://www.flaticon.com/free-icon-font/cloud-sun_6853902)), used under the same licence and shrunk to 20×20 one-colour masks (`firmware/faces/weather_icons.txt`).
