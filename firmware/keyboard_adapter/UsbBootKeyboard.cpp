#include "UsbBootKeyboard.h"
#include "UsbKeyboardState.h"
#include "UsbEnumerationTrace.h"
#include "device/dcd.h"
#include <FreeRTOS.h>
#include <task.h>
#include <Arduino.h>

static UsbKeyboardState state;
static UsbEnumerationTrace enumeration;
static volatile uint32_t last_completed_at = 0;
static volatile bool have_completed_report = false;

const uint8_t UsbBootKeyboard::report_descriptor[] = { TUD_HID_REPORT_DESC_KEYBOARD() };

uint16_t UsbBootKeyboard::getInterfaceDescriptor(uint8_t number, uint8_t *buffer, uint16_t capacity) {
  const uint8_t descriptor[] = {
    TUD_HID_DESCRIPTOR(number, 0, HID_ITF_PROTOCOL_KEYBOARD, sizeof(report_descriptor), 0x80, 8, 10)
  };
  if (buffer) {
    if (capacity < sizeof(descriptor)) return 0;
    memcpy(buffer, descriptor, sizeof(descriptor));
  }
  return sizeof(descriptor);
}

void UsbBootKeyboard::configure() {
  setBootProtocol(HID_ITF_PROTOCOL_KEYBOARD);
  setPollInterval(10);
  setReportDescriptor(report_descriptor, sizeof(report_descriptor));
  setStringDescriptor("XIAO BLE Keyboard");
  setReportCallback(getReport, setReport);
}

uint16_t UsbBootKeyboard::getReport(uint8_t id, hid_report_type_t type,
                                    uint8_t *buffer, uint16_t requested) {
  taskENTER_CRITICAL();
  uint16_t length = state.getReport(id, uint8_t(type), buffer, requested);
  taskEXIT_CRITICAL();
  return length;
}

void UsbBootKeyboard::setReport(uint8_t id, hid_report_type_t type,
                                const uint8_t *buffer, uint16_t length) {
  taskENTER_CRITICAL();
  state.setReport(id, uint8_t(type), buffer, length);
  taskEXIT_CRITICAL();
}

bool UsbBootKeyboard::sendKeyboard(hid_keyboard_report_t report, uint32_t now) {
  report.reserved = 0;
  if (!sendReport(0, &report, sizeof(report))) return false;
  taskENTER_CRITICAL();
  state.sent(&report, now);
  taskEXIT_CRITICAL();
  return true;
}

bool UsbBootKeyboard::idleDue(uint32_t now) const {
  taskENTER_CRITICAL();
  bool due = state.idleDue(now);
  taskEXIT_CRITICAL();
  return due;
}

void UsbBootKeyboard::copyCurrentReport(hid_keyboard_report_t &report) const {
  taskENTER_CRITICAL();
  state.copyInput(&report);
  taskEXIT_CRITICAL();
}

bool UsbBootKeyboard::reportCompletedRecently(uint32_t now) const {
  return have_completed_report && uint32_t(now - last_completed_at) < 120;
}

uint8_t UsbBootKeyboard::enumerationPulseCount() const {
  taskENTER_CRITICAL();
  if (NRF_USBD->USBADDR != 0) enumeration.addressAssigned();
  uint8_t count = enumeration.redPulseCount();
  taskEXIT_CRITICAL();
  return count;
}

extern "C" void dcd_edpt0_status_complete(uint8_t rhport, const tusb_control_request_t *request) {
  (void)rhport;
  taskENTER_CRITICAL();
  enumeration.controlComplete(request->bmRequestType, request->bRequest, request->wValue);
  taskEXIT_CRITICAL();
}

extern "C" void tud_hid_report_complete_cb(uint8_t instance, const uint8_t *report, uint8_t length) {
  (void)report;
  if (instance == 0 && length == sizeof(hid_keyboard_report_t)) {
    last_completed_at = millis();
    have_completed_report = true;
  }
}

extern "C" bool tud_hid_set_idle_cb(uint8_t instance, uint8_t rate) {
  if (instance != 0) return false;
  taskENTER_CRITICAL();
  state.setIdle(rate);
  taskEXIT_CRITICAL();
  return true;
}
