#include "IosuStatus.hpp"
#include "DebugLog.hpp"

#include <coreinit/cache.h>
#include <coreinit/ios.h>
#include <coreinit/thread.h>
#include <coreinit/time.h>

namespace {
constexpr uint32_t kMagic = 0x4455574B; // "DUWK"
constexpr uint32_t kRequest = 1;
constexpr int32_t kPending = 0x7FFFFFFF;
constexpr int kTimeoutMs = 500;

// Keep in sync with iosu/source/main.c.
struct Status {
    uint32_t magic;
    uint32_t stage;
    int32_t retries;
    int32_t openResult;
    int32_t countBefore;
    int32_t setResult;
    int32_t countBeforeWake;
    int32_t wakeResult;
    int32_t countAfter;
};

// Static, because a reply may still arrive after we stopped waiting for it.
alignas(0x40) uint8_t sBuffer[0x80];
volatile int32_t sOpenResult;
volatile int32_t sIoctlResult;
bool sGaveUp = false;

void onReply(IOSError result, void *context) {
    *static_cast<volatile int32_t *>(context) = result;
}

bool wait(volatile int32_t &result) {
    for (int i = 0; i < kTimeoutMs && result == kPending; i++) {
        OSSleepTicks(OSMillisecondsToTicks(1));
    }
    return result != kPending;
}

const char *stageName(uint32_t stage) {
    switch (stage) {
        case 1:
            return "waiting for the GamePad driver";
        case 2:
            return "count set, wake not sent yet";
        case 3:
            return "wake sent, NO ANSWER YET";
        case 4:
            return "wake finished";
        case 5:
            return "gave up, wake not sent";
        default:
            return "unknown";
    }
}
} // namespace

// Uses the async calls with a time limit, so that this can't freeze the console
// if the IOSU plugin doesn't answer.
void IosuStatus::log() {
    if (!DebugLog::isEnabled() || sGaveUp) {
        return;
    }
    sOpenResult = kPending;
    const IOSError sent = IOS_OpenAsync("/dev/dualu", static_cast<IOSOpenMode>(0), onReply, const_cast<int32_t *>(&sOpenResult));
    if (sent < 0 || !wait(sOpenResult) || sOpenResult < 0) {
        DebugLog::write("IOSU wake test: not running (%d, %d)", static_cast<int>(sent), static_cast<int>(sOpenResult));
        sGaveUp = true;
        return;
    }

    const IOSHandle handle = sOpenResult;
    DCFlushRange(sBuffer, sizeof(sBuffer));
    sIoctlResult = kPending;
    const IOSError asked = IOS_IoctlAsync(handle, kRequest, nullptr, 0, sBuffer, sizeof(sBuffer), onReply, const_cast<int32_t *>(&sIoctlResult));
    if (asked < 0 || !wait(sIoctlResult)) {
        // Don't close the handle either: that would wait for the same reply.
        DebugLog::write("IOSU wake test: no answer (%d)", static_cast<int>(asked));
        sGaveUp = true;
        return;
    }
    DCInvalidateRange(sBuffer, sizeof(sBuffer));
    const Status status = *reinterpret_cast<const Status *>(sBuffer);
    IOS_CloseAsync(handle, [](IOSError, void *) {}, nullptr);
    if (sIoctlResult < 0 || status.magic != kMagic) {
        DebugLog::write("IOSU wake test: bad answer (%d)", static_cast<int>(sIoctlResult));
        return;
    }
    DebugLog::write("IOSU wake test: %s", stageName(status.stage));
    DebugLog::write("IOSU wake test: retries=%d open=0x%X countBefore=%d set=0x%X countBeforeWake=%d wake=0x%X countAfter=%d",
                    static_cast<int>(status.retries),
                    static_cast<unsigned>(status.openResult),
                    static_cast<int>(status.countBefore),
                    static_cast<unsigned>(status.setResult),
                    static_cast<int>(status.countBeforeWake),
                    static_cast<unsigned>(status.wakeResult),
                    static_cast<int>(status.countAfter));
}
