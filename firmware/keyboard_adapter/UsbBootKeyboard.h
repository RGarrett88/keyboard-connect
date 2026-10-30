#pragma once
#include <Adafruit_TinyUSB.h>

// A boot keyboard has an eight-byte interrupt input report and no report ID.
// Keep the endpoint packet size small for simple embedded USB hosts.
class UsbBootKeyboard : public Adafruit_USBD_HID {
 public:
  virtual uint16_t getInterfaceDescriptor(uint8_t number, uint8_t *buffer, uint16_t capacity);
  void configure();
  bool sendKeyboard(hid_keyboard_report_t report, uint32_t now);
  bool idleDue(uint32_t now) const;
  void copyCurrentReport(hid_keyboard_report_t &report) const;
  bool reportCompletedRecently(uint32_t now) const;
  uint8_t enumerationPulseCount() const;

 private:
  static const uint8_t report_descriptor[];
  static uint16_t getReport(uint8_t id, hid_report_type_t type, uint8_t *buffer, uint16_t requested);
  static void setReport(uint8_t id, hid_report_type_t type, const uint8_t *buffer, uint16_t length);
};
