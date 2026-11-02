// Exercise the actual command/event/task code. The transport fake deliberately
// makes hid_host_disconnect a no-op, matching BTstack during pending SDP.
#include "../firmware/pico_keyboard_adapter/BluetoothKeyboard.cpp"
#include <assert.h>
#include <stdarg.h>
#include <string>
#include <vector>

uint32_t test_now = 0;
TestWatchdog test_watchdog;
static unsigned cancellations, hid_disconnects, link_disconnects, deleted_keys, deleted_le, deleted_identity;
static bool command_credit = true, rebooted = false;
static std::vector<std::string> messages;
static hid_protocol_mode_t requested_mode;

void usb_message(const char *format, ...) {
  char text[256]; va_list args; va_start(args, format);
  vsnprintf(text, sizeof(text), format, args); va_end(args);
  messages.emplace_back(text);
}
void usb_report(const uint8_t[8]) {}
void usb_release() {}
void mapping_input(const uint8_t report[8]) { usb_report(report); }
void mapping_release() { usb_release(); }
void mapping_status() {}
void usb_task() {}
bool watchdog_caused_reboot() { return rebooted; }
void watchdog_reboot(uint32_t, uint32_t, uint32_t) { rebooted = true; throw 1; }
static void delete_identity(void *, uint32_t tag) { assert(tag == saved_tag); ++deleted_identity; }
static int get_identity(void *, uint32_t tag, uint8_t *buffer, uint32_t capacity) {
  if (tag != saved_tag || deleted_identity || capacity < 9) return 0;
  const uint8_t record[9] = {1,1,0xfd,1,0,0,0,0,0};
  memcpy(buffer, record, 9); return 9;
}
static int store_identity(void *, uint32_t, const uint8_t *, uint32_t) { return 0; }
static const btstack_tlv_t test_tlv = {get_identity, store_identity, delete_identity};

extern "C" {
const hci_cmd_t hci_create_connection_cancel = {HCI_OPCODE_HCI_CREATE_CONNECTION_CANCEL, "B"};
bool hci_can_send_command_packet_now() { return command_credit; }
uint8_t hci_send_cmd(const hci_cmd_t *command, ...) { assert(command == &hci_create_connection_cancel); ++cancellations; return 0; }
uint8_t gap_disconnect(hci_con_handle_t) { ++link_disconnects; return 0; }
uint8_t gap_connect_cancel() { return 0; }
uint8_t gap_connect(const bd_addr_t, bd_addr_type_t) { return 0; }
void gap_stop_scan() {}
void gap_start_scan() {}
void gap_set_scan_parameters(uint8_t, uint16_t, uint16_t) {}
int gap_inquiry_start(uint8_t) { return 0; }
int gap_inquiry_stop() { return 0; }
int gap_remote_name_request(const bd_addr_t, uint8_t, uint16_t) { return 0; }
void gap_delete_all_link_keys() { ++deleted_keys; }
int gap_ssp_confirmation_response(const bd_addr_t) { return 0; }
int gap_ssp_confirmation_negative(const bd_addr_t) { return 0; }
void hid_host_disconnect(uint16_t) { ++hid_disconnects; }
uint8_t hid_host_connect(bd_addr_t, hid_protocol_mode_t mode, uint16_t *cid) { requested_mode = mode; *cid = 7; return 0; }
uint8_t hid_host_accept_connection(uint16_t, hid_protocol_mode_t) { return 0; }
uint8_t hid_host_decline_connection(uint16_t) { return 0; }
uint8_t hid_host_send_set_protocol_mode(uint16_t, hid_protocol_mode_t) { return 0; }
const uint8_t *hid_descriptor_storage_get_descriptor_data(uint16_t) { return nullptr; }
uint16_t hid_descriptor_storage_get_descriptor_len(uint16_t) { return 0; }
uint8_t hids_client_connect(hci_con_handle_t, btstack_packet_handler_t, hid_protocol_mode_t, uint16_t *) { return 0; }
uint8_t hids_client_disconnect(uint16_t) { return 0; }
const uint8_t *hids_client_descriptor_storage_get_descriptor_data(uint16_t, uint8_t) { return nullptr; }
uint16_t hids_client_descriptor_storage_get_descriptor_len(uint16_t, uint8_t) { return 0; }
int sm_le_device_index(hci_con_handle_t) { return -1; }
void sm_numeric_comparison_confirm(hci_con_handle_t) {}
void sm_bonding_decline(hci_con_handle_t) {}
int le_device_db_max_count() { return 4; }
void le_device_db_remove(int) { ++deleted_le; }
void le_device_db_info(int, int *, bd_addr_t, sm_key_t) {}
int sm_address_resolution_lookup(uint8_t, bd_addr_t) { return 0; }
void sm_request_pairing(hci_con_handle_t) {}
void sm_just_works_confirm(hci_con_handle_t) {}
int gap_pin_code_response(const bd_addr_t, const char *) { return 0; }
int gap_pin_code_negative(bd_addr_t) { return 0; }
void l2cap_init() {}
void sm_init() {}
void gatt_client_init() {}
void sm_set_io_capabilities(io_capability_t) {}
void sm_set_authentication_requirements(uint8_t) {}
void gap_set_local_name(const char *) {}
void gap_set_security_level(gap_security_level_t) {}
void gap_ssp_set_io_capability(int) {}
void gap_ssp_set_authentication_requirement(int) {}
void gap_ssp_set_auto_accept(int) {}
void gap_set_default_link_policy_settings(uint16_t) {}
void gap_connectable_control(uint8_t) {}
void gap_discoverable_control(uint8_t) {}
void hid_host_init(uint8_t *, uint16_t) {}
void hid_host_register_packet_handler(btstack_packet_handler_t) {}
void hids_client_init(uint8_t *, uint16_t) {}
void hci_add_event_handler(btstack_packet_callback_registration_t *) {}
void sm_add_event_handler(btstack_packet_callback_registration_t *) {}
int hci_power_control(HCI_POWER_MODE) { return 0; }
}

