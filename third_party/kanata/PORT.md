# Kanata sources

Upstream: https://github.com/jtroo/kanata

Version: v1.12.0, commit `02242ef761ef43b860eac30067ce86904be7d466`.

`parser` is the upstream LGPL-3.0-only configuration parser. Its license is
provided in `LICENSE`. `keyberon` is the upstream MIT mapping engine, with its
license in `keyberon/LICENSE`.

Local keyberon portability changes: conditional `no_std`, explicit `alloc`
imports, use of `core` for platform-independent APIs, and a `BTreeMap` for
the chord lookup table in place of the desktop hash map. Layout, tap-hold,
macro, layer, one-shot, tap-dance, and switch algorithms are retained.

Two public opcode accessors preserve validated switch bytecode in static
firmware data. Parser portability additions expose its USB page/code table on
all build hosts, expose the override emptiness check for validation, and add a
`pico` feature using the existing Linux/internal key numbering consistently
across build hosts. Desktop key numbering otherwise remains unchanged.

The compiler and runtime in this repository are LGPL-3.0-only; the runtime's
mouse and virtual-key logic is adapted from Kanata's `src/kanata/mod.rs`.
Distributions must retain these notices and provide the corresponding source
and relinking/build materials required by the licenses.
