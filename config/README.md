# Standalone Kanata configurations

The Pico can run the mappings in the project's current `kanata.kbd` without
Kanata or a companion program running on the USB host. The build uses Kanata's
actual **v1.12.0 parser** and a `no_std` port of its keyberon mapping engine.
Aliases, layer names, key assignments, timeouts, macros, and virtual keys are
read from the config; none of the user's mappings are hard-coded in firmware.

**This is not a complete implementation of the entire Kanata language.** The
current file is accepted unchanged, and supported future edits use the same
parser and mapping algorithms. Features outside the implemented runtime are
rejected with an error. Adding such a feature requires extending the port.
Newer Kanata syntax is not automatically supported by this pinned version.

## Build and change a config

With the Pico tools from the main README, install Rust and its soft-float Arm
target (the SDK uses the soft-float calling convention):

```powershell
rustup target add thumbv8m.main-none-eabi
.\tools\build-kanata.ps1
```

The script defaults to `kanata.kbd` in the project root. To use another file:

```powershell
.\tools\build-kanata.ps1 -Config configs/my-keyboard.kbd
```

It builds and verifies both images:

| Image | USB interfaces |
| --- | --- |
| `build/pico2w-1.2-kanata-config.uf2` | Boot keyboard, optional mapped mouse, configuration serial |
| `build/pico2w-1.2-kanata-keyboard-only.uf2` | Boot keyboard and optional mapped mouse; no serial |

Flash with BOOTSEL as described in the main README. First use the configuration
image to pair the Bluetooth keyboard. Normal UF2 updates preserve pairing
storage. **After editing the .kbd file, rerun the script and flash the new UF2.**
Config updates are compiled into firmware; the serial page does not upload
`.kbd` files. `include` files are tracked too. With direct CMake builds, changing
the config or its includes automatically reruns the compiler on the next build.

When mouse actions are present, both images expose a mouse interface in addition
to the boot keyboard on interface 0. A simple keyboard-only USB host, including
some converters, may ignore that interface. A config without mouse actions
retains the original USB interface layout. The `keyboard-only` filename means
that serial is omitted; it does not suppress actions from the supplied config.

The serial page displays the embedded Kanata version, layer count, mapped key
count, mouse capability, and a config fingerprint after opening the port. This
distinguishes old and updated firmware. The fingerprint is an identifier,
not a cryptographic integrity check.

For direct CMake use, supply:

```powershell
cmake -S firmware/pico_keyboard_adapter -B build/my-keymap -G Ninja `
  -DPICO_BOARD=pico2_w -DCMAKE_BUILD_TYPE=Release `
  -DKEYBOARD_ADAPTER_KANATA_CONFIG=C:/path/to/my-keyboard.kbd
cmake --build build/my-keymap
```

Leaving `KEYBOARD_ADAPTER_KANATA_CONFIG` empty builds the original passthrough
behavior and needs no Rust tools. The legacy XIAO firmware is unchanged.

## Compatibility

| Feature | Support |
| --- | --- |
| `defsrc`, `deflayer`, `deflayermap` | Yes |
| `defalias`, `defvar`, templates, `t!`, top-level `include` | Yes, through the upstream parser |
| Standard USB keyboard keys, modifiers and modified keys such as `C-ins` | Yes |
| Transparent/source/no-op keys, layer toggle and switch, `multi`, key/layer release | Yes |
| Ordinary, press, release and order tap-hold variants, timeouts and prior-idle settings | Yes, using the upstream engine |
| One-shots, eager/lazy tap dance, `defchords`, forks, switches without callbacks | Yes |
| Macros with key presses, releases and integer delays; repeating macros | Yes |
| Virtual keys, on-press/on-release press/release/tap/toggle | Yes |
| Mouse buttons, taps, movement, acceleration and speed modifiers | Yes |
| Mouse wheel actions | Whole notches: distance must be a multiple of Kanata's 120 units |
| Clipboard, commands, Unicode OS injection, TCP messages, OS device settings | Rejected: require host facilities |
| `defchordsv2`, `defseq`, overrides, caps-word, dynamic macros, custom tap-hold callbacks, unmod/unshift, live reload | Not yet implemented; rejected |
| Consumer/media outputs, arbitrary non-keyboard-page keycodes | Rejected |

Supported `defcfg` options: `process-unmapped-keys`, `block-unmapped-keys`,
`concurrent-tap-hold`, `delegate-to-first-layer`, `trans-resolution-behavior-v2`,
`rapid-event-delay`, `tap-hold-require-prior-idle`,
`movemouse-inherit-accel-state`, and `log-layer-changes` (desktop logging has no
USB keyboard effect). Other options are rejected rather than ignored.

The port accepts up to 16 layers and bounded config complexity; flash capacity
is checked by the firmware build. Runtime queues and state capacities retain
the upstream engine's limits. The USB keyboard still has six-key rollover and
10 ms interrupt polling. Mouse output uses a separate 1 ms report interface.
Bluetooth snapshots cannot reveal the original order of simultaneous key
changes; modifiers are processed first on press and last on release.
Disconnect resets pending actions, virtual modifiers, layers and mouse buttons.

## Verification

```powershell
.\tools\test-kanata.ps1
```

Tests cover the captured initial config, a tick-by-tick comparison between the
upstream parsed layout and generated runtime layout, repeated window-switcher
macros, layer switching, tap/hold, modifier releases, mouse acceleration and
scrolling, changed configs, includes, rejection without replacing prior output,
and generation of future action types. The script also runs the upstream
keyberon unit tests. `tests/configs/current-keyboard.kbd` is an independent
regression fixture, so editing the user's root config does not rewrite the tests.

The build script checks each generated UF2's USB interfaces and reserved flash
boundaries. Physical radio behavior, typing latency, mouse behavior and converter
enumeration still need testing on hardware; the software tests do not establish
universal Kanata compatibility.

Source provenance and licensing are in [PORT.md](../third_party/kanata/PORT.md).
