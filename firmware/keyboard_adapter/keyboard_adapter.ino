#include <bluefruit.h>
#include <Adafruit_TinyUSB.h>
#include <FreeRTOS.h>
#include <queue.h>
#include "BleKeyboardClient.h"
#include "RememberedKeyboard.h"
#include "UsbBootKeyboard.h"

#ifndef KEYBOARD_ADAPTER_KEYBOARD_ONLY
#define KEYBOARD_ADAPTER_KEYBOARD_ONLY 0
#endif
#ifndef KEYBOARD_ADAPTER_LEGACY_CONTROL
#define KEYBOARD_ADAPTER_LEGACY_CONTROL 0
#endif
#if KEYBOARD_ADAPTER_LEGACY_CONTROL
static_assert(CFG_TUD_ENDPOINT0_SIZE == 8, "Legacy build requires eight-byte EP0 in all USB translation units");
#endif

// BLE HID over GATT -> USB HID keyboard + USB CDC control.
// One keyboard connection is supported. The browser UI talks to Serial CDC.

static UsbBootKeyboard usb_hid;
static BleKeyboardClient ble_hid;
static RememberedKeyboard remembered_keyboard;
static QueueHandle_t report_queue;
static QueueHandle_t discovery_queue;

struct FoundDevice {
  ble_gap_addr_t address;
  char name[32];
  int8_t rssi;
};

static FoundDevice devices[32];
static uint8_t device_count = 0;
static int target_index = -1;
static uint16_t connection_handle = BLE_CONN_HANDLE_INVALID;
static volatile int pair_decision = -1;
static char command[64];
static uint8_t command_length = 0;
static bool have_pending_report = false;
static hid_keyboard_report_t pending_report = {};
static volatile bool release_requested = false;
static volatile bool keyboard_ready = false;
static volatile bool auto_reconnect = false;
static volatile bool connection_pending = false;
static volatile bool link_secured = false;
static bool pairing_requested = false;
static volatile bool retry_scan = false;
static uint32_t connection_started_at = 0;
static uint32_t next_connect_at = 0;

static void update_status_led() {
  static uint32_t last_update = 0;
  uint32_t now = millis();
  if (now - last_update < 20) return;
  last_update = now;
  bool red = false, green = false, blue = false;
  if (!TinyUSBDevice.mounted()) {
    uint8_t count = usb_hid.enumerationPulseCount();
    uint32_t phase = now % (uint32_t(count) * 400 + 1600);
    red = phase < uint32_t(count) * 400 && phase % 400 < 200;
  }
  else if (TinyUSBDevice.suspended()) { red = true; blue = true; }
  else if (!keyboard_ready) { red = true; green = true; }
  else if (usb_hid.reportCompletedRecently(now)) blue = true;
  else green = true;
  // The XIAO's RGB LED is active low.
  digitalWrite(LED_RED, red ? LOW : HIGH);
  digitalWrite(LED_GREEN, green ? LOW : HIGH);
  digitalWrite(LED_BLUE, blue ? LOW : HIGH);
}

static bool wants_connection() {
  return auto_reconnect || target_index >= 0;
}

static void schedule_reconnect() {
  if (!wants_connection()) return;
  next_connect_at = millis() + 1000;
  retry_scan = true;
}

static void stop_connecting() {
  retry_scan = false;
  connection_pending = false;
  sd_ble_gap_connect_cancel();
  Bluefruit.Scanner.stop();
}

static void ble_event_callback(ble_evt_t *event) {
  if (event->header.evt_id == BLE_GAP_EVT_TIMEOUT &&
      event->evt.gap_evt.params.timeout.src == BLE_GAP_TIMEOUT_SRC_CONN) {
    connection_pending = false;
    schedule_reconnect();
  }
}

static void emit_device(uint8_t index) {
  const FoundDevice &device = devices[index];
  Serial.print("DEVICE\t");
  Serial.print(index);
  Serial.print('\t');
  for (int i = 5; i >= 0; --i) {
    if (device.address.addr[i] < 16) Serial.print('0');
    Serial.print(device.address.addr[i], HEX);
    if (i) Serial.print(':');
  }
  Serial.print('\t');
  Serial.print(static_cast<int>(device.rssi));
  Serial.print('\t');
  Serial.println(device.name[0] ? device.name : "(unnamed)");
}