static void reset() {
  test_now = 0; cancellations = hid_disconnects = link_disconnects = deleted_keys = deleted_le = deleted_identity = 0;
  command_credit = true; rebooted = false; messages.clear(); test_watchdog = {};
  working = true; pending = ready = scanning = closing = false;
  pause_reconnect_at_boot = false;
  automatic = have_saved = true; intentional_pair = false;
  classic_cancel_requested = classic_attempt_boot = retry_classic_boot = clear_bonds_requested = false;
  discover_hog = reset_hog = hog_started = false;
  inquiry_running = name_pending = false;
  handle = HCI_CON_HANDLE_INVALID; hid_cid = hog_cid = 0;
  confirmation = Confirmation::None; device_count = 0;
  selected = remembered = Device{};
  remembered.transport = Transport::Classic; remembered.type = BD_ADDR_TYPE_ACL;
  remembered.address[0] = 1;
  tlv = &test_tlv; tlv_context = nullptr;
  btstack_tlv_set_instance(&test_tlv, nullptr);
  retry_at = 8000;
}
static void connect_saved() {
  test_now = 8000; bluetooth_task();
  assert(pending && hid_cid == 7 && handle == HCI_CON_HANDLE_INVALID);
  assert(requested_mode == HID_PROTOCOL_MODE_REPORT); // No automatic fallback after cancel.
}
static void classic_failure(uint8_t reason) {
  uint8_t event[15] = {HCI_EVENT_HID_META, 13, HID_SUBEVENT_CONNECTION_OPENED, 7, 0, reason};
  classic_event(event);
}

