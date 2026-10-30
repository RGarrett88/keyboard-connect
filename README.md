# XIAO nRF52840 BLE keyboard adapter

This project makes a Seeed Studio XIAO nRF52840 pair with **one Bluetooth Low Energy (BLE) keyboard** and present it to the computer as a standard USB keyboard. The host computer's Bluetooth stack does not pair with or manage the keyboard. A small browser interface scans, selects, pairs, disconnects, and clears bonds through the XIAO's USB serial port.

## What it supports

- BLE keyboards implementing HID over GATT with boot keyboard input or a supported standard HID report map.
- One keyboard connected at a time.
- Standard key and modifier reports over USB, including key releases.
- Passkey entry and numeric comparison through the browser interface.
- Bond storage on the XIAO via the Bluefruit stack.
- Automatic reconnection to the last successfully connected keyboard after power-up, link loss, or moving the adapter to another USB host.

The nRF52840 radio supports BLE, so a Bluetooth Classic only keyboard cannot connect. The firmware accepts Boot Keyboard Input without requiring Boot Keyboard Output, and also decodes ordinary HID keyboard arrays and bitmap inputs, including reports with IDs. It sends up to six simultaneous ordinary keys plus modifiers over USB; larger combinations produce USB rollover. Media controls and Caps Lock LED feedback are not forwarded. Unusual HID descriptor formats may still require additional support.

## Build and flash

