# Bluetooth keyboard to USB adapter

Use a **Raspberry Pi Pico 2 W** to connect one **Bluetooth Classic or Bluetooth Low Energy (BLE) keyboard** and send its keys to a computer or converter as a standard USB boot keyboard. The Pico handles Bluetooth pairing itself; the USB host does not need Bluetooth support. Its built-in radio and USB port are all you need; no external Bluetooth module or GPIO wiring is required.

The original Seeed Studio XIAO nRF52840 firmware is still in `firmware/keyboard_adapter`. Its build instructions, verified TMK image, and hardware history are in [README-XIAO.md](README-XIAO.md). XIAO remains BLE only. The Pico firmware is a separate Pico SDK application, not an Arduino board selection for the old sketch.

## Flash the Pico 2 W

Two Pico images are provided in this workspace:

| Image | Purpose |
| --- | --- |
| [pico2w-1.1-config.uf2](build/pico2w-1.1-config.uf2) | USB serial configuration page plus boot keyboard; flash this first |
| [pico2w-1.1-keyboard-only.uf2](build/pico2w-1.1-keyboard-only.uf2) | One boot keyboard on USB interface 0, without serial, for TMK and other simple USB hosts |

1. Hold **BOOTSEL** while connecting the Pico to USB with a data cable.
2. Release BOOTSEL when the **RP2350** drive appears.
3. Copy the **Pico configuration UF2** to that drive. It restarts automatically.
4. Open [interface/index.html](interface/index.html) in desktop Chrome/Edge or Android Chrome. Click **Open adapter port** and select **Pico 2 W Keyboard Adapter** (desktop systems may show a generic USB serial name). Android uses USB access; select **USB (Android)** manually if the serial chooser finds no devices, then approve Android's USB permission.
5. Put your keyboard into Bluetooth pairing mode, click **Scan**, choose the **BLE** or **Classic** entry, then click **Connect selected**. Scanning lasts about 22 seconds, including Classic device-name lookup. A dual-mode keyboard may appear twice.
6. If a code appears, type all six digits on the Bluetooth keyboard, including leading zeroes, and press Enter. Approve numeric comparison in the page if requested.
7. Wait for **Keyboard ready** and `Keyboard saved; automatic reconnect enabled` in Adapter messages. You can then close the page and move the Pico to another USB host.

Pair the keyboard with the Pico even if you previously paired it with the XIAO. Pairing keys belong to each adapter. Keep the keyboard on the Bluetooth profile paired with the Pico, and wake it with a key press when reconnecting.

For a TMK converter, first pair and save using the configuration image, then enter BOOTSEL again and flash the **Pico keyboard-only UF2**. The saved keyboard and both types of pairing keys remain in flash across these two builds. To reconfigure, flash the configuration image again. A full flash erase removes pairings.

Both Pico builds default to an eight-byte USB control endpoint and eight-byte keyboard input reports without report IDs. The keyboard-only build omits serial entirely, so it cannot use the page. **The Pico port is compiled and software-tested, but pairing, reconnection, and TMK enumeration still require testing on the Pico hardware.** The working XIAO TMK image is for a different processor and must not be flashed to the Pico.

### Android configuration page

Use the updated, self-contained `interface/index.html`. Automatic connection
uses **WebUSB on Android** and Web Serial on desktop; the connection selector
also lets you choose either method explicitly. Android's serial chooser can be
present without showing the adapter's wired USB port. Keyboard input uses its
own USB interface, so typing can work while that chooser is empty.

The page needs a secure browser context: use HTTPS, or localhost **on the phone**.
A plain `http://<computer-ip>/...` address over Wi-Fi is not a secure context.
If opening a downloaded HTML file through Android's file viewer does not give
Chrome access to USB, open an HTTPS-hosted copy instead. The page explains this
before requesting access when the context is insecure.

Keep a **configuration** image installed, such as `pico2w-1.2-kanata-config.uf2`.
An image named `keyboard-only` has no configuration interface even though it
can type normally. The Android connection change needs no new firmware if a
configuration image is already installed. WebUSB claims only the CDC serial
interfaces; it does not claim the keyboard/mouse interfaces or reset the device.
Close other USB/serial apps if Android reports that the interface is in use.

Browser transport regression tests, including a mocked Android device and
desktop serial port, can be run with `node tests/adapter_transport_test.cjs`.
They do not replace a check on the actual phone and adapter.