static void enqueue_report(const hid_keyboard_report_t *report) {
  if (!report_queue) return;
  if (xQueueSend(report_queue, report, 0) != pdTRUE) {
    hid_keyboard_report_t discarded;
    xQueueReceive(report_queue, &discarded, 0);
    xQueueSend(report_queue, report, 0);
  }
}

static void keyboard_report_callback(hid_keyboard_report_t *report) {
  enqueue_report(report);
}

static void scan_callback(ble_gap_evt_adv_report_t *report) {
  int index = -1;
  for (uint8_t i = 0; i < device_count; ++i) {
    if (devices[i].address.addr_type == report->peer_addr.addr_type &&
        memcmp(devices[i].address.addr, report->peer_addr.addr, 6) == 0) {
      index = i;
      break;
    }
  }

  if (index < 0 && report->type.connectable && device_count < 32) {
    index = device_count++;
    devices[index].address = report->peer_addr;
    devices[index].name[0] = 0;
    devices[index].rssi = report->rssi;
    emit_device(index);
  }

  if (index >= 0) {
    FoundDevice &device = devices[index];
    device.rssi = report->rssi;
    uint8_t raw_name[32] = {};
    uint8_t length = Bluefruit.Scanner.parseReportByType(
        report, BLE_GAP_AD_TYPE_COMPLETE_LOCAL_NAME, raw_name, sizeof(raw_name) - 1);
    if (!length) length = Bluefruit.Scanner.parseReportByType(
        report, BLE_GAP_AD_TYPE_SHORT_LOCAL_NAME, raw_name, sizeof(raw_name) - 1);
    if (length) {
      for (uint8_t i = 0; i < length; ++i) {
        if (raw_name[i] == '\t' || raw_name[i] == '\r' || raw_name[i] == '\n') raw_name[i] = ' ';
      }
      raw_name[length] = 0;
      if (strcmp(device.name, reinterpret_cast<char *>(raw_name)) != 0) {
        memcpy(device.name, raw_name, length + 1);
        emit_device(index);
      }
    }
  }
  // Remembered-peer matching is independent of the visible device-list limit.
  // Resolve private addresses using the saved bond's IRK, not a device name.
  bool selected = target_index >= 0 && index == target_index;
  bool saved = auto_reconnect && remembered_keyboard.matches(report->peer_addr);
  if ((selected || saved) && report->type.connectable && !report->type.scan_response &&
      connection_handle == BLE_CONN_HANDLE_INVALID && !connection_pending &&
      int32_t(millis() - next_connect_at) >= 0) {
    Serial.println(saved ? "STATUS\tReconnecting remembered keyboard" : "STATUS\tConnecting");
    connection_started_at = millis();
    connection_pending = true;
    if (Bluefruit.Central.connect(report)) return;
    connection_pending = false;
    next_connect_at = millis() + 1000;
    Serial.println("ERROR\tConnection attempt failed; retrying");
  }
  // Nordic's scanner pauses after each report until resumed.
  Bluefruit.Scanner.resume();
}

static void connect_callback(uint16_t handle) {
  connection_pending = false;
  retry_scan = false;
  connection_handle = handle;
  keyboard_ready = false;
  link_secured = false;
  pairing_requested = false;
  connection_started_at = millis();
  BLEConnection *connection = Bluefruit.Connection(handle);
  if (!wants_connection()) { connection->disconnect(); return; }
  Serial.println("STATUS\tConnected; securing link");
  // The stack restores bonds after scheduling this callback. Give it time
  // before deciding whether a new pairing request is necessary in loop().
}

static void disconnect_callback(uint16_t handle, uint8_t reason) {
  (void)handle;
  connection_handle = BLE_CONN_HANDLE_INVALID;
  keyboard_ready = false;
  link_secured = false;
  ble_hid.stop();
  release_requested = true;
  Serial.print("INFO\tDisconnect reason: 0x"); Serial.println(reason, HEX);
  Serial.println("STATUS\tDisconnected");
  connection_pending = false;
  schedule_reconnect();
}

