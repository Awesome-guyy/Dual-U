// Records the GamePad-related system calls made by the running application, to
// find out which one precedes a connection loss. Every call is passed through
// unchanged. Nothing is recorded while the debug log is off.
//
// The signatures of most of these functions aren't documented. They only take
// integer and pointer arguments, which the PowerPC ABI passes in up to eight
// registers, so forwarding eight integers forwards whatever was passed.
//
// Firmware update functions are deliberately left alone.

#include "LinkMonitor.hpp"

#include <coreinit/time.h>
#include <wups.h>

namespace {
// Some functions may be called constantly. Log each one at most once a second,
// except that calls slow enough to be suspicious always get their return logged.
constexpr int64_t kRepeatMs = 1000;
constexpr uint32_t kSlowMs = 100;

struct CallTimer {
    CallTimer(const char *name, OSTime &lastLogged, uint32_t arg0, uint32_t arg1)
        : name(name), start(OSGetSystemTime()) {
        logged = lastLogged == 0 || static_cast<int64_t>(OSTicksToMilliseconds(start - lastLogged)) >= kRepeatMs;
        if (logged) {
            lastLogged = start;
            LinkMonitor::noteCall(name, arg0, arg1);
        }
    }

    void finish(uint32_t result) const {
        const auto ms = static_cast<uint32_t>(OSTicksToMilliseconds(OSGetSystemTime() - start));
        if (logged || ms >= kSlowMs) {
            LinkMonitor::noteReturn(name, result, ms);
        }
    }

    const char *name;
    OSTime start;
    bool logged;
};
} // namespace

#define LOG_SYSTEM_CALL(library, name)                                                                   \
    DECL_FUNCTION(uint32_t, name, uint32_t a, uint32_t b, uint32_t c, uint32_t d,                        \
                  uint32_t e, uint32_t f, uint32_t g, uint32_t h) {                                      \
        static OSTime lastLogged = 0;                                                                    \
        const CallTimer timer(#name, lastLogged, a, b);                                                  \
        const uint32_t result = real_##name(a, b, c, d, e, f, g, h);                                     \
        timer.finish(result);                                                                            \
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
LOG_SYSTEM_CALL(WUPS_LOADER_LIBRARY_NN_CCR, CCRSysCaffeineInitializeSettings);
LOG_SYSTEM_CALL(WUPS_LOADER_LIBRARY_NN_CCR, CCRSysCaffeineSetCaffeineSlot);
LOG_SYSTEM_CALL(WUPS_LOADER_LIBRARY_NN_CCR, CCRSysCaffeineSetDRCEnableFlag);
LOG_SYSTEM_CALL(WUPS_LOADER_LIBRARY_NN_CCR, CCRSysCaffeineSetInitialBootFlag);
LOG_SYSTEM_CALL(WUPS_LOADER_LIBRARY_NN_CCR, CCRSysCaffeineSetNotificationReadCount);
LOG_SYSTEM_CALL(WUPS_LOADER_LIBRARY_NN_CCR, CCRSysCaffeineSetNotificationSoundMode);
LOG_SYSTEM_CALL(WUPS_LOADER_LIBRARY_NN_CCR, CCRSysCaffeineDisplayNotification);
LOG_SYSTEM_CALL(WUPS_LOADER_LIBRARY_NN_CCR, CCRSysCaffeineBootCheck);
LOG_SYSTEM_CALL(WUPS_LOADER_LIBRARY_NN_CCR, CCRSysCaffeineGetAppLaunchParam);
LOG_SYSTEM_CALL(WUPS_LOADER_LIBRARY_NN_CCR, CCRSysCaffeineUpdateAbort);
LOG_SYSTEM_CALL(WUPS_LOADER_LIBRARY_NN_CCR, CCRSysInitializeSettings);
LOG_SYSTEM_CALL(WUPS_LOADER_LIBRARY_NN_CCR, CCRSysSetLanguage);
LOG_SYSTEM_CALL(WUPS_LOADER_LIBRARY_NN_CCR, CCRSysSetSystemTime);
LOG_SYSTEM_CALL(WUPS_LOADER_LIBRARY_NN_CCR, CCRSysSetRemoteInfo);
LOG_SYSTEM_CALL(WUPS_LOADER_LIBRARY_NN_CCR, CCRSysSetInitBootFlag);
LOG_SYSTEM_CALL(WUPS_LOADER_LIBRARY_NN_CCR, CCRSysSetVersionCheckFlag);
LOG_SYSTEM_CALL(WUPS_LOADER_LIBRARY_NN_CCR, CCRSysSetVideoQuality);
LOG_SYSTEM_CALL(WUPS_LOADER_LIBRARY_NN_CCR, CCRSysInvalidatePairing);
LOG_SYSTEM_CALL(WUPS_LOADER_LIBRARY_NN_CCR, __CCRSysCaffeineSetEnableFlag);
LOG_SYSTEM_CALL(WUPS_LOADER_LIBRARY_NN_CCR, __CCRSysInitReattach);
LOG_SYSTEM_CALL(WUPS_LOADER_LIBRARY_NN_CCR, __CCRSysWaitReattach);
LOG_SYSTEM_CALL(WUPS_LOADER_LIBRARY_NN_CCR, __CCRSysLanguageUpdate);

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
LOG_SYSTEM_CALL(WUPS_LOADER_LIBRARY_NSYSCCR, CCRCDCCommand);
LOG_SYSTEM_CALL(WUPS_LOADER_LIBRARY_NSYSCCR, CCRCDCSoftwareCaffeineErase);
LOG_SYSTEM_CALL(WUPS_LOADER_LIBRARY_NSYSCCR, CCRCDCSoftwareCaffeineAbort);
LOG_SYSTEM_CALL(WUPS_LOADER_LIBRARY_NSYSCCR, CCRCDCSysDisplayCaffeineNotification);
LOG_SYSTEM_CALL(WUPS_LOADER_LIBRARY_NSYSCCR, CCRCDCSysDrcDisplayMessage);
LOG_SYSTEM_CALL(WUPS_LOADER_LIBRARY_NSYSCCR, CCRCDCSysConsoleShutdownInd);
LOG_SYSTEM_CALL(WUPS_LOADER_LIBRARY_NSYSCCR, CCRCDCSysSetTime);
LOG_SYSTEM_CALL(WUPS_LOADER_LIBRARY_NSYSCCR, CCRCDCSysSetVideoEncodingRate);
LOG_SYSTEM_CALL(WUPS_LOADER_LIBRARY_NSYSCCR, CCRCDCSetWowlSettings);
LOG_SYSTEM_CALL(WUPS_LOADER_LIBRARY_NSYSCCR, CCRCDCSetWlanSettings);
LOG_SYSTEM_CALL(WUPS_LOADER_LIBRARY_NSYSCCR, CCRCDCSetWlanSettingsRuntime);
LOG_SYSTEM_CALL(WUPS_LOADER_LIBRARY_NSYSCCR, CCRCDCPerSetUicConfig);
LOG_SYSTEM_CALL(WUPS_LOADER_LIBRARY_NSYSCCR, CCRCDCPerClearCaffeineSettings);
LOG_SYSTEM_CALL(WUPS_LOADER_LIBRARY_NSYSCCR, CCRCDCSetEepromSettings);
LOG_SYSTEM_CALL(WUPS_LOADER_LIBRARY_NSYSCCR, CCRCDCSetup);
LOG_SYSTEM_CALL(WUPS_LOADER_LIBRARY_NSYSCCR, CCRCDCTeardown);
