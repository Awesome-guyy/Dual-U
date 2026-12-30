// EXPERIMENTAL. SD CARD ONLY, NEVER COPY THIS PLUGIN TO THE SLC.
//
// Stroopwafel (IOSU) plugin that allows two GamePads early in boot, before Aroma
// and the Dual U plugin load. It sends the same message as the system library
// function CCRCDCSetMultiDrc(2). It patches nothing and writes to no storage.
//
// Built as 5dualu.ipx, or with WAKE_GAMEPADS defined as 5dualwk.ipx, which also
// tries to turn the GamePads on, and reports what happened to the Dual U plugin.

#include <stdbool.h>
#include <string.h>
#include <wafel/dynamic.h>
#include <wafel/ios/memory.h>
#include <wafel/ios/svc.h>
#include <wafel/ios/thread.h>
#include <wafel/utils.h>

// Message layout as recorded from nsysccr on a console: 296 bytes, all zero
// except for the big-endian destination and the payload.
#define MESSAGE_SIZE   296
#define OFFSET_DESTINATION 0x14
#define OFFSET_COUNT       0x18
#define OFFSET_PAYLOAD     0x18

// The console's GamePad chip. 2 and 3 are the first and second GamePad.
#define DESTINATION_DRH    1
#define DEVICE_GAMEPAD_2   3

#define REQUEST_SET_MULTI_DRC 0xD3
#define REQUEST_GET_MULTI_DRC 0xD4

#define GAMEPADS 2

#define IPC_HEAP     0xCAFF
#define STACK_SIZE   0x1000
#define RETRY_MS     250
#define MAX_RETRIES  120 // 30 seconds
// The GamePad chip may still be starting when it first answers, so check a few
// more times that it kept the setting. This must stay short: the Dual U plugin
// sets the count back to 1 later if it is turned off.
#define RECHECK_MS   500
#define RECHECKS     6

static u8 thread_stack[STACK_SIZE] __attribute__((aligned(0x20)));

#ifdef WAKE_GAMEPADS
#define REQUEST_WOWL_WAKE_DRC 0xD1
#define REQUEST_GET_STATION_ID 0xD5
#define REQUEST_GET_NETWORK_FILTER 0x68
// CCRCDCWowlWakeDrcArg: 6 undocumented bytes, assumed to be the wireless address
// of the GamePad, then the state to wake up in.
#define ADDRESS_SIZE    6
#define WAKE_ARG_STATE  6
#define WAKE_STATE_ACTIVE 1

#define STATUS_DEVICE   "/dev/dualu"
#define STATUS_REQUEST  1
#define STATUS_MAGIC    0x44555732 // "DUW2"

enum {
    STAGE_WAITING_FOR_DRIVER = 1,
    STAGE_COUNT_SET = 2,
    STAGE_WAKE_SENT = 3, // stays here if the wake request never returns
    STAGE_DONE = 4,
    STAGE_GAVE_UP = 5,
    STAGE_READING_STATION_ID = 6,
    STAGE_READING_FILTER = 7,
    STAGE_NO_ADDRESS = 8, // wake not sent
};

// Keep in sync with src/plugin/IosuStatus.cpp.
#define STATION_SIZE 16
#define FILTER_SIZE  272
static volatile struct {
    u32 magic;
    u32 stage;
    s32 retries;
    s32 open_result;
    s32 count_before;
    s32 set_result; // 1 if the count was already right
    s32 count_before_wake;
    s32 wake_result;
    s32 count_after;
    s32 station_result;
    s32 filter_result;
    u8 station[STATION_SIZE];
    u8 filter[FILTER_SIZE];
} status = {STATUS_MAGIC, STAGE_WAITING_FOR_DRIVER, 0, 0, 0, 1, 0, 0, 0, 0, 0, {0}, {0}};

static u8 status_stack[STACK_SIZE] __attribute__((aligned(0x20)));
static u32 status_queue[8];
#endif

static void prepare(u8 *message, u8 count)
{
    memset(message, 0, MESSAGE_SIZE);
    message[OFFSET_DESTINATION + 3] = DESTINATION_DRH;
    message[OFFSET_COUNT] = count;
}

static int set_count(int fd, u8 *message, iovec_s *vec, u8 count)
{
    prepare(message, count);
    memset(vec, 0, 2 * sizeof(*vec));
    vec[0].ptr = message;
    vec[0].len = MESSAGE_SIZE;
    return iosIoctlv(fd, REQUEST_SET_MULTI_DRC, 1, 0, vec);
}

