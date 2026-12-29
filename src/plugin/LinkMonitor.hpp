#pragma once

#include <cstdint>
#include <vpad/input.h>

// Tracks whether each GamePad is connected, judging by the results of ordinary
// VPADRead calls, and reports changes to the debug log if that is on.
//
// VPADRead may run in a sampling callback, where file I/O isn't allowed, so
// onRead() only queues events. flush() writes them, and must be called from a
// regular thread.
namespace LinkMonitor {
void onRead(VPADChan chan, const VPADStatus *status, int32_t readCount, VPADReadError error);
// True if GamePad 2 hasn't been read for a while, so its state is unknown.
bool needsGamePad2Read();
// True only if recent reads show that GamePad 2 isn't there. False if nobody
// is reading it, since its state is unknown then.
bool isGamePad2Absent();

// Things that may explain a drop; their age is logged with it.
void noteGamePadCountSet();
void noteGamePad2VideoCopy();

void flush();
// Logs and resets the number of drops since the last call.
void writeSummary(bool gamePad2Checked);
} // namespace LinkMonitor
