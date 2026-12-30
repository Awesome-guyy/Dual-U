#include "IosuStatus.hpp"
#include "DebugLog.hpp"

#include <coreinit/cache.h>
#include <coreinit/ios.h>
#include <coreinit/thread.h>
#include <coreinit/time.h>
#include <cstring>

namespace {
constexpr uint32_t kMagic = 0x44555732; // "DUW2"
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
    int32_t stationResult;
    int32_t filterResult;
    uint8_t station[16];
    uint8_t filter[272];
};

// Static, because a reply may still arrive after we stopped waiting for it.
alignas(0x40) uint8_t sBuffer[0x200];
static_assert(sizeof(Status) <= sizeof(sBuffer));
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
        case 6:
            return "reading station ID, NO ANSWER YET";
        case 7:
            return "reading network filter, NO ANSWER YET";
        case 8:
            return "no address found, wake not sent";
        default:
            return "unknown";
    }
}

constexpr uint32_t kAddressBytes = 6;

void logOffsets(const char *reply, const uint8_t *bytes, uint32_t len, int gamePad, const uint8_t *address) {
    static constexpr uint8_t kNone[kAddressBytes] = {};
    if (address == nullptr || memcmp(address, kNone, kAddressBytes) == 0) {
        return;
    }
    bool found = false;
    for (uint32_t i = 0; i + kAddressBytes <= len; i++) {
        if (memcmp(bytes + i, address, kAddressBytes) == 0) {
            DebugLog::write("IOSU wake test: %s has GamePad %d's address at +%u", reply, gamePad, static_cast<unsigned>(i));
            found = true;
        }
    }
    if (!found) {
        DebugLog::write("IOSU wake test: %s doesn't have GamePad %d's address", reply, gamePad);
    }
}

// Only shows which bytes are set ('x'), since they may be parts of an address.
void logShape(const char *reply, const uint8_t *bytes, uint32_t len) {
    for (uint32_t row = 0; row < len; row += 32) {
        char shape[33] = {};
        bool any = false;
        for (uint32_t i = 0; i < 32 && row + i < len; i++) {
            shape[i] = bytes[row + i] != 0 ? 'x' : '.';
            any |= bytes[row + i] != 0;
        }
        if (any || row == 0) {
            DebugLog::write("IOSU wake test: %s +%u: first=%u %s", reply, static_cast<unsigned>(row), static_cast<unsigned>(bytes[row] <= 8 ? bytes[row] : 255), shape);
        }
    }
}
} // namespace

// Uses the async calls with a time limit, so that this can't freeze the console
// if the IOSU plugin doesn't answer.
void IosuStatus::log(const uint8_t *address1, const uint8_t *address2) {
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
    DebugLog::write("IOSU wake test: stationId=0x%X filter=0x%X",
                    static_cast<unsigned>(status.stationResult),
                    static_cast<unsigned>(status.filterResult));
    if (address1 != nullptr || address2 != nullptr) {
        logShape("station ID", status.station, sizeof(status.station));
        logOffsets("station ID", status.station, sizeof(status.station), 1, address1);
        logOffsets("station ID", status.station, sizeof(status.station), 2, address2);
        logShape("filter", status.filter, sizeof(status.filter));
        logOffsets("filter", status.filter, sizeof(status.filter), 1, address1);
        logOffsets("filter", status.filter, sizeof(status.filter), 2, address2);
    }
}
