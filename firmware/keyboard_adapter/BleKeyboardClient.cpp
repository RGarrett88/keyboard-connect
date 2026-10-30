#include "BleKeyboardClient.h"

BleKeyboardClient::BleKeyboardClient()
    : BLEClientService(BLEUuid(uint16_t(0x1812))),
      protocol(BLEUuid(uint16_t(0x2a4e))), boot_input(BLEUuid(uint16_t(0x2a22))),
      report_map(BLEUuid(uint16_t(0x2a4b))) {}

void BleKeyboardClient::beginClient(ReportCallback callback) {
  BLEClientService::begin();
  report_callback = callback;
  protocol.begin(this);
  boot_input.begin(this);
  boot_input.setNotifyCallback(notification);
  report_map.begin(this);
  for (uint8_t i = 0; i < kMaxReports; ++i) {
    reports[i].uuid = uint16_t(0x2a4d);
    reports[i].begin(this);
    reports[i].setNotifyCallback(notification);
  }
}

bool BleKeyboardClient::selectProtocol(uint8_t mode) {
  if (!protocol.discovered()) return mode == 1; // Report mode is the default.
  if (protocol.properties() & CHR_PROPS_WRITE_WO_RESP) return protocol.write8(mode) == 1;
  if (protocol.properties() & CHR_PROPS_WRITE) return protocol.write8_resp(mode) == 1;
  return false;
}

bool BleKeyboardClient::configure(uint16_t handle) {
  ready = false;
  boot_mode = false;
  memset(enabled, 0, sizeof(enabled));
  for (uint8_t i = 0; i < kMaxReports; ++i) states[i].clear();
  bool service_found = false;
  for (uint8_t attempt = 0; attempt < 3; ++attempt) {
    BLEConnection *connection = Bluefruit.Connection(handle);
    if (!connection || !connection->connected()) return false;
    if (BLEClientService::discover(handle)) { service_found = true; break; }
    delay(200);
  }
  if (!service_found) {
    Serial.println("ERROR\tHID service 0x1812 discovery failed");
    return false;
  }
  BLEClientCharacteristic *all[kMaxReports + 3] = {&protocol, &boot_input, &report_map};
  for (uint8_t i = 0; i < kMaxReports; ++i) all[i + 3] = &reports[i];
  Bluefruit.Discovery.setHandleRange(getHandleRange());
  uint8_t count = Bluefruit.Discovery.discoverCharacteristic(handle, all, kMaxReports + 3);
  Serial.print("INFO\tHID characteristics found: "); Serial.println(count);
  Serial.print("INFO\tBoot input: "); Serial.print(boot_input.discovered() ? "yes" : "no");
  Serial.print("; protocol mode: "); Serial.print(protocol.discovered() ? "yes" : "no");
  Serial.print("; report map: "); Serial.println(report_map.discovered() ? "yes" : "no");

  // Boot output is deliberately optional: receiving keys does not require it.
  if (boot_input.discovered() && protocol.discovered() &&
      (boot_input.properties() & CHR_PROPS_NOTIFY) && selectProtocol(0)) {
    boot_mode = true;
    if (boot_input.enableNotify()) {
      ready = true;
      Serial.println("INFO\tUsing boot keyboard input");
      return true;
    }
    boot_mode = false;
  }

  if (!report_map.discovered()) {
    Serial.println("ERROR\tKeyboard has neither usable boot input nor a HID report map");
    return false;
  }
  uint16_t map_length = report_map.read(map_buffer, sizeof(map_buffer));
  Serial.print("INFO\tHID report map bytes: "); Serial.println(map_length);
  if (!map_length || map_length == sizeof(map_buffer) || !parser.parse(map_buffer, map_length)) {
    Serial.println("ERROR\tCannot read or parse this keyboard's HID report map");
    return false;
  }
  if (!selectProtocol(1)) {
    Serial.println("ERROR\tCould not select HID report protocol");
    return false;
  }
  uint8_t subscribed = 0;
  for (uint8_t i = 0; i < kMaxReports; ++i) {
    if (!reports[i].discovered() || !(reports[i].properties() & CHR_PROPS_NOTIFY)) continue;
    uint16_t first = reports[i].valueHandle() + 1;
    uint16_t last = getHandleRange().end_handle;
    for (uint8_t j = 0; j < kMaxReports; ++j) {
      if (reports[j].discovered() && reports[j].valueHandle() > reports[i].valueHandle() &&
          reports[j].valueHandle() - 1 < last) last = reports[j].valueHandle() - 1;
    }
    uint8_t reference[2] = {};
    // ATT Read By Type also reads descriptors. Bound the lookup to this Report.
    uint16_t length = first <= last ? Bluefruit.Gatt.readCharByUuid(
        handle, BLEUuid(uint16_t(0x2908)), reference, sizeof(reference), first, last) : 0;
    Serial.print("INFO\tReport handle "); Serial.print(reports[i].valueHandle());
    Serial.print("; reference bytes "); Serial.print(length);
    Serial.print("; ID "); Serial.print(reference[0]);
    Serial.print("; type "); Serial.println(reference[1]);
    if (length != 2 || reference[1] != 1 || !parser.hasKeyboardReport(reference[0])) continue;
    report_ids[i] = reference[0];
    enabled[i] = reports[i].enableNotify();
    if (enabled[i]) ++subscribed;
  }
  if (!subscribed) {
    Serial.println("ERROR\tNo keyboard input Report could be subscribed");
    return false;
  }
  Serial.print("INFO\tUsing HID report protocol; keyboard inputs: "); Serial.println(subscribed);
  ready = true;
  return true;
}

void BleKeyboardClient::notification(BLEClientCharacteristic *characteristic,
                                     uint8_t *data, uint16_t length) {
  BleKeyboardClient &client = static_cast<BleKeyboardClient &>(characteristic->parentService());
  if (!client.ready || !client.report_callback) return;
  hid_keyboard_report_t report = {};
  if (client.boot_mode) {
    if (characteristic != &client.boot_input || length != sizeof(report)) return;
    memcpy(&report, data, sizeof(report));
  } else {
    bool decoded = false;
    for (uint8_t i = 0; i < kMaxReports; ++i) {
      if (characteristic == &client.reports[i] && client.enabled[i]) {
        decoded = client.parser.decode(client.report_ids[i], data, length, client.states[i]);
        break;
      }
    }
    if (!decoded) return;
    KeyboardState merged = {};
    for (uint8_t i = 0; i < kMaxReports; ++i) if (client.enabled[i]) merged.merge(client.states[i]);
    merged.bootReport(report.modifier, report.keycode);
  }
  client.report_callback(&report);
}