static bool pairing_passkey_callback(uint16_t handle, uint8_t const passkey[6],
                                     bool match_request) {
  (void)handle;
  pair_decision = -1;
  Serial.print("PASSKEY\t");
  for (int i = 0; i < 6; ++i) Serial.write(passkey[i]);
  Serial.print('\t');
  Serial.println(match_request ? "confirm" : "type-on-keyboard");
  if (!match_request) return true;
  uint32_t started = millis();
  while (pair_decision < 0 && millis() - started < 30000) delay(20);
  return pair_decision == 1;
}

static void pairing_complete_callback(uint16_t handle, uint8_t status) {
  if (status == BLE_GAP_SEC_STATUS_SUCCESS) {
    Serial.println("STATUS\tPaired");
  } else {
    Serial.println("ERROR\tPairing failed");
    target_index = -1;
    auto_reconnect = false;
    Bluefruit.Connection(handle)->disconnect();
  }
}

static void secured_callback(uint16_t handle) {
  if (handle != connection_handle) return;
  BLEConnection *connection = Bluefruit.Connection(handle);
  if (!connection->secured()) {
    if (auto_reconnect && target_index < 0) {
      auto_reconnect = false;
      Serial.println("ERROR\tKeyboard rejected the saved pairing; pair again using the page");
      connection->disconnect();
      return;
    }
    connection->requestPairing();
    return;
  }
  // Discovery gets its own task so it cannot block pairing callbacks or USB.
  link_secured = true;
  xQueueOverwrite(discovery_queue, &handle);
}

static void discovery_task(void *argument) {
  (void)argument;
  uint16_t handle;
  while (true) {
    if (xQueueReceive(discovery_queue, &handle, portMAX_DELAY) != pdTRUE) continue;
    delay(300); // Let pairing finish before the first GATT discovery request.
    if (handle != connection_handle || keyboard_ready) continue;
    BLEConnection *connection = Bluefruit.Connection(handle);
    if (!connection || !connection->secured()) continue;
    connection->requestMtuExchange(247);
    delay(100);
    Serial.println("STATUS\tDiscovering keyboard HID services");
    bool configured = ble_hid.configure(handle);
    if (handle != connection_handle) continue;
    if (configured) {
      keyboard_ready = true;
      if (remembered_keyboard.remember(*connection)) {
        target_index = -1;
        auto_reconnect = true;
        Serial.println("INFO\tKeyboard saved; automatic reconnect enabled");
      } else {
        auto_reconnect = false;
        Serial.println("ERROR\tKeyboard works, but its reconnect identity could not be saved");
      }
      Serial.println("STATUS\tKeyboard ready");
    } else {
      // Stop the reconnect loop on unsupported HID; retain the saved bond.
      target_index = -1;
      auto_reconnect = false;
      connection->disconnect();
    }
  }
}

static void start_scan() {
  if (connection_handle != BLE_CONN_HANDLE_INVALID) {
    Serial.println("ERROR\tDisconnect before scanning");
    return;
  }
  auto_reconnect = false;
  target_index = -1;
  stop_connecting();
  device_count = 0;
  memset(devices, 0, sizeof(devices));
  Bluefruit.Scanner.start(0);
  Serial.println("STATUS\tScanning");
}

