#include "BluetoothKeyboard.h"
#include "KeyboardReports.h"
#include "SavedKeyboard.h"
#include "UsbKeyboard.h"
#include "KeyboardMapping.h"
#include "btstack.h"
#include "ble/gatt-service/hids_client.h"
#include "ble/le_device_db.h"
#include "btstack_tlv.h"
#include "pico/rand.h"
#include "pico/stdlib.h"
#include "hardware/watchdog.h"
#include "hardware/structs/watchdog.h"
#include <stdio.h>
#include <stdlib.h>

namespace {
enum class Transport : uint8_t { Ble, Classic };
struct Device {
  Transport transport = Transport::Ble;
  bd_addr_type_t type = BD_ADDR_TYPE_LE_PUBLIC;
  bd_addr_t address = {};
  char name[64] = {};
  int rssi = 0;
  uint8_t repetition = 0;
  uint16_t clock_offset = 0;
  bool name_requested = false;
};
constexpr uint32_t saved_tag = 0x4b425731; // KBW1, separate from BTstack bond tags.
Device devices[32], selected, remembered;
unsigned device_count = 0;
bool working = false, ready = false, pending = false, scanning = false;
bool automatic = false, have_saved = false, intentional_pair = false;
bool discover_hog = false, boot_hog = false, hog_started = false;
bool reset_hog = false;
bool classic_boot = false, boot_request = false;
bool closing = false;
bool classic_cancel_requested = false, classic_attempt_boot = false, retry_classic_boot = false;
bool clear_bonds_requested = false, pause_reconnect_at_boot = false;
constexpr uint32_t pause_reconnect_magic = 0x4b425031; // KBP1; watchdog scratch, not flash.
uint32_t close_started_at = 0;
bool classic_open = false, name_pending = false, inquiry_running = false;
bool resolve_busy = false;
uint32_t started_at = 0, retry_at = 0, scan_until = 0, confirm_until = 0;
hci_con_handle_t handle = HCI_CON_HANDLE_INVALID;
uint16_t hid_cid = 0, hog_cid = 0;
enum class Confirmation { None, Ble, Classic };
Confirmation confirmation = Confirmation::None;
bd_addr_t confirmation_address = {};
uint8_t classic_descriptor[2048], ble_descriptor[4096];
KeyboardReports decoders[3];
bool usable[3] = {};
uint8_t service_reports[3][8] = {};
const btstack_tlv_t *tlv = nullptr;
void *tlv_context = nullptr;
btstack_packet_callback_registration_t hci_registration, sm_registration;
void close_link();

uint32_t now() { return to_ms_since_boot(get_absolute_time()); }
bool same_address(const bd_addr_t a, const bd_addr_t b) { return memcmp(a, b, 6) == 0; }
bool active() { return pending || handle != HCI_CON_HANDLE_INVALID || hid_cid; }
bool selected_classic(const bd_addr_t address) {
  return active() && selected.transport == Transport::Classic && same_address(selected.address, address);
}
void status() {
  usb_message("STATUS\t%s", closing ? "Disconnecting keyboard" : ready ? "Keyboard ready" : active() ? "Connecting keyboard" :
      scanning ? "Scanning for keyboards" : automatic ? "Waiting for remembered keyboard" : "Adapter ready");
}
void stop_scan() {
  gap_stop_scan(); gap_inquiry_stop();
  scanning = false; scan_until = 0;
}
void load_saved() {
  btstack_tlv_get_instance(&tlv, &tlv_context);
  uint8_t record[9] = {};
  int length = tlv ? tlv->get_tag(tlv_context, saved_tag, record, sizeof(record)) : 0;
  have_saved = validSavedKeyboard(record, length);
  if (!have_saved) return;
  remembered.transport = Transport(record[1]);
  remembered.type = bd_addr_type_t(record[2]);
  memcpy(remembered.address, record + 3, 6);
}
void save_keyboard() {
  Device identity = selected;
  if (identity.transport == Transport::Ble) {
    int index = sm_le_device_index(handle);
    if (index < 0) {
      usb_message("ERROR\tKeyboard ready but no BLE bond was stored; automatic reconnect unavailable");
      return;
    }
    int type;
    sm_key_t irk;
    le_device_db_info(index, &type, identity.address, irk);
    identity.type = bd_addr_type_t(type);
  }
  uint8_t record[9] = {1, uint8_t(identity.transport), uint8_t(identity.type)};
  memcpy(record + 3, identity.address, 6);
  if (!tlv || tlv->store_tag(tlv_context, saved_tag, record, sizeof(record))) {
    usb_message("ERROR\tCould not save keyboard in flash");
    return;
  }
  remembered = identity; have_saved = automatic = true;
  usb_message("INFO\tKeyboard saved; automatic reconnect enabled");
}
void keyboard_ready() {
  if (closing) { close_link(); return; }
  pending = false; ready = true; confirmation = Confirmation::None;
  mapping_release();
  if (intentional_pair) save_keyboard();
  status();
}
void disconnected() {
  handle = HCI_CON_HANDLE_INVALID; hid_cid = hog_cid = 0;
  pending = ready = discover_hog = hog_started = boot_request = closing = false;
  reset_hog = false;
  classic_open = false;
  classic_cancel_requested = false;
  confirmation = Confirmation::None;
  memset(usable, 0, sizeof(usable));
  mapping_release();
  // Leave a window for Classic keyboards to initiate their own reconnection.
  retry_at = now() + (selected.transport == Transport::Classic ? 8000 : 1500);
  usb_message("STATUS\tDisconnected");
}
void close_link() {
  retry_classic_boot = false;
  if (!closing) close_started_at = now();
  closing = active();
  confirmation = Confirmation::None;
  ready = false; mapping_release();
  if (selected.transport == Transport::Classic && hid_cid) hid_host_disconnect(hid_cid);
  if (handle != HCI_CON_HANDLE_INVALID) gap_disconnect(handle);
  else if (selected.transport == Transport::Ble && pending) gap_connect_cancel();
  else if (closing && selected.transport == Transport::Classic) classic_cancel_requested = true;
  // HID disconnect cannot cancel its initial SDP/ACL connection. Send the HCI
  // create-connection cancellation from task(), when a command credit is free.
}
void fail(const char *reason) {
  usb_message("ERROR\t%s", reason);
  automatic = false;
  close_link();
}
void connect_device(const Device &device, bool manual, bool force_boot = false) {
  stop_scan();
  selected = device;
  intentional_pair = manual;
  pending = true; ready = closing = false;
  boot_hog = classic_boot = boot_request = hog_started = discover_hog = false;
  reset_hog = false;
  classic_open = false;
  classic_cancel_requested = retry_classic_boot = false;
  classic_attempt_boot = force_boot;
  memset(usable, 0, sizeof(usable));
  memset(service_reports, 0, sizeof(service_reports));
  started_at = now();
  uint8_t result;
  usb_message("INFO\tConnecting %s keyboard %s", device.transport == Transport::Classic ? "Classic" : "BLE",
      bd_addr_to_str(device.address));
  if (device.transport == Transport::Classic) {
    // BTstack's automatic fallback also retries after cancellation or link loss.
    // Own the fallback here so Disconnect cannot start another connection.
    result = hid_host_connect(selected.address, force_boot ? HID_PROTOCOL_MODE_BOOT : HID_PROTOCOL_MODE_REPORT, &hid_cid);
  } else {
    result = gap_connect(selected.address, selected.type);
  }
  if (result) {
    pending = false; hid_cid = 0; retry_at = now() + 1500;
    usb_message("ERROR\tConnection could not start (0x%02x)", result);
  } else status();
}
void start_scan(bool manual) {
  stop_scan();
  scanning = true;
  if (manual) { device_count = 0; scan_until = now() + 22000; }
  gap_set_scan_parameters(1, 0x0060, 0x0030);
  gap_start_scan();
  if (manual) inquiry_running = gap_inquiry_start(8) == 0;
  status();
}
void copy_name(char *output, const uint8_t *input, unsigned length) {
  unsigned n = length < 63 ? length : 63;
  for (unsigned i = 0; i < n; ++i) output[i] = input[i] >= 32 && input[i] != 127 ? char(input[i]) : ' ';
  output[n] = 0;
}
void found(const Device &device) {
  if (!scanning || active()) return;
  if (automatic) {
    if (device.transport != remembered.transport) return;
    if (device.type == remembered.type && same_address(device.address, remembered.address)) {
      connect_device(device, false);
    } else if (device.transport == Transport::Ble && !resolve_busy) {
      // BTstack resolves rotating private addresses against the stored IRKs.
      resolve_busy = sm_address_resolution_lookup(device.type, const_cast<uint8_t *>(device.address)) == 0;
    }
    return;
  }
  unsigned index = 0;
  while (index < device_count && !(devices[index].transport == device.transport &&
      devices[index].type == device.type && same_address(devices[index].address, device.address))) ++index;
  if (index == 32) return;
  bool fresh = index == device_count;
  if (fresh) { devices[index] = device; ++device_count; }
  bool changed = device.name[0] && strcmp(device.name, devices[index].name);
  if (changed) strcpy(devices[index].name, device.name);
  devices[index].rssi = device.rssi;
  if (!fresh && !changed) return;
  usb_message("DEVICE\t%u\t%s\t%d\t%s\t%s", index, bd_addr_to_str(device.address), device.rssi,
      devices[index].name[0] ? devices[index].name : "(unnamed)",
      device.transport == Transport::Classic ? "Classic" : "BLE");
}
void answer_confirmation(bool yes) {
  if (confirmation == Confirmation::Ble && handle != HCI_CON_HANDLE_INVALID) {
    if (yes) sm_numeric_comparison_confirm(handle); else sm_bonding_decline(handle);
  } else if (confirmation == Confirmation::Classic) {
    if (yes) gap_ssp_confirmation_response(confirmation_address);
    else gap_ssp_confirmation_negative(confirmation_address);
  }
  confirmation = Confirmation::None;
}
void show_confirmation(Confirmation kind, uint32_t value) {
  confirmation = kind; confirm_until = now() + 30000;
  usb_message("PASSKEY\t%06lu\tconfirm", static_cast<unsigned long>(value));
}
void hog_event(uint8_t packet_type, uint16_t, uint8_t *packet, uint16_t) {
  if (packet_type != HCI_EVENT_PACKET || hci_event_packet_get_type(packet) != HCI_EVENT_GATTSERVICE_META) return;
  switch (hci_event_gattservice_meta_get_subevent_code(packet)) {
    case GATTSERVICE_SUBEVENT_HID_SERVICE_CONNECTED: {
      uint8_t result = gattservice_subevent_hid_service_connected_get_status(packet);
      if (result) {
        hog_started = false;
        if (!boot_hog) {
          // The failed client is finalized after this callback; retry in task().
          boot_hog = discover_hog = true;
          usb_message("INFO\tReport discovery failed; trying BLE boot input");
        } else fail("No usable BLE HID service");
        return;
      }
      hog_cid = gattservice_subevent_hid_service_connected_get_hids_cid(packet);
      unsigned instances = gattservice_subevent_hid_service_connected_get_num_instances(packet);
      bool keyboard = false, parsed_any = false;
      for (unsigned i = 0; i < instances && i < 3; ++i) {
        bool parsed = decoders[i].configure(hids_client_descriptor_storage_get_descriptor_data(hog_cid, i),
            hids_client_descriptor_storage_get_descriptor_len(hog_cid, i));
        parsed_any |= parsed;
        usable[i] = parsed && decoders[i].hasKeyboard();
        keyboard |= usable[i];
      }
      if (!keyboard && !boot_hog && !parsed_any) {
        // Do not free the client inside its own callback; the library still
        // accesses it after returning. Recreate it from the main task instead.
        reset_hog = true;
        boot_hog = discover_hog = true;
      } else if (!keyboard) fail("HID service has no supported keyboard reports");
      else keyboard_ready();
      break;
    }
    case GATTSERVICE_SUBEVENT_HID_REPORT: {
      if (!ready) return;
      unsigned service = gattservice_subevent_hid_report_get_service_index(packet);
      const uint8_t *data = gattservice_subevent_hid_report_get_report(packet);
      unsigned length = gattservice_subevent_hid_report_get_report_len(packet);
      uint8_t report[8];
      // Unlike raw GATT notifications, BTstack HIDS events prepend the ID even
      // for report 0. Feed only the payload into the shared descriptor parser.
      if (service < 3 && usable[service] && decoders[service].decodeHogp(data, length, report)) {
        memcpy(service_reports[service], report, 8);
        KeyboardState merged = {};
        for (unsigned s = 0; s < 3; ++s) {
          for (unsigned bit = 0; bit < 8; ++bit)
            if (service_reports[s][0] & (1u << bit)) merged.press(0xe0 + bit);
          for (unsigned key = 2; key < 8; ++key) merged.press(service_reports[s][key]);
        }
        merged.bootReport(report[0], report + 2);
        mapping_input(report);
      }
      break;
    }
    default: break;
  }
}
void classic_event(uint8_t *packet) {
  switch (hci_event_hid_meta_get_subevent_code(packet)) {
    case HID_SUBEVENT_INCOMING_CONNECTION: {
      bd_addr_t address;
      hid_subevent_incoming_connection_get_address(packet, address);
      uint16_t incoming = hid_subevent_incoming_connection_get_hid_cid(packet);
      if (!active() && automatic && have_saved && remembered.transport == Transport::Classic &&
          same_address(address, remembered.address)) {
        stop_scan(); selected = remembered; hid_cid = incoming;
        intentional_pair = false; pending = true; closing = false; started_at = now();
        classic_boot = classic_open = false;
        classic_attempt_boot = retry_classic_boot = classic_cancel_requested = false;
        usb_message("INFO\tClassic keyboard initiated reconnection");
        hid_host_accept_connection(incoming, HID_PROTOCOL_MODE_REPORT);
        status();
      } else hid_host_decline_connection(incoming);
      break;
    }
    case HID_SUBEVENT_CONNECTION_OPENED:
      if (hid_subevent_connection_opened_get_status(packet)) {
        uint8_t result = hid_subevent_connection_opened_get_status(packet);
        bool try_boot = result == ERROR_CODE_UNSUPPORTED_FEATURE_OR_PARAMETER_VALUE && !closing && !classic_attempt_boot;
        usb_message("INFO\tClassic connection failed (0x%02x)", result);
        disconnected();
        retry_classic_boot = try_boot;
      } else {
        hid_cid = hid_subevent_connection_opened_get_hid_cid(packet);
        handle = hid_subevent_connection_opened_get_con_handle(packet);
        classic_open = true;
        if (closing) close_link();
      }
      break;
    case HID_SUBEVENT_DESCRIPTOR_AVAILABLE: {
      if (classic_boot) { keyboard_ready(); break; }
      bool parsed = !hid_subevent_descriptor_available_get_status(packet) &&
          decoders[0].configure(hid_descriptor_storage_get_descriptor_data(hid_cid),
          hid_descriptor_storage_get_descriptor_len(hid_cid));
      if (parsed && decoders[0].hasKeyboard()) {
        usable[0] = true; keyboard_ready();
      } else if (parsed) {
        fail("Classic HID device has no keyboard input reports");
      } else {
        boot_request = true;
        hid_host_send_set_protocol_mode(hid_cid, HID_PROTOCOL_MODE_BOOT);
      }
      break;
    }
    case HID_SUBEVENT_SET_PROTOCOL_RESPONSE:
      if (hid_subevent_set_protocol_response_get_protocol_mode(packet) == HID_PROTOCOL_MODE_BOOT &&
          hid_subevent_set_protocol_response_get_handshake_status(packet) == HID_HANDSHAKE_PARAM_TYPE_SUCCESSFUL) {
        classic_boot = true; boot_request = false;
        if (classic_open) keyboard_ready();
      } else if (boot_request) fail("Classic keyboard does not support boot input");
      break;
    case HID_SUBEVENT_REPORT: {
      if (!ready) return;
      const uint8_t *data = hid_subevent_report_get_report(packet);
      unsigned length = hid_subevent_report_get_report_len(packet);
      uint8_t report[8] = {};
      if (classic_boot) {
        if (length != 9 || data[0] != 0xa1) return;
        memcpy(report, data + 1, 8); report[1] = 0;
        mapping_input(report);
      } else if (usable[0]) {
        if (decoders[0].decodeHidp(data, length, report)) mapping_input(report);
      }
      break;
    }
    case HID_SUBEVENT_CONNECTION_CLOSED: disconnected(); break;
    default: break;
  }
}
void packet_handler(uint8_t packet_type, uint16_t, uint8_t *packet, uint16_t) {
  if (packet_type != HCI_EVENT_PACKET) return;
  bd_addr_t address;
  switch (hci_event_packet_get_type(packet)) {
    case BTSTACK_EVENT_STATE:
      if (btstack_event_state_get_state(packet) == HCI_STATE_WORKING) {
        working = true; load_saved(); automatic = have_saved && !pause_reconnect_at_boot;
        retry_at = now() + (remembered.transport == Transport::Classic ? 8000 : 0);
        status();
      }
      break;
    case GAP_EVENT_ADVERTISING_REPORT: {
      uint8_t event_type = gap_event_advertising_report_get_advertising_event_type(packet);
      if (event_type != 0 && event_type != 1 && event_type != 4) break;
      Device device;
      device.type = bd_addr_type_t(gap_event_advertising_report_get_address_type(packet));
      gap_event_advertising_report_get_address(packet, device.address);
      device.rssi = gap_event_advertising_report_get_rssi(packet);
      ad_context_t context;
      for (ad_iterator_init(&context, gap_event_advertising_report_get_data_length(packet),
          gap_event_advertising_report_get_data(packet)); ad_iterator_has_more(&context); ad_iterator_next(&context)) {
        uint8_t type = ad_iterator_get_data_type(&context);
        if (type == BLUETOOTH_DATA_TYPE_COMPLETE_LOCAL_NAME || type == BLUETOOTH_DATA_TYPE_SHORTENED_LOCAL_NAME)
          copy_name(device.name, ad_iterator_get_data(&context), ad_iterator_get_data_len(&context));
      }
      found(device); break;
    }
    case GAP_EVENT_INQUIRY_RESULT: {
      Device device; device.transport = Transport::Classic; device.type = BD_ADDR_TYPE_ACL;
      gap_event_inquiry_result_get_bd_addr(packet, device.address);
      device.repetition = gap_event_inquiry_result_get_page_scan_repetition_mode(packet);
      device.clock_offset = gap_event_inquiry_result_get_clock_offset(packet);
      device.rssi = gap_event_inquiry_result_get_rssi_available(packet) ? int8_t(gap_event_inquiry_result_get_rssi(packet)) : 0;
      if (gap_event_inquiry_result_get_name_available(packet))
        copy_name(device.name, gap_event_inquiry_result_get_name(packet), gap_event_inquiry_result_get_name_len(packet));
      found(device); break;
    }
    case GAP_EVENT_INQUIRY_COMPLETE: inquiry_running = false; break;
    case HCI_EVENT_REMOTE_NAME_REQUEST_COMPLETE: {
      name_pending = false;
      if (hci_event_remote_name_request_complete_get_status(packet)) break;
      hci_event_remote_name_request_complete_get_bd_addr(packet, address);
      const char *name = hci_event_remote_name_request_complete_get_remote_name(packet);
      for (unsigned i = 0; i < device_count; ++i) {
        if (devices[i].transport != Transport::Classic || !same_address(devices[i].address, address)) continue;
        copy_name(devices[i].name, reinterpret_cast<const uint8_t *>(name), strnlen(name, 248));
        usb_message("DEVICE\t%u\t%s\t%d\t%s\tClassic", i, bd_addr_to_str(address), devices[i].rssi, devices[i].name);
        break;
      }
      break;
    }
    case HCI_EVENT_META_GAP:
      if (hci_event_gap_meta_get_subevent_code(packet) != GAP_SUBEVENT_LE_CONNECTION_COMPLETE) break;
      if (gap_subevent_le_connection_complete_get_status(packet)) { disconnected(); break; }
      handle = gap_subevent_le_connection_complete_get_connection_handle(packet);
      if (closing || !pending || selected.transport != Transport::Ble) { gap_disconnect(handle); break; }
      sm_request_pairing(handle);
      break;
    case HCI_EVENT_CONNECTION_COMPLETE:
      hci_event_connection_complete_get_bd_addr(packet, address);
      if (selected_classic(address) && !hci_event_connection_complete_get_status(packet))
        handle = hci_event_connection_complete_get_connection_handle(packet);
      if (closing && handle != HCI_CON_HANDLE_INVALID) gap_disconnect(handle);
      break;
    case HCI_EVENT_DISCONNECTION_COMPLETE:
      if (hci_event_disconnection_complete_get_connection_handle(packet) == handle) {
        usb_message("INFO\tBluetooth disconnected (0x%02x)", hci_event_disconnection_complete_get_reason(packet));
        // Classic HID also has its own close event; wait for it before retry.
        if (selected.transport == Transport::Ble) disconnected();
        else { handle = HCI_CON_HANDLE_INVALID; ready = false; mapping_release(); }
      }
      break;
    case HCI_EVENT_PIN_CODE_REQUEST:
      hci_event_pin_code_request_get_bd_addr(packet, address);
      if (selected_classic(address) && intentional_pair) {
        char pin[7]; snprintf(pin, sizeof(pin), "%06lu", static_cast<unsigned long>(get_rand_32() % 1000000));
        gap_pin_code_response(address, pin);
        usb_message("PASSKEY\t%s\ttype", pin);
      } else gap_pin_code_negative(address);
      break;
    case HCI_EVENT_USER_PASSKEY_NOTIFICATION:
      hci_event_user_passkey_notification_get_bd_addr(packet, address);
      if (selected_classic(address)) usb_message("PASSKEY\t%06lu\ttype",
          static_cast<unsigned long>(hci_event_user_passkey_notification_get_numeric_value(packet)));
      break;
    case HCI_EVENT_USER_CONFIRMATION_REQUEST:
      hci_event_user_confirmation_request_get_bd_addr(packet, address);
      if (selected_classic(address) && intentional_pair) {
        memcpy(confirmation_address, address, 6);
        show_confirmation(Confirmation::Classic, hci_event_user_confirmation_request_get_numeric_value(packet));
      } else gap_ssp_confirmation_negative(address);
      break;
    case HCI_EVENT_HID_META: classic_event(packet); break;
    default: break;
  }
}
void sm_handler(uint8_t packet_type, uint16_t, uint8_t *packet, uint16_t) {
  if (packet_type != HCI_EVENT_PACKET) return;
  switch (hci_event_packet_get_type(packet)) {
    case SM_EVENT_IDENTITY_RESOLVING_FAILED: resolve_busy = false; break;
    case SM_EVENT_IDENTITY_RESOLVING_SUCCEEDED: {
      resolve_busy = false;
      bd_addr_t identity;
      sm_event_identity_resolving_succeeded_get_identity_address(packet, identity);
      if (automatic && scanning && !active() && remembered.transport == Transport::Ble &&
          sm_event_identity_resolving_succeeded_get_identity_addr_type(packet) == remembered.type &&
          same_address(identity, remembered.address)) {
        Device device = remembered;
        sm_event_identity_resolving_succeeded_get_address(packet, device.address);
        device.type = bd_addr_type_t(sm_event_identity_resolving_succeeded_get_addr_type(packet));
        connect_device(device, false);
      }
      break;
    }
    case SM_EVENT_JUST_WORKS_REQUEST:
      if (sm_event_just_works_request_get_handle(packet) != handle) break;
      if (intentional_pair) sm_just_works_confirm(handle);
      else { sm_bonding_decline(handle); fail("Saved bond unavailable; pair again through the page"); }
      break;
    case SM_EVENT_NUMERIC_COMPARISON_REQUEST:
      if (sm_event_numeric_comparison_request_get_handle(packet) != handle) break;
      if (intentional_pair) show_confirmation(Confirmation::Ble, sm_event_numeric_comparison_request_get_passkey(packet));
      else { sm_bonding_decline(handle); fail("Saved bond unavailable; pair again through the page"); }
      break;
    case SM_EVENT_PASSKEY_DISPLAY_NUMBER:
      if (sm_event_passkey_display_number_get_handle(packet) == handle)
        usb_message("PASSKEY\t%06lu\ttype", static_cast<unsigned long>(sm_event_passkey_display_number_get_passkey(packet)));
      break;
    case SM_EVENT_PAIRING_COMPLETE:
      if (sm_event_pairing_complete_get_handle(packet) != handle) break;
      confirmation = Confirmation::None;
      if (sm_event_pairing_complete_get_status(packet)) fail("BLE pairing failed; check the keyboard's pairing mode");
      else discover_hog = true;
      break;
    case SM_EVENT_REENCRYPTION_COMPLETE:
      if (sm_event_reencryption_complete_get_handle(packet) != handle) break;
      if (sm_event_reencryption_complete_get_status(packet)) fail("Saved BLE bond failed; clear pairings and pair again");
      else discover_hog = true;
      break;
    default: break;
  }
}
void erase_pairings() {
  if (tlv) tlv->delete_tag(tlv_context, saved_tag);
  gap_delete_all_link_keys();
  for (int i = 0; i < le_device_db_max_count(); ++i) le_device_db_remove(i);
  clear_bonds_requested = have_saved = false;
  device_count = 0;
  usb_message("STATUS\tSaved BLE and Classic pairings cleared");
}
[[noreturn]] void recover_stalled_close() {
  // A missing completion event must never trap the user. Stop polling BTstack,
  // finish an explicit forget request, then restart with reconnection paused.
  // Resetting the whole stack also discards stale SDP/L2CAP callbacks and pools.
  automatic = intentional_pair = false;
  if (clear_bonds_requested) erase_pairings();
  usb_message("INFO\tRestarting adapter to release stalled Bluetooth connection; reconnect paused");
  watchdog_hw->scratch[0] = pause_reconnect_magic;
  watchdog_reboot(0, 0, 100);
  while (true) { usb_task(); sleep_ms(1); }
}
}

