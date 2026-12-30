# ⚠️ EXPERIMENTAL: DO NOT COPY TO THE SLC ⚠️

**Never put anything from this branch in `slc:/sys/hax/ios_plugins`, or anywhere else on the SLC.**
Keep it on the **SD card** only. IOSU plugins run while the console is starting, so a broken one can stop it from booting. On the SD card you can fix that by removing the file with a PC. On the SLC you may not be able to.

Have a NAND backup (SLC, SLCCMPT, MLC, OTP and SEEPROM) before trying any of this.

## Goal
Allow two GamePads early in boot, before Aroma loads, so that the second GamePad can connect sooner. This is meant to work alongside the Dual U Aroma plugin, not to replace it.

## Status
**Not tested on a console yet.** `5dualu.ipx` waits for the console's GamePad driver to start, then sends the same message as the system function `CCRCDCSetMultiDrc(2)`. It checks for about 3 seconds that the setting was kept, and then stops. It gives up after 30 seconds if the driver doesn't answer. It patches nothing and writes to no storage.

It does **not** turn the second GamePad on. Use its POWER button.

## Installing
You need ISFShax and Stroopwafel, set up to load plugins from the SD card (**Patch (sd)** in minute).

1. Copy your whole `sd:/wiiu/ios_plugins` folder to a PC as a backup.
2. Copy `5dualu.ipx` to `sd:/wiiu/ios_plugins`. **Don't remove or replace any other file there.**
3. Shut the console down, unplug it for 10 seconds and start it.

To check that it worked, turn on Debug Log in the Dual U plugin. After an unplugged start, the first `GamePads allowed` line in `sd:/wiiu/dual_u.log` should say `already 2` instead of `1`.

## Removing
Turn the console off, put the SD card in a PC and delete `sd:/wiiu/ios_plugins/5dualu.ipx`. This also fixes a console that doesn't start because of it.

If you turn the Dual U plugin off, it sets the console back to one GamePad when an application closes.

## USB drives
minute loads plugins from either the SD card or the SLC, depending on the boot option, and ignores the other place. If you use a USB partition plugin, it must be in the folder that you boot from. **If the Wii U ever offers to format your USB drive, say no**, turn the console off and check your plugins.

## Building
Run `iosu/build.sh` with devkitARM installed. It downloads the plugin template and headers from [Stroopwafel](https://github.com/StroopwafelCFW/stroopwafel).
