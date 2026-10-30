#pragma once

#include <bluefruit.h>
#include "HidKeyboardParser.h"

class BleKeyboardClient : public BLEClientService {
 public:
  typedef void (*ReportCallback)(hid_keyboard_report_t *report);
  BleKeyboardClient();
  void beginClient(ReportCallback callback);
  bool configure(uint16_t handle);
  void stop() { ready = false; }

 private:
  static const uint8_t kMaxReports = 16;
  BLEClientCharacteristic protocol, boot_input, report_map, reports[kMaxReports];
  HidKeyboardParser parser;
  uint8_t map_buffer[1024];
  uint8_t report_ids[kMaxReports];
  bool enabled[kMaxReports];
  KeyboardState states[kMaxReports];
  ReportCallback report_callback = nullptr;
  volatile bool ready = false;
  bool boot_mode = false;
  static void notification(BLEClientCharacteristic *characteristic, uint8_t *data, uint16_t length);
  bool selectProtocol(uint8_t mode);
};