void bluetooth_init() {
  pause_reconnect_at_boot = watchdog_caused_reboot() && watchdog_hw->scratch[0] == pause_reconnect_magic;
  watchdog_hw->scratch[0] = 0;
  l2cap_init(); sm_init(); gatt_client_init();
  sm_set_io_capabilities(IO_CAPABILITY_DISPLAY_YES_NO);
  sm_set_authentication_requirements(SM_AUTHREQ_BONDING | SM_AUTHREQ_SECURE_CONNECTION);
  gap_set_local_name("Pico Keyboard Adapter");
  gap_set_security_level(LEVEL_2);
  gap_ssp_set_io_capability(SSP_IO_CAPABILITY_DISPLAY_YES_NO);
  // Prefer passkey entry for keyboards with KeyboardOnly capability. LEVEL_2
  // still permits keyboards whose capabilities only allow Just Works.
  gap_ssp_set_authentication_requirement(SSP_IO_AUTHREQ_MITM_PROTECTION_REQUIRED_GENERAL_BONDING);
  gap_ssp_set_auto_accept(0);
  gap_set_default_link_policy_settings(LM_LINK_POLICY_ENABLE_SNIFF_MODE | LM_LINK_POLICY_ENABLE_ROLE_SWITCH);
  gap_connectable_control(1);
  gap_discoverable_control(0);
  hid_host_init(classic_descriptor, sizeof(classic_descriptor));
  hid_host_register_packet_handler(packet_handler);
  hids_client_init(ble_descriptor, sizeof(ble_descriptor));
  hci_registration.callback = packet_handler; hci_add_event_handler(&hci_registration);
  sm_registration.callback = sm_handler; sm_add_event_handler(&sm_registration);
  hci_power_control(HCI_POWER_ON);
}
bool bluetooth_ready() { return ready; }
void bluetooth_task() {
  if (!working) return;
  uint32_t time = now();
  if (confirmation != Confirmation::None && int32_t(time - confirm_until) >= 0) {
    answer_confirmation(false); fail("Pairing confirmation timed out");
  }
  if (scan_until && int32_t(time - scan_until) >= 0) { stop_scan(); status(); }
  if (pending && !closing && time - started_at >= (intentional_pair ? 90000u : 20000u)) {
    usb_message("INFO\tConnection timed out; retrying saved keyboard if enabled");
    close_link();
  }
  if (classic_cancel_requested && closing && handle == HCI_CON_HANDLE_INVALID && hci_can_send_command_packet_now()) {
    classic_cancel_requested = false;
    hci_send_cmd(&hci_create_connection_cancel, selected.address);
  }
  if (closing && int32_t(time - close_started_at) >= 2000) recover_stalled_close();
  if (clear_bonds_requested && !active()) erase_pairings();
  if (retry_classic_boot && !active() && !clear_bonds_requested) {
    usb_message("INFO\tClassic report protocol unavailable; trying boot input");
    connect_device(selected, intentional_pair, true);
  }
  if (reset_hog) {
    reset_hog = false;
    hids_client_disconnect(hog_cid); hog_cid = 0; hog_started = false;
  }
  if (discover_hog && !closing && handle != HCI_CON_HANDLE_INVALID && !hog_started) {
    discover_hog = false; hog_started = true;
    uint8_t result = hids_client_connect(handle, hog_event,
        boot_hog ? HID_PROTOCOL_MODE_BOOT : HID_PROTOCOL_MODE_REPORT, &hog_cid);
    if (result) fail("Could not start BLE HID discovery");
  }
  if (automatic && have_saved && !active() && !scanning && int32_t(time - retry_at) >= 0) {
    intentional_pair = false;
    if (remembered.transport == Transport::Classic) connect_device(remembered, false);
    else start_scan(false);
  }
  if (!automatic && !active() && !inquiry_running && !name_pending) {
    for (unsigned i = 0; i < device_count; ++i) {
      Device &device = devices[i];
      if (device.transport != Transport::Classic || device.name[0] || device.name_requested) continue;
      device.name_requested = true;
      name_pending = gap_remote_name_request(device.address, device.repetition, device.clock_offset) == 0;
      break;
    }
  }
}
void bluetooth_command(const char *command) {
  if (!strcmp(command, "STATUS")) {
    usb_message("INFO\tPico 2 W firmware 1.2; BLE and Bluetooth Classic HID");
    mapping_status(); status(); return;
  }
  if (!working) { usb_message("ERROR\tBluetooth is still starting"); return; }
  if (!strcmp(command, "DISCONNECT")) {
    automatic = intentional_pair = false; stop_scan(); close_link(); status();
  } else if (!strcmp(command, "SCAN")) {
    if (active()) { usb_message("ERROR\tDisconnect the keyboard before scanning"); return; }
    automatic = false; intentional_pair = false; start_scan(true);
  } else if (!strncmp(command, "CONNECT ", 8)) {
    char *end; long index = strtol(command + 8, &end, 10);
    if (!command[8] || *end || index < 0 || unsigned(index) >= device_count) {
      usb_message("ERROR\tInvalid device index; scan again"); return;
    }
    if (active()) { usb_message("ERROR\tDisconnect the current keyboard first"); return; }
    automatic = false; connect_device(devices[index], true);
  } else if (!strcmp(command, "RECONNECT")) {
    if (!have_saved) { usb_message("ERROR\tNo saved keyboard; pair one first"); return; }
    if (active()) { status(); return; }
    stop_scan(); automatic = true; retry_at = now(); status();
  } else if (!strcmp(command, "CLEAR_BONDS")) {
    automatic = intentional_pair = false;
    clear_bonds_requested = true;
    stop_scan(); close_link();
    if (!active()) erase_pairings();
    else usb_message("STATUS\tStopping keyboard to clear saved pairings");
  } else if (!strcmp(command, "CONFIRM YES") || !strcmp(command, "CONFIRM NO")) {
    if (confirmation == Confirmation::None) usb_message("ERROR\tNo pairing confirmation pending");
    else if (int32_t(now() - confirm_until) >= 0) answer_confirmation(false);
    else answer_confirmation(!strcmp(command, "CONFIRM YES"));
  } else usb_message("ERROR\tUnknown command");
}