// Returns the count, or a negative error.
static int get_count(int fd, u8 *message, iovec_s *vec)
{
    prepare(message, 0);
    memset(vec, 0, 2 * sizeof(*vec));
    // The system library passes the same buffer as input and output.
    vec[0].ptr = message;
    vec[0].len = MESSAGE_SIZE;
    vec[1].ptr = message;
    vec[1].len = MESSAGE_SIZE;
    int ret = iosIoctlv(fd, REQUEST_GET_MULTI_DRC, 1, 1, vec);
    return ret < 0 ? ret : message[OFFSET_COUNT];
}

#ifndef WAKE_GAMEPADS
static void allow_two_gamepads(u8 *message, iovec_s *vec)
{
    int fd = -1;
    int count = -1;
    int retries = 0;

    // The driver isn't there yet when this starts.
    for (; retries < MAX_RETRIES; retries++) {
        if (fd < 0) {
            fd = iosOpen("/dev/ccr_cdc", 0);
        }
        if (fd >= 0) {
            count = get_count(fd, message, vec);
            if (count >= 0) {
                break;
            }
        }
        msleep(RETRY_MS);
    }
    debug_printf("dualu: fd %d, count %d after %d retries\n", fd, count, retries);

    if (count >= 0) {
        for (int i = 0; i <= RECHECKS; i++) {
            // Setting it again when it is already right may interrupt the link.
            if (count >= 0 && count != GAMEPADS) {
                int ret = set_count(fd, message, vec, GAMEPADS);
                debug_printf("dualu: count was %d, set %d -> %d\n", count, GAMEPADS, ret);
            }
            if (i < RECHECKS) {
                msleep(RECHECK_MS);
                count = get_count(fd, message, vec);
            }
        }
    }

    if (fd >= 0) {
        iosClose(fd);
    }
}

#endif

#ifdef WAKE_GAMEPADS
// Sends a request that only reads, to the GamePad chip, and keeps the reply.
static int read_info(int fd, u8 *message, iovec_s *vec, u32 request, u8 argument, volatile u8 *reply, u32 size)
{
    prepare(message, argument);
    memset(vec, 0, 2 * sizeof(*vec));
    vec[0].ptr = message;
    vec[0].len = MESSAGE_SIZE;
    vec[1].ptr = message;
    vec[1].len = MESSAGE_SIZE;
    int ret = iosIoctlv(fd, request, 1, 1, vec);
    if (ret >= 0) {
        for (u32 i = 0; i < size; i++) {
            reply[i] = message[OFFSET_PAYLOAD + i];
        }
    }
    return ret;
}

// Finds the address in the station ID reply: either after the device number,
// like in the reply to CCRCDCGetMacAddress, or right at the start.
static bool find_address(u8 *address)
{
    if (status.station_result < 0) {
        return false;
    }
    int start = status.station[0] == DEVICE_GAMEPAD_2 ? 1 : 0;
    u8 any = 0;
    u8 all = 0xFF;
    for (int i = 0; i < ADDRESS_SIZE; i++) {
        address[i] = status.station[start + i];
        any |= address[i];
        all &= address[i];
    }
    // Bit 0 of the first byte marks group addresses, which no GamePad has.
    return any != 0 && all != 0xFF && !(address[0] & 1);
}

static void wake_gamepads(u8 *message, iovec_s *vec)
{
    int fd = -1;
    int count = -1;
    for (; status.retries < MAX_RETRIES; status.retries++) {
        if (fd < 0) {
            fd = iosOpen("/dev/ccr_cdc", 0);
            status.open_result = fd;
        }
        if (fd >= 0) {
            count = get_count(fd, message, vec);
            status.count_before = count;
            if (count >= 0) {
                break;
            }
        }
        msleep(RETRY_MS);
    }
    if (count < 0) {
        status.stage = STAGE_GAVE_UP;
        if (fd >= 0) {
            iosClose(fd);
        }
        return;
    }

    // The chip has to allow two GamePads before it can wake the second one.
    for (int i = 0; i < 2; i++) {
        if (count >= 0 && count != GAMEPADS) {
            status.set_result = set_count(fd, message, vec, GAMEPADS);
        }
        status.stage = STAGE_COUNT_SET;
        msleep(RECHECK_MS);
        count = get_count(fd, message, vec);
    }
    status.count_before_wake = count;

    status.stage = STAGE_READING_STATION_ID;
    status.station_result = read_info(fd, message, vec, REQUEST_GET_STATION_ID, DEVICE_GAMEPAD_2, status.station, STATION_SIZE);
    // Not used here, but shows whether the address could come from there instead.
    status.stage = STAGE_READING_FILTER;
    status.filter_result = read_info(fd, message, vec, REQUEST_GET_NETWORK_FILTER, 0, status.filter, FILTER_SIZE);

    u8 address[ADDRESS_SIZE];
    if (count != GAMEPADS) {
        status.stage = STAGE_GAVE_UP;
    } else if (!find_address(address)) {
        status.stage = STAGE_NO_ADDRESS;
    } else {
        // Only ever sent once per boot.
        prepare(message, 0);
        memcpy(&message[OFFSET_PAYLOAD], address, ADDRESS_SIZE);
        message[OFFSET_PAYLOAD + WAKE_ARG_STATE] = WAKE_STATE_ACTIVE;
        memset(vec, 0, 2 * sizeof(*vec));
        vec[0].ptr = message;
        vec[0].len = MESSAGE_SIZE;
        status.stage = STAGE_WAKE_SENT;
        status.wake_result = iosIoctlv(fd, REQUEST_WOWL_WAKE_DRC, 1, 0, vec);
        status.count_after = get_count(fd, message, vec);
        status.stage = STAGE_DONE;
    }
    iosClose(fd);
}

