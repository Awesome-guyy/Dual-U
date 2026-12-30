#pragma once

#include <cstdint>

// EXPERIMENTAL, for the experimental-iosu branch only.
namespace IosuStatus {
// Writes what the IOSU wake test plugin (5dualwk.ipx) did to the debug log.
//
// If the GamePads' wireless addresses (6 bytes each, or null) are given, also
// writes where they are in the replies that the IOSU plugin got while booting.
// Doesn't write any addresses, so that logs can be shared.
void log(const uint8_t *address1 = nullptr, const uint8_t *address2 = nullptr);
} // namespace IosuStatus
