// EXPERIMENTAL. SD CARD ONLY, NEVER COPY THIS PLUGIN TO THE SLC.
//
// Stroopwafel (IOSU) plugin that allows two GamePads early in boot, before Aroma
// and the Dual U plugin load. It sends the same message as the system library
// function CCRCDCSetMultiDrc(2). It patches nothing and writes to no storage.

#include <stdbool.h>
#include <string.h>
#include <wafel/dynamic.h>
#include <wafel/ios/memory.h>
#include <wafel/ios/svc.h>
#include <wafel/ios/thread.h>
#include <wafel/utils.h>

// Message layout as recorded from CCRCDCSetMultiDrc on a console: 296 bytes, all
// zero except for the big-endian payload length and the payload itself.
#define MESSAGE_SIZE   296
#define OFFSET_LENGTH  0x14
#define OFFSET_COUNT   0x18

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

static void prepare(u8 *message, u8 count)
{
    memset(message, 0, MESSAGE_SIZE);
    message[OFFSET_LENGTH + 3] = 1;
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

static u32 dualu_thread(void *arg)
{
    (void) arg;
    u8 *message = iosAllocAligned(IPC_HEAP, MESSAGE_SIZE, 0x40);
    iovec_s *vec = iosAllocAligned(IPC_HEAP, 2 * sizeof(iovec_s), 0x40);
    if (message && vec) {
        allow_two_gamepads(message, vec);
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
}