int main() {
  reset();
  bluetooth_task(); assert(!active()); // Keyboard has an incoming reconnect window.
  connect_saved();
  bluetooth_command("DISCONNECT");
  assert(!automatic && closing && hid_disconnects == 1);
  command_credit = false; bluetooth_task(); assert(!cancellations);
  command_credit = true; bluetooth_task(); assert(cancellations == 1);
  bluetooth_task(); assert(cancellations == 1); // Exactly one cancel command.
  classic_failure(ERROR_CODE_CONNECTION_TERMINATED_BY_LOCAL_HOST);
  assert(!active() && !closing && !retry_classic_boot);
  bluetooth_command("CLEAR_BONDS");
  assert(!have_saved && deleted_identity == 1 && deleted_keys == 1 && deleted_le == 4);

  reset(); connect_saved();
  bluetooth_command("CLEAR_BONDS"); // Forget while connecting: no second click needed.
  assert(!automatic && closing && clear_bonds_requested && !deleted_keys);
  bluetooth_task(); classic_failure(ERROR_CODE_CONNECTION_TERMINATED_BY_LOCAL_HOST); bluetooth_task();
  assert(!have_saved && !clear_bonds_requested && deleted_keys == 1);
  for (const auto &message : messages) assert(message.find("ERROR") != 0);

  reset(); connect_saved();
  test_now += 20000; bluetooth_task();
  assert(closing && cancellations == 1);
  // Missing all completion events must still release the user, preserve an
  // explicit forget request, and pause reconnection across the recovery reboot.
  bluetooth_command("CLEAR_BONDS");
  test_now += 1999; bluetooth_task(); assert(!rebooted);
  ++test_now;
  try { bluetooth_task(); assert(false); } catch (int) {}
  assert(rebooted && deleted_keys == 1 && !have_saved);
  assert(test_watchdog.scratch[0] == pause_reconnect_magic);

  reset(); connect_saved(); bluetooth_command("DISCONNECT");
  // A racing successful ACL connection is disconnected rather than paired.
  uint8_t acl[13] = {HCI_EVENT_CONNECTION_COMPLETE,11,0,42,0,0,0,0,0,0,1,1,0};
  packet_handler(HCI_EVENT_PACKET, 0, acl, sizeof(acl));
  assert(handle == 42 && link_disconnects == 1 && closing && !automatic);
  test_now += 1999;
  bluetooth_command("DISCONNECT"); // Repeated clicks cannot postpone recovery.
  ++test_now;
  try { bluetooth_task(); assert(false); } catch (int) {}
  assert(rebooted && !deleted_keys && have_saved); // Disconnect preserves bonds.
  bluetooth_init();
  uint8_t state_event[] = {BTSTACK_EVENT_STATE,1,HCI_STATE_WORKING};
  packet_handler(HCI_EVENT_PACKET, 0, state_event, sizeof(state_event));
  assert(pause_reconnect_at_boot && !automatic && have_saved && !test_watchdog.scratch[0]);
  // Simulate application RAM reset; the saved bond can still be re-enabled by
  // the user once the recovery reboot consumed its one-shot pause marker.
  disconnected();
  bluetooth_command("RECONNECT"); bluetooth_task(); assert(automatic && pending);

  reset(); connect_saved(); bluetooth_command("DISCONNECT");
  close_started_at = test_now + 1; // A clock tick inside close_link must not underflow into immediate recovery.
  bluetooth_task(); assert(!rebooted);
  close_started_at = 0xffffff00u; test_now = uint32_t(close_started_at + 1999);
  bluetooth_task(); assert(!rebooted); // Cancellation deadline also survives timer rollover.
  ++test_now;
  try { bluetooth_task(); assert(false); } catch (int) {}
  assert(rebooted);

  reset(); connect_saved();
  classic_failure(ERROR_CODE_UNSUPPORTED_FEATURE_OR_PARAMETER_VALUE);
  bluetooth_task(); assert(pending && requested_mode == HID_PROTOCOL_MODE_BOOT);
  bluetooth_command("DISCONNECT"); classic_failure(ERROR_CODE_UNSUPPORTED_FEATURE_OR_PARAMETER_VALUE);
  bluetooth_task(); assert(!active() && !retry_classic_boot); // Cancel must suppress boot fallback.

  puts("PASS: Classic SDP cancellation, deferred forget, timeout recovery, reconnect grace, cancellation-safe boot fallback");
}
