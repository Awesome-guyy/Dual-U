# ⚠️ EXPERIMENTAL: DO NOT COPY TO THE SLC ⚠️

**Never put anything from this branch in `slc:/sys/hax/ios_plugins`, or anywhere else on the SLC.**
Keep it on the **SD card** only. IOSU plugins run while the console is starting, so a broken one can stop it from booting. On the SD card you can fix that by removing the file with a PC. On the SLC you may not be able to.

Have a NAND backup (SLC, SLCCMPT, MLC, OTP and SEEPROM) before trying any of this.

## Goal
Allow two GamePads early in boot, before Aroma loads, so that the second GamePad can connect sooner. This is meant to work alongside the Dual U Aroma plugin, not to replace it.

## Status
There is no IOSU plugin here yet. The Dual U build on this branch records the message that sets the number of GamePads (`/dev/ccr_cdc`, request `0xd3`), so that the IOSU plugin can send exactly the same one.

## USB drives
minute loads plugins from either the SD card or the SLC, depending on the boot option, and ignores the other place. If you use a USB partition plugin, it must be in the folder that you boot from. **If the Wii U ever offers to format your USB drive, say no**, turn the console off and check your plugins.
