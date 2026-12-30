#pragma once

#include <cstdint>

// EXPERIMENTAL, for the experimental-iosu branch only.
//
// Records the raw messages that nsysccr sends to IOSU while a CcrTrace::Scope
// exists, so that an IOSU plugin can send the same ones. The messages
// themselves aren't changed.
namespace CcrTrace {
struct Scope {
    // If `address` is given, that wireless address (6 bytes, read when the scope
    // ends) is written as AAAAAAAAAAAA, so that logs can be shared.
    explicit Scope(const uint8_t *address = nullptr);
    // Writes what was recorded to the debug log.
    ~Scope();
    Scope(const Scope &) = delete;
    Scope &operator=(const Scope &) = delete;

private:
    const uint8_t *mAddress;
};
} // namespace CcrTrace
