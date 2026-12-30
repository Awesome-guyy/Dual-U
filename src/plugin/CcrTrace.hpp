#pragma once

// EXPERIMENTAL, for the experimental-iosu branch only.
//
// Records the raw messages that nsysccr sends to IOSU while a CcrTrace::Scope
// exists, so that an IOSU plugin can send the same ones. The messages
// themselves aren't changed.
namespace CcrTrace {
struct Scope {
    Scope();
    // Writes what was recorded to the debug log.
    ~Scope();
    Scope(const Scope &) = delete;
    Scope &operator=(const Scope &) = delete;
};
} // namespace CcrTrace