static void process_command(const char *line) {
  if (strcmp(line, "SCAN") == 0) {
    start_scan();
  } else if (strncmp(line, "CONNECT ", 8) == 0) {
    if (connection_handle != BLE_CONN_HANDLE_INVALID) {
      Serial.println("ERROR\tDisconnect first");
      return;
    }
    char *end = nullptr;
    long index = strtol(line + 8, &end, 10);
    if (!end || *end || index < 0 || index >= device_count) {
      Serial.println("ERROR\tInvalid device index; scan again");
      return;
    }
    target_index = static_cast<int>(index);
    auto_reconnect = false;
    stop_connecting();
    next_connect_at = millis();
    Bluefruit.Scanner.start(0);
    Serial.println("STATUS\tWaiting for selected keyboard advertisement");
  } else if (strcmp(line, "DISCONNECT") == 0) {
    target_index = -1;
    auto_reconnect = false;
    stop_connecting();
    if (connection_handle != BLE_CONN_HANDLE_INVALID) {
      Bluefruit.Connection(connection_handle)->disconnect();
    } else {
      Serial.println("STATUS\tDisconnected");
    }
  } else if (strcmp(line, "RECONNECT") == 0) {
    if (connection_handle != BLE_CONN_HANDLE_INVALID) {
      Serial.println("ERROR\tDisconnect before resuming a saved connection");
      return;
    }
    target_index = -1;
    stop_connecting();
    auto_reconnect = remembered_keyboard.hasPeer();
    if (!auto_reconnect) {
      Serial.println("ERROR\tNo remembered keyboard; connect one using Scan first");
      return;
    }
    next_connect_at = millis();
    Bluefruit.Scanner.start(0);
    Serial.println("STATUS\tWaiting for remembered keyboard");
  } else if (strcmp(line, "CLEAR_BONDS") == 0) {
    if (connection_handle != BLE_CONN_HANDLE_INVALID) {
      Serial.println("ERROR\tDisconnect before clearing bonds");
      return;
    }
    target_index = -1;
    auto_reconnect = false;
    stop_connecting();
    bool forgotten = remembered_keyboard.forget();
    Bluefruit.Central.clearBonds();
    if (!forgotten) Serial.println("ERROR\tCould not remove remembered keyboard record");
    Serial.println("STATUS\tBonds cleared");
  } else if (strcmp(line, "CONFIRM YES") == 0) {
    pair_decision = 1;
  } else if (strcmp(line, "CONFIRM NO") == 0) {
    pair_decision = 0;
  } else if (strcmp(line, "STATUS") == 0) {
    Serial.println("INFO\tXIAO Keyboard Adapter firmware 0.6");
    Serial.print("INFO\tUSB control packet size: "); Serial.println(CFG_TUD_ENDPOINT0_SIZE);
    Serial.print("INFO\tUSB enumeration red-pulse code: "); Serial.println(usb_hid.enumerationPulseCount());
    Serial.print("INFO\tUSB configured: "); Serial.println(TinyUSBDevice.mounted() ? "yes" : "no");
    Serial.print("INFO\tUSB suspended: "); Serial.println(TinyUSBDevice.suspended() ? "yes" : "no");
    Serial.println(remembered_keyboard.hasPeer() ? "INFO\tRemembered keyboard: yes" : "INFO\tRemembered keyboard: no");
    Serial.println(keyboard_ready ? "STATUS\tKeyboard ready" :
                   connection_handle == BLE_CONN_HANDLE_INVALID ?
                   (auto_reconnect ? "STATUS\tWaiting for remembered keyboard" : "STATUS\tDisconnected") :
                   "STATUS\tConnected; securing or discovering");
  } else {
    Serial.println("ERROR\tUnknown command");
  }
}

void setup() {
  report_queue = xQueueCreate(16, sizeof(hid_keyboard_report_t));
  discovery_queue = xQueueCreate(1, sizeof(uint16_t));
  if (!report_queue || !discovery_queue) while (true) delay(1000);

  // The Seeed nRF52 core initializes TinyUSB before setup().
  // Disconnect unconditionally: an embedded host may have started enumerating
  // before setup(), even if mounted() has not become true yet.
  TinyUSBDevice.detach();
  Bluefruit.configCentralBandwidth(BANDWIDTH_MAX);
  Bluefruit.begin(0, 1);
  Bluefruit.autoConnLed(false);
  pinMode(LED_RED, OUTPUT);
  pinMode(LED_GREEN, OUTPUT);
  pinMode(LED_BLUE, OUTPUT);
  digitalWrite(LED_RED, LOW);
  digitalWrite(LED_GREEN, HIGH);
  digitalWrite(LED_BLUE, HIGH);
  // Starting SoftDevice re-enables the Nordic USB pull-up. Detach after that
  // transition, then prepare descriptors while the host sees a stable absence.
  TinyUSBDevice.detach();
  delay(300);
#if KEYBOARD_ADAPTER_KEYBOARD_ONLY
  // Rebuild with one boot keyboard at interface 0 and no CDC/IAD descriptors.
  // Existing bonds and the remembered identity remain in internal flash.
  TinyUSBDevice.clearConfiguration();
  TinyUSBDevice.setProductDescriptor("XIAO BLE Boot Keyboard");
#endif
  TinyUSBDevice.setDeviceVersion(KEYBOARD_ADAPTER_LEGACY_CONTROL ? 0x0106 : 0x0006);
  usb_hid.configure();
  usb_hid.begin();
#if !KEYBOARD_ADAPTER_KEYBOARD_ONLY
  Serial.begin(115200);
#endif

  Bluefruit.setName("XIAO Keyboard Adapter");
  Bluefruit.Security.setIOCaps(true, true, false);
  Bluefruit.Security.setPairPasskeyCallback(pairing_passkey_callback);
  Bluefruit.Security.setPairCompleteCallback(pairing_complete_callback);
  Bluefruit.Security.setSecuredCallback(secured_callback);
  ble_hid.beginClient(keyboard_report_callback);
  Bluefruit.Central.setConnectCallback(connect_callback);
  Bluefruit.Central.setDisconnectCallback(disconnect_callback);
  Bluefruit.setEventCallback(ble_event_callback);
  Bluefruit.Scanner.setRxCallback(scan_callback);
  Bluefruit.Scanner.restartOnDisconnect(false);
  Bluefruit.Scanner.setInterval(160, 80);
  Bluefruit.Scanner.useActiveScan(true);
  if (xTaskCreate(discovery_task, "hid-discovery", 1536, nullptr,
                  tskIDLE_PRIORITY + 1, nullptr) != pdPASS) while (true) delay(1000);
  auto_reconnect = remembered_keyboard.load();
  Serial.println("INFO\tXIAO Keyboard Adapter firmware 0.6");
  TinyUSBDevice.attach();
  if (auto_reconnect) {
    Bluefruit.Scanner.start(0);
    Serial.println("STATUS\tWaiting for remembered keyboard");
  } else {
    Serial.println("STATUS\tAdapter ready; connect a keyboard once to remember it");
  }
}

