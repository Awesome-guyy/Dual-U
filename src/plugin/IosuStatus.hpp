#pragma once

#include <cstdint>

// EXPERIMENTAL, for the experimental-iosu branch only.
namespace IosuStatus {
// Writes what the IOSU wake test plugin (5dualwk.ipx) did to the debug log.
void log();
// Saves GamePad 2's wireless address (6 bytes) in 5dualwk.ipx on the SD card,
// which needs it to wake that GamePad while the console boots. The address
// isn't logged, so that logs can be shared.
void saveGamePad2Address(const uint8_t *address);
} // namespace IosuStatus
