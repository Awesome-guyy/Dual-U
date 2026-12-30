#include "LinkMonitor.hpp"
#include "DebugLog.hpp"

#include <coreinit/spinlock.h>
#include <coreinit/time.h>

namespace {
constexpr uint32_t kNumPads = 2;
constexpr uint32_t kQueueSize = 64;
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

enum EventType : uint8_t {
    EVENT_LINK_UP,
    EVENT_LINK_DOWN,
    EVENT_CALL,
    EVENT_RETURN,
};

struct Event {
    OSTime time;
    EventType type;
    uint8_t pad;
    const char *name;     // calls only
    uint32_t values[2];   // call: first arguments; return: result, duration in ms
    uint8_t battery;
    int32_t error;
    int64_t downMs;       // up events; -1 if never seen before
    int64_t sinceSetMs;   // -1 if it hasn't happened
    int64_t sinceVideoMs; // -1 if it hasn't happened
};

OSSpinLock sLock = {};
Pad sPads[kNumPads] = {};
Event sQueue[kQueueSize];
uint32_t sQueueStart = 0;
volatile uint32_t sQueued = 0;
uint32_t sLost = 0;
OSTime sLastCountSet = 0;
OSTime sLastVideoCopy = 0;

int64_t elapsedMs(OSTime from, OSTime to) {
    return from == 0 ? -1 : static_cast<int64_t>(OSTicksToMilliseconds(to - from));
}

// Call with sLock held. Returns the entry to fill in, or nullptr if full.
Event *newEvent(EventType type, OSTime now) {
    if (sQueued >= kQueueSize) {
        sLost++;
        return nullptr;
    }
    Event &event = sQueue[(sQueueStart + sQueued) % kQueueSize];
    event = {};
    event.time = now;
    event.type = type;
    sQueued = sQueued + 1;
    return &event;
}

// Call with sLock held.
void queueLinkEvent(uint32_t pad, bool up, int32_t error, OSTime now) {
    if (!DebugLog::isEnabled()) {
        return;
    }
    Event *event = newEvent(up ? EVENT_LINK_UP : EVENT_LINK_DOWN, now);
    if (event == nullptr) {
        return;
    }
    event->pad = static_cast<uint8_t>(pad);
    event->battery = sPads[pad].battery;
    event->error = error;
    event->downMs = elapsedMs(sPads[pad].downSince, now);
    event->sinceSetMs = elapsedMs(sLastCountSet, now);
    event->sinceVideoMs = elapsedMs(sLastVideoCopy, now);
}

void queueCallEvent(EventType type, const char *name, uint32_t value0, uint32_t value1) {
    if (!DebugLog::isEnabled()) {
        return;
    }
    const OSTime now = OSGetSystemTime();
    OSUninterruptibleSpinLock_Acquire(&sLock);
    if (Event *event = newEvent(type, now)) {
        event->name = name;
        event->values[0] = value0;
        event->values[1] = value1;
    }
    OSUninterruptibleSpinLock_Release(&sLock);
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
            queueLinkEvent(index, true, error, now);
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
            queueLinkEvent(index, false, error, now);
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

void LinkMonitor::noteCall(const char *name, uint32_t arg0, uint32_t arg1) {
    queueCallEvent(EVENT_CALL, name, arg0, arg1);
}

void LinkMonitor::noteReturn(const char *name, uint32_t result, uint32_t durationMs) {
    queueCallEvent(EVENT_RETURN, name, result, durationMs);
}

// Don't ask the system anything about the GamePads here: while a link is down,
// even CCRCDCGetMultiDrc was seen blocking for 3 to 6 seconds, and this runs on
// the thread that draws.
void LinkMonitor::flush() {
    while (sQueued != 0) {
        OSUninterruptibleSpinLock_Acquire(&sLock);
        if (sQueued == 0) {
            OSUninterruptibleSpinLock_Release(&sLock);
            return;
        }
        const Event event = sQueue[sQueueStart];
        sQueueStart = (sQueueStart + 1) % kQueueSize;
        sQueued = sQueued - 1;
        const uint32_t lost = sLost;
        sLost = 0;
        OSUninterruptibleSpinLock_Release(&sLock);

        // Entries are written late, so show when each one really happened.
        const auto ms = static_cast<unsigned long long>(OSTicksToMilliseconds(event.time));
        const unsigned long long sec = ms / 1000;
        const unsigned long long frac = ms % 1000;
        switch (event.type) {
            case EVENT_LINK_UP:
                DebugLog::write("@%llu.%03llu GamePad %u CONNECTED after %lld ms down, battery=%u",
                                sec, frac,
                                event.pad + 1u,
                                static_cast<long long>(event.downMs),
                                static_cast<unsigned>(event.battery));
                break;
            case EVENT_LINK_DOWN:
                DebugLog::write("@%llu.%03llu GamePad %u LOST error=%d, %lld ms after count set, %lld ms after pad 2 video, battery=%u",
                                sec, frac,
                                event.pad + 1u,
                                static_cast<int>(event.error),
                                static_cast<long long>(event.sinceSetMs),
                                static_cast<long long>(event.sinceVideoMs),
                                static_cast<unsigned>(event.battery));
                break;
            case EVENT_CALL:
                DebugLog::write("@%llu.%03llu call %s(0x%X, 0x%X)",
                                sec, frac,
                                event.name,
                                static_cast<unsigned>(event.values[0]),
                                static_cast<unsigned>(event.values[1]));
                break;
            case EVENT_RETURN:
                DebugLog::write("@%llu.%03llu   %s returned 0x%X after %u ms",
                                sec, frac,
                                event.name,
                                static_cast<unsigned>(event.values[0]),
                                static_cast<unsigned>(event.values[1]));
                break;
        }
        if (lost > 0) {
            DebugLog::write("(%u entries were dropped, too many at once)", static_cast<unsigned>(lost));
        }
    }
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
