#include "LinkMonitor.hpp"
#include "DebugLog.hpp"

#include <coreinit/spinlock.h>
#include <coreinit/time.h>

namespace {
constexpr uint32_t kNumPads = 2;
constexpr uint32_t kQueueSize = 32;
// "No new sample" is normal between samples; this long without any is not.
constexpr int64_t kStallMs = 250;
constexpr int64_t kProbeIntervalMs = 100;
// Longer than a stall, so a short hiccup doesn't change the video pacing.
constexpr int64_t kAbsentMs = 1000;
constexpr int64_t kStateValidMs = 2000;

enum LinkState : uint8_t {
    LINK_UNKNOWN,
    LINK_UP,
    LINK_DOWN,
};

struct Pad {
    LinkState state;
    uint8_t battery;
    uint32_t drops;
    OSTime lastRead;
    OSTime failingSince; // 0 while reads succeed
    OSTime downSince;
};

struct Event {
    OSTime time;
    uint8_t pad;
    bool up;
    uint8_t battery;
    int32_t error;
    int64_t downMs;       // up events; -1 if never seen before
    int64_t sinceSetMs;   // -1 if it hasn't happened
    int64_t sinceVideoMs; // -1 if it hasn't happened
};

OSSpinLock sLock = {};
Pad sPads[kNumPads] = {};
Event sQueue[kQueueSize];
volatile uint32_t sQueued = 0;
uint32_t sLost = 0;
OSTime sLastCountSet = 0;
OSTime sLastVideoCopy = 0;

int64_t elapsedMs(OSTime from, OSTime to) {
    return from == 0 ? -1 : static_cast<int64_t>(OSTicksToMilliseconds(to - from));
}

// Call with sLock held.
void queueEvent(uint32_t pad, bool up, int32_t error, OSTime now) {
    if (!DebugLog::isEnabled()) {
        return;
    }
    if (sQueued >= kQueueSize) {
        sLost++;
        return;
    }
    Event &event = sQueue[sQueued];
    event.time = now;
    event.pad = static_cast<uint8_t>(pad);
    event.up = up;
    event.battery = sPads[pad].battery;
    event.error = error;
    event.downMs = elapsedMs(sPads[pad].downSince, now);
    event.sinceSetMs = elapsedMs(sLastCountSet, now);
    event.sinceVideoMs = elapsedMs(sLastVideoCopy, now);
    sQueued = sQueued + 1;
}
} // namespace

void LinkMonitor::onRead(VPADChan chan, const VPADStatus *status, int32_t readCount, VPADReadError error) {
    const auto index = static_cast<uint32_t>(chan);
    if (index >= kNumPads) {
        return;
    }
    const OSTime now = OSGetSystemTime();

    OSUninterruptibleSpinLock_Acquire(&sLock);
    Pad &pad = sPads[index];
    pad.lastRead = now;
    if (readCount > 0 && error == VPAD_READ_SUCCESS) {
        pad.failingSince = 0;
        if (status != nullptr) {
            pad.battery = status->battery;
        }
        if (pad.state != LINK_UP) {
            queueEvent(index, true, error, now);
            pad.state = LINK_UP;
            pad.downSince = 0;
        }
    } else if (error == VPAD_READ_INVALID_CONTROLLER || error == VPAD_READ_NO_SAMPLES) {
        if (pad.failingSince == 0) {
            pad.failingSince = now;
        }
        const bool stalled = elapsedMs(pad.failingSince, now) >= kStallMs;
        if (pad.state != LINK_DOWN && (error == VPAD_READ_INVALID_CONTROLLER || stalled)) {
            if (pad.state == LINK_UP) {
                pad.drops++;
            }
            pad.downSince = pad.failingSince;
            queueEvent(index, false, error, now);
            pad.state = LINK_DOWN;
        }
    }
    OSUninterruptibleSpinLock_Release(&sLock);
}

bool LinkMonitor::needsGamePad2Read() {
    OSUninterruptibleSpinLock_Acquire(&sLock);
    const OSTime last = sPads[1].lastRead;
    OSUninterruptibleSpinLock_Release(&sLock);
    return last == 0 || elapsedMs(last, OSGetSystemTime()) >= kProbeIntervalMs;
}

bool LinkMonitor::isGamePad2Absent() {
    const OSTime now = OSGetSystemTime();
    OSUninterruptibleSpinLock_Acquire(&sLock);
    const OSTime last = sPads[1].lastRead;
    const OSTime failingSince = sPads[1].failingSince;
    OSUninterruptibleSpinLock_Release(&sLock);
    return last != 0 && elapsedMs(last, now) < kStateValidMs &&
           failingSince != 0 && elapsedMs(failingSince, now) >= kAbsentMs;
}

void LinkMonitor::noteGamePadCountSet() {
    sLastCountSet = OSGetSystemTime();
}

void LinkMonitor::noteGamePad2VideoCopy() {
    if (DebugLog::isEnabled()) {
        sLastVideoCopy = OSGetSystemTime();
    }
}

void LinkMonitor::flush() {
    if (sQueued == 0) {
        return;
    }
    Event events[kQueueSize];
    OSUninterruptibleSpinLock_Acquire(&sLock);
    const uint32_t count = sQueued;
    for (uint32_t i = 0; i < count; i++) {
        events[i] = sQueue[i];
    }
    const uint32_t lost = sLost;
    sQueued = 0;
    sLost = 0;
    OSUninterruptibleSpinLock_Release(&sLock);

    for (uint32_t i = 0; i < count; i++) {
        const Event &event = events[i];
        const auto age = static_cast<long long>(elapsedMs(event.time, OSGetSystemTime()));
        if (event.up) {
            DebugLog::write("GamePad %u CONNECTED (%lld ms ago) after %lld ms down, battery=%u",
                            event.pad + 1u,
                            age,
                            static_cast<long long>(event.downMs),
                            static_cast<unsigned>(event.battery));
        } else {
            DebugLog::write("GamePad %u LOST (%lld ms ago) error=%d, %lld ms after count set, %lld ms after pad 2 video, battery=%u",
                            event.pad + 1u,
                            age,
                            static_cast<int>(event.error),
                            static_cast<long long>(event.sinceSetMs),
                            static_cast<long long>(event.sinceVideoMs),
                            static_cast<unsigned>(event.battery));
        }
    }
    if (lost > 0) {
        DebugLog::write("(%u more connection events not logged)", static_cast<unsigned>(lost));
    }
    // Don't ask the system anything about the GamePads here: while a link is
    // down, even CCRCDCGetMultiDrc was seen blocking for 3 to 6 seconds, and
    // this runs on the thread that draws.
}

void LinkMonitor::writeSummary(bool gamePad2Checked) {
    flush();
    OSUninterruptibleSpinLock_Acquire(&sLock);
    const uint32_t drops0 = sPads[0].drops;
    const uint32_t drops1 = sPads[1].drops;
    sPads[0].drops = 0;
    sPads[1].drops = 0;
    OSUninterruptibleSpinLock_Release(&sLock);
    if (!gamePad2Checked) {
        DebugLog::write("Connection drops: GamePad 1: %u, GamePad 2: not checked (Controller Mode is None)",
                        static_cast<unsigned>(drops0));
        return;
    }
    DebugLog::write("Connection drops: GamePad 1: %u, GamePad 2: %u",
                    static_cast<unsigned>(drops0),
                    static_cast<unsigned>(drops1));
}