void loop() {
  while (Serial.available()) {
    char c = static_cast<char>(Serial.read());
    if (c == '\n') {
      command[command_length] = 0;
      if (command_length) process_command(command);
      command_length = 0;
    } else if (c != '\r') {
      if (command_length + 1 < sizeof(command)) command[command_length++] = c;
      else command_length = 0;
    }
  }

  // A missed advertisement must not leave the dongle stuck connecting forever.
  if (connection_pending && millis() - connection_started_at >= 10000) {
    sd_ble_gap_connect_cancel();
    connection_pending = false;
    schedule_reconnect();
  }
  if (retry_scan && wants_connection() && !connection_pending &&
      connection_handle == BLE_CONN_HANDLE_INVALID && int32_t(millis() - next_connect_at) >= 0) {
    retry_scan = false;
    Bluefruit.Scanner.start(0);
  }
  if (connection_handle != BLE_CONN_HANDLE_INVALID && !link_secured) {
    BLEConnection *connection = Bluefruit.Connection(connection_handle);
    uint32_t elapsed = millis() - connection_started_at;
    if (connection && !pairing_requested && elapsed >= 500) {
      pairing_requested = true;
      if (!connection->bonded()) {
        if (auto_reconnect && target_index < 0) {
          auto_reconnect = false;
          Serial.println("ERROR\tSaved pairing is unavailable; connect again using the page");
          connection->disconnect();
        } else {
          connection->requestPairing();
        }
      }
    }
    if (connection && elapsed >= (auto_reconnect ? 15000u : 60000u)) {
      Serial.println("ERROR\tSecuring the keyboard connection timed out");
      connection->disconnect();
    }
  }

  if (release_requested) {
    release_requested = false;
    xQueueReset(report_queue);
    memset(&pending_report, 0, sizeof(pending_report));
    have_pending_report = true;
  }
  if (!have_pending_report && xQueueReceive(report_queue, &pending_report, 0) == pdTRUE) {
    have_pending_report = true;
  }
  if (!have_pending_report && usb_hid.idleDue(millis())) {
    usb_hid.copyCurrentReport(pending_report);
    have_pending_report = true;
  }
  if (have_pending_report && TinyUSBDevice.suspended()) {
    static uint32_t last_wake_attempt = 0;
    bool pressed = pending_report.modifier != 0;
    for (uint8_t i = 0; i < 6; ++i) pressed = pressed || pending_report.keycode[i] != 0;
    if (pressed && millis() - last_wake_attempt >= 250) {
      last_wake_attempt = millis();
      TinyUSBDevice.remoteWakeup(); // Stack checks host permission.
    }
  }
  if (have_pending_report && usb_hid.ready()) {
    if (usb_hid.sendKeyboard(pending_report, millis())) {
      have_pending_report = false;
    }
  }
  update_status_led();
  delay(1);
}
