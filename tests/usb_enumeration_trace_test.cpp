#include "../firmware/keyboard_adapter/UsbEnumerationTrace.h"
#include <assert.h>
#include <stdio.h>

int main() {
  UsbEnumerationTrace trace;
  assert(trace.stage() == 0 && trace.redPulseCount() == 1);
  trace.controlComplete(0xa1, 6, 0x0100); // Class request, not a descriptor read.
  assert(trace.stage() == 0);
  trace.controlComplete(0x80, 6, 0x0100);
  assert(trace.stage() == 1 && trace.redPulseCount() == 2);
  trace.addressAssigned(); // Nordic hardware handles SET_ADDRESS automatically.
  assert(trace.stage() == 2 && trace.redPulseCount() == 3);
  trace.controlComplete(0x80, 6, 0x0200);
  assert(trace.stage() == 3 && trace.redPulseCount() == 4);
  trace.controlComplete(0x80, 6, 0x0300); // String descriptor doesn't regress state.
  trace.controlComplete(0x80, 6, 0x0100); // Host retries from the beginning.
  trace.addressAssigned();
  assert(trace.stage() == 3);
  trace.controlComplete(0, 9, 1);
  assert(trace.stage() == 4 && trace.redPulseCount() == 5);
  trace.controlComplete(0, 9, 0); // Unconfigure, preserving earlier progress.
  assert(trace.stage() == 4);
  UsbEnumerationTrace direct;
  direct.controlComplete(0, 5, 5);
  assert(direct.stage() == 2);
  puts("PASS: enumeration stage tracking, Nordic address assignment, host retries, class requests, unconfiguration");
}