1. Install [Arduino IDE](https://www.arduino.cc/en/software) and add Seeed's [boards manager URL](https://files.seeedstudio.com/arduino/package_seeeduino_boards_index.json).
2. Install **Seeed nRF52 Boards** and select the exact board variant, **Seeed XIAO nRF52840** or **Seeed XIAO nRF52840 Sense**. Use the non-mbed package because the sketch uses Bluefruit and Adafruit TinyUSB. Seeed's [board setup guide](https://wiki.seeedstudio.com/XIAO_BLE/) covers board and port selection. The board used for this project identifies as the **Sense** variant. Its COM number can change between application and bootloader modes.
3. Open [firmware/keyboard_adapter/keyboard_adapter.ino](firmware/keyboard_adapter/keyboard_adapter.ino) in Arduino IDE, then compile and upload it. The firmware uses libraries bundled with the Seeed nRF52 board package.
4. If USB serial upload is unavailable, double press the XIAO reset button to enter its UF2 bootloader, then copy the compiled `.uf2` file to the root of the XIAO USB drive. The board restarts automatically. [Zephyr's XIAO board guide](https://docs.zephyrproject.org/latest/boards/seeed/xiao_ble/doc/index.html) documents the bootloader behavior.

## Connect a keyboard

1. Plug the XIAO into the computer with a data capable USB cable.
2. Open [interface/index.html](interface/index.html) in a current Chrome or Edge browser. If the browser disallows Web Serial from a local file, serve this folder from `localhost` with any static file server and open the same page there.
3. Click **Open adapter port** and choose the XIAO serial port. Close Arduino Serial Monitor first, if it is open.
4. Put the BLE keyboard into pairing mode, click **Scan**, select its entry, then click **Connect selected**.
5. If a six digit code appears, type it on the Bluetooth keyboard and press Enter. If the page asks whether two codes match, confirm there. Once **Keyboard ready** appears, key presses should arrive as normal USB keyboard input.

Firmware 0.3 saves the last keyboard that reaches **Keyboard ready**. After installing this update, connect your keyboard through the page once and wait for `Keyboard saved; automatic reconnect enabled`. You can then close the page, unplug the XIAO, and connect it to another USB host. It scans for that keyboard and restores the encrypted connection automatically. Wake the keyboard with a key press if necessary, and keep it on the same Bluetooth profile paired with the XIAO.

The chosen identity is stored in the XIAO's internal flash, alongside the existing Bluefruit pairing keys. Its identity resolving key allows matching changing private Bluetooth addresses. Connecting a different keyboard successfully replaces the remembered choice. **Disconnect** and **Scan** pause automatic reconnection for the current power session; **Reconnect saved keyboard** resumes it. **Clear saved pairings** removes both the selected identity and the pairing keys.

Before uploading a firmware update, click **Close port** in the page (or close the browser tab) so Arduino can use the serial port. Reload the page after updating the interface files. Reopen the sketch if Arduino IDE prompts about external changes; all `.h` and `.cpp` files in its folder are part of the firmware.

## USB serial protocol

Commands are ASCII lines at 115200 baud:

| Command | Effect |
| --- | --- |
| `SCAN` | Clear the visible list and scan for BLE devices |
| `CONNECT n` | Connect to device index `n` from the current scan |
| `DISCONNECT` | Disconnect and stop reconnecting |
| `RECONNECT` | Resume scanning for the remembered keyboard |
| `CLEAR_BONDS` | Erase saved BLE pairings and remembered keyboard while disconnected |
| `CONFIRM YES` / `CONFIRM NO` | Answer numeric comparison within 30 seconds |
| `STATUS` | Return connection status |

Responses are tab separated lines beginning with `DEVICE`, `STATUS`, `PASSKEY`, `INFO`, or `ERROR`. `INFO` includes HID discovery details and Bluetooth disconnect reason codes. The device list includes all nearby connectable BLE devices because keyboards do not always advertise the HID service. Selecting a device that is not a supported keyboard produces an error after connecting, then stops reconnecting automatically.

## TMK USB-USB converter and simple USB hosts

The [TMK USB-USB converter](https://github.com/tmk/tmk_keyboard/blob/master/converter/usb_usb/README.md#limitation) supports boot-protocol keyboards. Firmware 0.5 has two USB builds:

| Build | USB interfaces | Use |
| --- | --- | --- |
| `keyboard_adapter-0.5-config.uf2` | USB serial and boot keyboard | Pairing and configuration through the HTML page; default Arduino IDE build |
| `keyboard_adapter-0.5-keyboard-only.uf2` | One boot keyboard on interface 0 | TMK converter or other simple USB keyboard hosts |

Connect and save a keyboard using the configuration build first. Then flash the keyboard-only UF2 using the XIAO bootloader drive. Pairing keys and the remembered keyboard remain in internal flash, so the adapter can reconnect without the page.

The keyboard-only build has no serial port and cannot connect to the HTML page. To change the saved keyboard, double press reset and flash the configuration UF2, configure it through the page, then reinstall the keyboard-only UF2. The UF2 bootloader remains available in either build.

**Use `keyboard_adapter-0.6-tmk-ep0-8.uf2` with the TMK converter. This build is verified working on the user's hardware.** It uses an eight-byte **control endpoint (EP0)** as well as the eight-byte keyboard input endpoint. Firmware 0.5's 64-byte control endpoint failed to enumerate through that converter. The compiled USB control buffer and device descriptor were checked to confirm eight bytes in both places in 0.6. Saved pairing keys and the remembered keyboard are preserved when flashing this image.

Building the verified TMK variant requires `compiler.c.extra_flags=-DCFG_TUD_ENDPOINT0_SIZE=8` and `compiler.cpp.extra_flags=-DKEYBOARD_ADAPTER_KEYBOARD_ONLY=1 -DKEYBOARD_ADAPTER_LEGACY_CONTROL=1 -DCFG_TUD_ENDPOINT0_SIZE=8`. Both C and C++ USB sources must be rebuilt with the same control packet size. Use the existing 0.5 configuration image to return to the browser interface, then reinstall the 0.6 TMK image after changing settings.

To compile the keyboard-only variant yourself, define `KEYBOARD_ADAPTER_KEYBOARD_ONLY=1` in `compiler.cpp.extra_flags`, or change its default to `1` near the top of the sketch before using Arduino IDE. Both builds send eight-byte reports without report IDs, use an eight-byte interrupt endpoint, handle keyboard `GET_REPORT` and LED output requests, and honor HID idle intervals. USB is detached while its descriptors are prepared to avoid partial enumeration during startup.

### USB connection indicators

Firmware 0.5 disables Bluefruit's connection LED and uses the XIAO's RGB LED for these states:

| Color | Meaning |
| --- | --- |
| Red | The USB host has not configured the adapter |
| Yellow | USB is configured; the Bluetooth keyboard is not ready yet |
| Green | USB is configured and the Bluetooth keyboard is ready |
| Blue flashes | USB input report transfers actually completed at the downstream host |
| Purple | The USB host suspended the adapter |

The separate battery charge LED is not used for these indicators. On a suspended USB connection, a pending key press requests remote wakeup if the host enabled it. USB descriptors are now prepared after SoftDevice initialization because the Nordic power transition can re-enable the USB pull-up; the host is then given one stable final attachment.

Firmware 0.6 replaces solid red with a repeated pulse group and a longer pause. Count the pulses to report the furthest enumeration stage reached during that power session:

| Red pulses | Furthest stage reached |
| --- | --- |
| 1 | No completed standard descriptor request recorded |
| 2 | Device descriptor handled |
| 3 | USB address assigned |
| 4 | Configuration descriptor handled |
| 5 | USB was configured, then became unconfigured again |

The trace survives bus resets in RAM but resets when power is removed. Nordic handles USB addresses in hardware, so address assignment is also sampled from its USB address register.

## Development status

Firmware 0.2 was verified typing on the user's Keychron B11 Pro; firmware 0.3 was verified reconnecting after unplug/replug on a computer. The 0.4 and 0.5 keyboard-only builds worked directly on a computer but failed to enumerate through the user's TMK USB-USB converter. **Firmware 0.6 with the eight-byte control endpoint is verified working through TMK.** It retains automatic Bluetooth reconnection and records enumeration progress in red pulse groups. Builds use Seeed nRF52 Boards 1.1.13 and bundled TinyUSB 1.7.0.

Parser tests are in [tests/hid_keyboard_parser_test.cpp](tests/hid_keyboard_parser_test.cpp). They build with a host C++11 compiler together with `firmware/keyboard_adapter/HidKeyboardParser.cpp` and cover keyboard arrays, bitmap keys, modifiers, report IDs, releases, malformed data, and USB rollover.

Persistence tests in [tests/remembered_keyboard_test.cpp](tests/remembered_keyboard_test.cpp) compile the actual `RememberedKeyboard.cpp` with `tests/fakes` on the include path. They simulate power cycles, changing private addresses, interrupted writes, corrupted records, absent bonds, and forgetting a keyboard. The filesystem and address resolver are test doubles; actual flash storage and BLE reconnection still need the hardware checks above.

USB class-state tests in [tests/usb_keyboard_state_test.cpp](tests/usb_keyboard_state_test.cpp) verify control-report responses, reserved-byte handling, LED writes, HID idle timing, timer rollover, and key releases.

[Enumeration trace tests](tests/usb_enumeration_trace_test.cpp) verify stage tracking through descriptor requests, Nordic address assignment, host retries, and unconfiguration.
