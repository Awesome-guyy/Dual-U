#include "CcrTrace.hpp"
#include "DebugLog.hpp"

#include <algorithm>
#include <coreinit/ios.h>
#include <coreinit/thread.h>
#include <cstdio>
#include <cstring>
#include <wups.h>

namespace {
constexpr uint32_t kMaxMessages = 4;
constexpr uint32_t kMaxVecs = 2;
// The messages seen so far are 296 bytes.
constexpr uint32_t kMaxBytes = 320;
constexpr uint32_t kRowBytes = 16;
constexpr uint32_t kAddressBytes = 6;

struct Buffer {
    uint32_t len;
    bool present;
    uint8_t before[kMaxBytes];
    uint8_t after[kMaxBytes];
};

struct Message {
    const char *function;
    int32_t handle;
    uint32_t request;
    uint32_t numIn;
    uint32_t numOut;
    int32_t result;
    bool finished; // false for async calls: "after" isn't known
    Buffer buffers[kMaxVecs];
};

// Only the thread that made the Scope is recorded, so no locking is needed.
OSThread *volatile sThread = nullptr;
Message sMessages[kMaxMessages];
uint32_t sCount = 0;

Message *begin(const char *function, int32_t handle, uint32_t request, uint32_t numIn, uint32_t numOut) {
    if (sThread == nullptr || OSGetCurrentThread() != sThread || sCount >= kMaxMessages) {
        return nullptr;
    }
    Message &message = sMessages[sCount++];
    message = {};
    message.function = function;
    message.handle = handle;
    message.request = request;
    message.numIn = numIn;
    message.numOut = numOut;
    return &message;
}

void copyBytes(uint8_t *dest, const void *src, uint32_t len) {
    if (src != nullptr) {
        memcpy(dest, src, std::min(len, kMaxBytes));
    }
}

void before(Message *message, uint32_t index, const void *data, uint32_t len) {
    if (message != nullptr && index < kMaxVecs) {
        message->buffers[index].len = len;
        message->buffers[index].present = data != nullptr;
        copyBytes(message->buffers[index].before, data, len);
    }
}

void after(Message *message, uint32_t index, const void *data, uint32_t len) {
    if (message != nullptr && index < kMaxVecs) {
        copyBytes(message->buffers[index].after, data, len);
    }
}

void hideAddress(uint8_t *bytes, uint32_t len, const uint8_t *address) {
    static constexpr uint8_t kNone[kAddressBytes] = {};
    if (address == nullptr || memcmp(address, kNone, kAddressBytes) == 0) {
        return;
    }
    len = std::min(len, kMaxBytes);
    for (uint32_t i = 0; i + kAddressBytes <= len; i++) {
        if (memcmp(bytes + i, address, kAddressBytes) == 0) {
            memset(bytes + i, 0xAA, kAddressBytes);
        }
    }
}

// Writes the rows that aren't all zero.
void writeRows(const char *label, const uint8_t *bytes, uint32_t len) {
    len = std::min(len, kMaxBytes);
    bool any = false;
    for (uint32_t row = 0; row < len; row += kRowBytes) {
        const uint32_t rowLen = std::min(kRowBytes, len - row);
        char hex[kRowBytes * 2 + 1] = {};
        bool nonZero = false;
        for (uint32_t i = 0; i < rowLen; i++) {
            snprintf(hex + i * 2, 3, "%02X", bytes[row + i]);
            nonZero |= bytes[row + i] != 0;
        }
        if (nonZero) {
            DebugLog::write("TRACE     %s +0x%03X: %s", label, static_cast<unsigned>(row), hex);
            any = true;
        }
    }
    if (!any) {
        DebugLog::write("TRACE     %s: all zero", label);
    }
}
} // namespace

CcrTrace::Scope::Scope(const uint8_t *address) : mAddress(address) {
    sCount = 0;
    if (DebugLog::isEnabled()) {
        sThread = OSGetCurrentThread();
    }
}