## Kanata keymaps on the Pico

Standalone config support is available in firmware **1.2**. The root
`kanata.kbd` compiles unchanged, including its five layers, tap-hold keys,
virtual-modifier Alt-Tab/Ctrl-Tab macros, and mouse layer. Edit the file and run
`.\tools\build-kanata.ps1`, then flash the new UF2 to apply future changes.
No Kanata process is needed on the USB host.

The generated images are [configuration + keymap](build/pico2w-1.2-kanata-config.uf2)
and [keymap without serial](build/pico2w-1.2-kanata-keyboard-only.uf2).
Mouse actions add a separate USB mouse interface to either image. Existing
single-interface passthrough images above remain available for simple USB hosts.

This uses Kanata v1.12.0's parser and mapping engine, with an explicit supported
subset. It does **not** claim 100% support for every Kanata configuration;
unsupported features fail the build. See the [configuration guide](config/README.md)
for installation, future edits, compatibility limits and tests. Hardware testing
is still required for these images.

## Supported keyboards

- Bluetooth Classic HID keyboards, including Secure Simple Pairing and legacy PIN pairing.
- BLE HID over GATT keyboards with supported keyboard report maps; discovery falls back to boot input if necessary.
- Standard keys and modifiers, including report IDs, keyboard bitmaps, split reports, releases, and six-key USB rollover.
- One connected keyboard at a time, with flash bond storage and automatic reconnection after power-up or link loss. BLE private addresses are resolved using stored identity keys.

Media keys, Bluetooth mice, gamepads, proprietary wireless receivers, and keyboard LED feedback are not forwarded. Kanata-enabled images can generate USB mouse actions from keyboard mappings. This is a Bluetooth keyboard host, not a general Bluetooth USB dongle. Unusual HID descriptors may need additional support. Nearby devices can appear in the scan even when they are not keyboards. Classic devices that do not return a name can be selected by address.

**Disconnect keyboard** cancels an in-progress connection and pauses reconnection until reboot or **Reconnect saved keyboard**. Disconnect before scanning for a replacement keyboard. **Clear saved pairings** stops reconnection and disconnects/cancels first, then removes BLE bonds, Classic link keys, and the remembered keyboard; it works while connecting too. If a keyboard still holds its old bond, remove that pairing on the keyboard or use a fresh Bluetooth profile before pairing again.

Firmware **1.1** fixes Classic attempts getting stuck during service discovery. Classic reconnection first allows eight seconds for the keyboard to initiate its own connection (wake it with a key press), then tries an outgoing connection. Disconnect sends the Classic create-connection cancellation as well as HID/ACL disconnect requests. If the stack does not complete cancellation within two seconds, the adapter restarts with automatic reconnection paused. An explicit Clear request is completed before this recovery restart. Reopen the serial port afterward; use **Reconnect saved keyboard** to resume, or **Scan** to pair again. A normal unplug/replug resumes reconnection when a saved pairing remains.

The Pico has one green LED: solid means USB is configured and the keyboard is ready; a slow blink means USB is configured but the keyboard is not ready; a fast blink means USB is not configured. The XIAO RGB indicators described in the legacy guide do not apply to the Pico.

## Build from source