// Lets the Dual U plugin read the status. Separate from the thread above, so it
// still answers if the wake request never returns.
static u32 status_thread(void *arg)
{
    (void) arg;
    int queue = iosCreateMessageQueue(status_queue, sizeof(status_queue) / sizeof(status_queue[0]));
    if (queue < 0) {
        return 0;
    }
    if (iosRegisterResourceManager(STATUS_DEVICE, queue) != 0) {
        iosDestroyMessageQueue(queue);
        return 0;
    }
    for (;;) {
        ipcmessage *request;
        if (iosReceiveMessage(queue, &request, 0) < 0) {
            msleep(10);
            continue;
        }
        int result = IOS_ERROR_INVALID_ARG;
        switch (request->command) {
            case IOS_OPEN:
            case IOS_CLOSE:
            case IOS_SUSPEND:
            case IOS_RESUME:
                result = 0;
                break;
            case IOS_IOCTL:
                if (request->ioctl.command == STATUS_REQUEST && request->ioctl.buffer_io &&
                    request->ioctl.length_io >= sizeof(status)) {
                    memcpy(request->ioctl.buffer_io, (const void *) &status, sizeof(status));
                    result = 0;
                }
                break;
            default:
                break;
        }
        iosResourceReply(request, result);
    }
}
#endif

static u32 dualu_thread(void *arg)
{
    (void) arg;
    u8 *message = iosAllocAligned(IPC_HEAP, MESSAGE_SIZE, 0x40);
    iovec_s *vec = iosAllocAligned(IPC_HEAP, 2 * sizeof(iovec_s), 0x40);
    if (message && vec) {
#ifdef WAKE_GAMEPADS
        wake_gamepads(message, vec);
#else
        allow_two_gamepads(message, vec);
#endif
    }
    if (vec) {
        iosFree(IPC_HEAP, vec);
    }
    if (message) {
        iosFree(IPC_HEAP, message);
    }
    return 0;
}

// Runs before everything else, in kernel mode. Nothing to do here.
__attribute__((target("arm")))
void kern_main()
{
}

// Stroopwafel fills these in while booting and leaves those that it doesn't have
// at 0. Calling one of those would crash the console, so check all of them.
static bool has_all_functions(void)
{
#ifdef WAKE_GAMEPADS
    if (!(iosCreateMessageQueue && iosDestroyMessageQueue && iosReceiveMessage &&
          iosRegisterResourceManager && iosResourceReply)) {
        return false;
    }
#endif
    return iosOpen && iosClose && iosIoctlv && iosAllocAligned && iosFree &&
           iosCreateThread && iosStartThread && msleep && debug_printf;
}

// Runs before MCP's main thread and must return, so do the work in a thread.
void mcp_main()
{
    if (!has_all_functions()) {
        return;
    }
    int thread = iosCreateThread(dualu_thread, NULL, (u32 *) (thread_stack + STACK_SIZE), STACK_SIZE, 0x78, 1);
    if (thread >= 0) {
        iosStartThread(thread);
    }

#ifdef WAKE_GAMEPADS
    thread = iosCreateThread(status_thread, NULL, (u32 *) (status_stack + STACK_SIZE), STACK_SIZE, 0x78, 1);
    if (thread >= 0) {
        iosStartThread(thread);
    }
#endif
}