CcrTrace::Scope::~Scope() {
    // Stop first: writing the log makes IOS calls of its own.
    sThread = nullptr;
    for (uint32_t i = 0; i < sCount; i++) {
        Message &message = sMessages[i];
        DebugLog::write("TRACE %s handle=%d request=0x%X in=%u out=%u -> %d%s",
                        message.function,
                        static_cast<int>(message.handle),
                        static_cast<unsigned>(message.request),
                        static_cast<unsigned>(message.numIn),
                        static_cast<unsigned>(message.numOut),
                        static_cast<int>(message.result),
                        message.finished ? "" : " (async)");
        for (uint32_t j = 0; j < std::min(message.numIn + message.numOut, kMaxVecs); j++) {
            Buffer &buffer = message.buffers[j];
            hideAddress(buffer.before, buffer.len, mAddress);
            hideAddress(buffer.after, buffer.len, mAddress);
            DebugLog::write("TRACE   %s %u: len=%u%s",
                            j < message.numIn ? "in" : "out",
                            static_cast<unsigned>(j),
                            static_cast<unsigned>(buffer.len),
                            buffer.present ? "" : " (null)");
            writeRows("before", buffer.before, buffer.len);
            if (message.finished) {
                writeRows("after ", buffer.after, buffer.len);
            }
        }
    }
    sCount = 0;
}

DECL_FUNCTION(IOSError, IOS_Ioctlv, IOSHandle handle, uint32_t request, uint32_t numIn, uint32_t numOut, IOSVec *vec) {
    Message *message = begin("IOS_Ioctlv", handle, request, numIn, numOut);
    const uint32_t count = (message != nullptr && vec != nullptr) ? std::min(numIn + numOut, kMaxVecs) : 0;
    for (uint32_t i = 0; i < count; i++) {
        before(message, i, vec[i].vaddr, vec[i].len);
    }
    const IOSError result = real_IOS_Ioctlv(handle, request, numIn, numOut, vec);
    for (uint32_t i = 0; i < count; i++) {
        after(message, i, vec[i].vaddr, vec[i].len);
    }
    if (message != nullptr) {
        message->result = result;
        message->finished = true;
    }
    return result;
}
WUPS_MUST_REPLACE_FOR_PROCESS(IOS_Ioctlv, WUPS_LOADER_LIBRARY_COREINIT, IOS_Ioctlv, WUPS_FP_TARGET_PROCESS_GAME_AND_MENU);

DECL_FUNCTION(IOSError, IOS_IoctlvAsync, IOSHandle handle, uint32_t request, uint32_t numIn, uint32_t numOut,
              IOSVec *vec, IOSAsyncCallbackFn callback, void *context) {
    Message *message = begin("IOS_IoctlvAsync", handle, request, numIn, numOut);
    const uint32_t count = (message != nullptr && vec != nullptr) ? std::min(numIn + numOut, kMaxVecs) : 0;
    for (uint32_t i = 0; i < count; i++) {
        before(message, i, vec[i].vaddr, vec[i].len);
    }
    const IOSError result = real_IOS_IoctlvAsync(handle, request, numIn, numOut, vec, callback, context);
    if (message != nullptr) {
        message->result = result;
    }
    return result;
}
WUPS_MUST_REPLACE_FOR_PROCESS(IOS_IoctlvAsync, WUPS_LOADER_LIBRARY_COREINIT, IOS_IoctlvAsync, WUPS_FP_TARGET_PROCESS_GAME_AND_MENU);

DECL_FUNCTION(IOSError, IOS_Ioctl, IOSHandle handle, uint32_t request, void *inBuf, uint32_t inLen, void *outBuf, uint32_t outLen) {
    Message *message = begin("IOS_Ioctl", handle, request, 1, 1);
    before(message, 0, inBuf, inLen);
    before(message, 1, outBuf, outLen);
    const IOSError result = real_IOS_Ioctl(handle, request, inBuf, inLen, outBuf, outLen);
    after(message, 0, inBuf, inLen);
    after(message, 1, outBuf, outLen);
    if (message != nullptr) {
        message->result = result;
        message->finished = true;
    }
    return result;
}
WUPS_MUST_REPLACE_FOR_PROCESS(IOS_Ioctl, WUPS_LOADER_LIBRARY_COREINIT, IOS_Ioctl, WUPS_FP_TARGET_PROCESS_GAME_AND_MENU);
