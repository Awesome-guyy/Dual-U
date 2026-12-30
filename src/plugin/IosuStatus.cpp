#include "IosuStatus.hpp"
#include "DebugLog.hpp"

#include <coreinit/cache.h>
#include <coreinit/ios.h>
#include <coreinit/thread.h>
#include <coreinit/time.h>
#include <cstdio>
#include <cstring>
#include <unistd.h>
#include <vector>

namespace {
constexpr uint32_t kMagic = 0x44555733; // "DUW3"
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
    int32_t wakeTicks;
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
            return "no address saved yet, wake not sent";
        default:
            return "unknown";
    }
}

// See address_slot in iosu/source/main.c.
constexpr const char *kIpxPath = "fs:/vol/external01/wiiu/ios_plugins/5dualwk.ipx";
constexpr char kMarker[] = "DUAL-U PAD2 SLOT";
constexpr size_t kMarkerBytes = sizeof(kMarker) - 1;
constexpr size_t kAddressBytes = 6;
constexpr size_t kMaxIpxBytes = 64 * 1024;

// The offset of the address, or 0 if the file doesn't have exactly one slot.
size_t findSlot(const std::vector<uint8_t> &data) {
    size_t found = 0;
    for (size_t i = 0; i + kMarkerBytes + kAddressBytes <= data.size(); i++) {
        if (memcmp(&data[i], kMarker, kMarkerBytes) == 0) {
            if (found != 0) {
                return 0;
            }
            found = i + kMarkerBytes;
        }
    }
    return found;
}

const char *saveToIpx(const uint8_t *address) {
    FILE *file = fopen(kIpxPath, "rb");
    if (file == nullptr) {
        return "5dualwk.ipx not found";
    }
    std::vector<uint8_t> data(kMaxIpxBytes);
    data.resize(fread(data.data(), 1, data.size(), file));
    fclose(file);
    const size_t slot = findSlot(data);
    if (slot == 0) {
        return "5dualwk.ipx has no slot, is it an old one?";
    }
    if (memcmp(&data[slot], address, kAddressBytes) == 0) {
        return "already saved";
    }

    // Only overwrites these 6 bytes; the size of the file doesn't change.
    file = fopen(kIpxPath, "r+b");
    if (file == nullptr) {
        return "can't write to 5dualwk.ipx";
    }
    bool ok = fseek(file, static_cast<long>(slot), SEEK_SET) == 0 &&
              fwrite(address, 1, kAddressBytes, file) == kAddressBytes;
    ok = fflush(file) == 0 && ok;
    ok = fsync(fileno(file)) == 0 && ok;
    ok = fclose(file) == 0 && ok;
    if (!ok) {
        return "WRITING FAILED, copy 5dualwk.ipx to the SD card again";
    }

    // Read it back, since the console loads this file while booting.
    memcpy(&data[slot], address, kAddressBytes);
    std::vector<uint8_t> check(kMaxIpxBytes);
    file = fopen(kIpxPath, "rb");
    if (file == nullptr) {
        return "CHECK FAILED, copy 5dualwk.ipx to the SD card again";
    }
    check.resize(fread(check.data(), 1, check.size(), file));
    fclose(file);
    return check == data ? "saved, used from the next boot" : "CHECK FAILED, copy 5dualwk.ipx to the SD card again";
}
} // namespace

// Uses the async calls with a time limit, so that this can't freeze the console
// if the IOSU plugin doesn't answer.
void IosuStatus::saveGamePad2Address(const uint8_t *address) {
    DebugLog::write("IOSU wake test: GamePad 2's address: %s", saveToIpx(address));
}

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
    DebugLog::write("IOSU wake test: wake took about %d ms", static_cast<int>(status.wakeTicks * 50));
}
