// Records the GamePad-related system calls made by the running application, to
// find out which one precedes a connection loss. Every call is passed through
// unchanged. Nothing is recorded while the debug log is off.
//
// The signatures of most of these functions aren't documented. They only take
// integer and pointer arguments, which the PowerPC ABI passes in up to eight
// registers, so forwarding eight integers forwards whatever was passed.

#include "LinkMonitor.hpp"

#include <wups.h>

#define LOG_SYSTEM_CALL(library, name)                                                                   \
    DECL_FUNCTION(uint32_t, name, uint32_t a, uint32_t b, uint32_t c, uint32_t d,                        \
                  uint32_t e, uint32_t f, uint32_t g, uint32_t h) {                                      \
        LinkMonitor::noteCall(#name, a, b);                                                              \
        const uint32_t result = real_##name(a, b, c, d, e, f, g, h);                                     \
        LinkMonitor::noteReturn(#name, result);                                                          \
        return result;                                                                                   \
    }                                                                                                    \
    WUPS_MUST_REPLACE_FOR_PROCESS(name, library, name, WUPS_FP_TARGET_PROCESS_GAME_AND_MENU)

// "Caffeine" is the system's internal name for the Quick Start Menu.
LOG_SYSTEM_CALL(WUPS_LOADER_LIBRARY_NN_CCR, CCRSysCaffeineUpdate);
LOG_SYSTEM_CALL(WUPS_LOADER_LIBRARY_NN_CCR, CCRSysCaffeineUpdateEx);
LOG_SYSTEM_CALL(WUPS_LOADER_LIBRARY_NN_CCR, CCRSysCaffeineSetNotificationInfo);
LOG_SYSTEM_CALL(WUPS_LOADER_LIBRARY_NN_CCR, CCRSysCaffeineSetEnableFlag);
LOG_SYSTEM_CALL(WUPS_LOADER_LIBRARY_NN_CCR, CCRSysCaffeineSyncEnableFlag);
LOG_SYSTEM_CALL(WUPS_LOADER_LIBRARY_NN_CCR, CCRSysDRHReset);
LOG_SYSTEM_CALL(WUPS_LOADER_LIBRARY_NN_CCR, CCRSysDRCShutdown);
LOG_SYSTEM_CALL(WUPS_LOADER_LIBRARY_NN_CCR, CCRSysNeedsDRCFWUpdate);
LOG_SYSTEM_CALL(WUPS_LOADER_LIBRARY_NN_CCR, CCRSysChangeDRCStateForBGUP);
LOG_SYSTEM_CALL(WUPS_LOADER_LIBRARY_NN_CCR, CCRSysWlChannelScan);

LOG_SYSTEM_CALL(WUPS_LOADER_LIBRARY_NSYSCCR, CCRCDCSetMultiDrc);
LOG_SYSTEM_CALL(WUPS_LOADER_LIBRARY_NSYSCCR, CCRCDCSysSetDrcState);
LOG_SYSTEM_CALL(WUPS_LOADER_LIBRARY_NSYSCCR, CCRCDCSysSetDrhState);
LOG_SYSTEM_CALL(WUPS_LOADER_LIBRARY_NSYSCCR, CCRCDCWowlWakeDrc);
LOG_SYSTEM_CALL(WUPS_LOADER_LIBRARY_NSYSCCR, CCRCDCWowlWakeDrcEx);
LOG_SYSTEM_CALL(WUPS_LOADER_LIBRARY_NSYSCCR, CCRCDCSoftwareCaffeineUpdate);
LOG_SYSTEM_CALL(WUPS_LOADER_LIBRARY_NSYSCCR, CCRCDCSoftwareReset);
LOG_SYSTEM_CALL(WUPS_LOADER_LIBRARY_NSYSCCR, CCRCDCSysSetCaffeineNotificationInfo);
LOG_SYSTEM_CALL(WUPS_LOADER_LIBRARY_NSYSCCR, CCRCDCDisassociate);
LOG_SYSTEM_CALL(WUPS_LOADER_LIBRARY_NSYSCCR, CCRCDCSetWlChannelScan);