Use [Raspberry Pi's Pico SDK tools](https://www.raspberrypi.com/documentation/microcontrollers/c_sdk.html) or the official Pico VS Code extension. You need **Pico SDK 2.2.0 or newer**, CMake, Ninja, Python 3, an Arm GNU toolchain supporting Cortex-M33, and the SDK's picotool and pioasm tools (prebuilt tools or a host C++ compiler to build them). This port was built with SDK **2.2.0** and Arm GCC **14.2.1**.

In a terminal with those tools on PATH, run from this repository. For PowerShell:

```powershell
git clone --branch 2.2.0 --depth 1 https://github.com/raspberrypi/pico-sdk.git build/pico-sdk
git -C build/pico-sdk submodule update --init --depth 1 lib/btstack lib/cyw43-driver lib/tinyusb lib/mbedtls lib/lwip
$env:PICO_SDK_PATH = (Resolve-Path build/pico-sdk).Path
cmake -S firmware/pico_keyboard_adapter -B build/pico2w-config -G Ninja -DPICO_BOARD=pico2_w -DCMAKE_BUILD_TYPE=Release
cmake --build build/pico2w-config
```

If you already have the SDK installed, set `PICO_SDK_PATH` to that checkout instead. You may need `PICO_TOOLCHAIN_PATH` pointing to the Arm toolchain directory and `picotool_DIR` / `pioasm_DIR` pointing to the directories containing their CMake package files. Initialize SDK submodules even though this application does not use Wi-Fi: SDK 2.2.0 exposes its polling radio target only when lwIP is present.

The result is `build/pico2w-config/pico_keyboard_adapter.uf2`. For the keyboard-only variant:

```powershell
cmake -S firmware/pico_keyboard_adapter -B build/pico2w-keyboard-only -G Ninja -DPICO_BOARD=pico2_w -DCMAKE_BUILD_TYPE=Release -DKEYBOARD_ADAPTER_KEYBOARD_ONLY=ON
cmake --build build/pico2w-keyboard-only
```

`KEYBOARD_ADAPTER_LEGACY_CONTROL=ON` is the default. Set it to `OFF` for a normal 64-byte control endpoint if needed, using a separate build directory. USB stack C and C++ sources share the same configuration.

The firmware uses the Pico SDK's polling architecture on core 0, so Bluetooth callbacks, USB work, and flash persistence run on the same core. If changing to background callbacks or adding a second core, introduce synchronization around shared state and flash access. Bond and identity storage use the SDK's BTstack flash banks near the end of flash, with its RP2350 erratum reservation intact.

## Configuration protocol

The browser talks through USB CDC at 115200 baud. Commands are ASCII lines:

| Command | Effect |
| --- | --- |
| `SCAN` | Scan for BLE and Classic devices; requires a disconnected keyboard |
| `CONNECT n` | Pair/connect to device index `n` from the current scan |
| `DISCONNECT` | Cancel/disconnect and pause reconnection |
| `RECONNECT` | Reconnect the saved keyboard |
| `CLEAR_BONDS` | Stop connecting, disconnect, then erase both transports' bonds and the saved identity |
| `CONFIRM YES` / `CONFIRM NO` | Answer numeric comparison within 30 seconds |
| `STATUS` | Report firmware capabilities and connection status |

Responses start with `DEVICE`, `STATUS`, `PASSKEY`, `INFO`, `ERROR`, or `KEYMAP` and use tab-separated fields. Pico device records are `DEVICE<TAB>index<TAB>address<TAB>rssi<TAB>name<TAB>transport`, with transport `BLE` or `Classic`. Firmware 1.2 adds `KEYMAP<TAB>kanata<TAB>version<TAB>fingerprint<TAB>layers<TAB>mapped-keys<TAB>mouse-enabled` (or `KEYMAP<TAB>passthrough`) to `STATUS`. The page also accepts the XIAO's original five-field device records, treating them as BLE. Close the browser port before another program tries to open it. If Web Serial is unavailable for a local file, serve the interface from localhost.

## Verification

Host tests cover the existing parser, XIAO persistence, USB control state and enumeration trace, plus Pico HOGP/HIDP framing, Classic saved-address records, report-ID merging, releases, reconnect reset, and malformed packets:

```powershell
cmake -S tests -B build/host-tests -G Ninja
cmake --build build/host-tests
ctest --test-dir build/host-tests --output-on-failure
```

Run those commands with a host C++ compiler on PATH, not the Arm cross-compiler. Hardware checks still needed: pair a BLE keyboard and a Classic keyboard separately; type keys and modifiers; disconnect while holding a key; unplug/replug for reconnect; swap between the two UF2 builds; test the keyboard-only image through TMK.

To include the connection-control regression suite, configure the host tests with `-DBTSTACK_PATH=<PICO_SDK_PATH>/lib/btstack`. This compiles the actual Pico connection command/event/task code with simulated radio and flash calls, covering pending Classic SDP cancellation, Clear during connection, missing completion events, late successful connections, recovery-reboot pause, and cancellation-safe boot fallback. It does not emulate the physical radio or prove reconnection with a particular keyboard.

Check the descriptors embedded in the generated images with:

```powershell
python tests/verify_pico_usb.py build/pico2w-config/pico_keyboard_adapter.uf2
python tests/verify_pico_usb.py build/pico2w-keyboard-only/pico_keyboard_adapter.uf2 --keyboard-only
```

These checks verify the RP2350 UF2 family, eight-byte control endpoint, boot keyboard on interface 0, expected CDC presence, and that firmware blocks do not overlap the reserved pairing storage.
