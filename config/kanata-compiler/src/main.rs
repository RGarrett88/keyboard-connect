// SPDX-License-Identifier: LGPL-3.0-only
// Uses the pinned upstream parser; this is a serializer, not a .kbd parser.
use kanata_keyberon::{action::*, key_code::KeyCode};
use kanata_parser::{cfg, cfg::sexpr::{self, SExpr}, custom_action::*, keys::{OsCode, PageCode}, layers::KEYS_IN_ROW};
use std::{collections::BTreeSet, fmt::Write, path::{Path, PathBuf}};

type Ac<'a> = Action<'a, &'a CustomAction>;
type Result<T> = std::result::Result<T, String>;

#[derive(Default)]
struct Generator { mouse: bool, nodes: usize, output_keys: BTreeSet<KeyCode> }

impl Generator {
    fn key(&mut self, k: KeyCode) -> Result<String> {
        self.output_keys.insert(k);
        if button(k) != 0 { self.mouse = true; }
        else if k != KeyCode::ErrorUndefined && k != KeyCode::No && usage(k).is_none() { return Err(format!("key {k:?} has no USB keyboard-page representation")); }
        Ok(format!("KeyCode::{k:?}"))
    }
    fn keys(&mut self, keys: &[KeyCode]) -> Result<String> {
        Ok(keys.iter().map(|k| self.key(*k)).collect::<Result<Vec<_>>>()?.join(","))
    }
    fn custom(&mut self, c: &CustomAction) -> Result<String> {
        use CustomAction::*;
        let direction = |d: MoveDirection| match d { MoveDirection::Up => 0, MoveDirection::Down => 1, MoveDirection::Left => 2, MoveDirection::Right => 3 };
        let wheel = |d: MWheelDirection| match d { MWheelDirection::Up => 0, MWheelDirection::Down => 1, MWheelDirection::Left => 2, MWheelDirection::Right => 3 };
        let button = |b: Btn| match b { Btn::Left => 1, Btn::Right => 2, Btn::Mid => 4, Btn::Forward => 16, Btn::Backward => 8 };
        let fake = |coord: &Coord, action: &FakeKeyAction, release: bool| {
            let a = match action { FakeKeyAction::Press => 0, FakeKeyAction::Release => 1, FakeKeyAction::Tap => 2, FakeKeyAction::Toggle => 3 };
            format!("Custom::Virtual {{ row: {}, col: {}, action: {a}, on_release: {release} }}", coord.x, coord.y)
        };
        Ok(match c {
            FakeKey { coord, action } => fake(coord, action, false),
            FakeKeyOnRelease { coord, action } => fake(coord, action, true),
            Mouse(b) => { self.mouse = true; format!("Custom::Button({}, false)", button(*b)) },
            MouseTap(b) => { self.mouse = true; format!("Custom::Button({}, true)", button(*b)) },
            MWheel { direction, interval, distance, inertial_scroll_params: None } => {
                if distance % 120 != 0 { return Err("Pico USB wheel output requires distances in whole 120-unit notches".into()); }
                self.mouse = true; format!("Custom::Wheel({}, {interval}, {distance})", wheel(*direction))
            },
            MWheelNotch { direction } => { self.mouse = true; format!("Custom::WheelNotch({})", wheel(*direction)) },
            MoveMouse { direction: d, interval, distance } => {
                self.mouse = true; format!("Custom::Move({}, {interval}, 0, {distance}, {distance})", direction(*d))
            },
            MoveMouseAccel { direction: d, interval, accel_time, min_distance, max_distance } => {
                self.mouse = true; format!("Custom::Move({}, {interval}, {accel_time}, {min_distance}, {max_distance})", direction(*d))
            },
            MoveMouseSpeed { speed } => { self.mouse = true; format!("Custom::Speed({speed})") },
            Cmd(_) | CmdLog(..) | CmdOutputKeys(_) | ClipboardSet(_) | ClipboardCmdSet(_)
            | ClipboardSave(_) | ClipboardRestore(_) | ClipboardSaveSet(..) | ClipboardSaveCmdSet(..)
            | ClipboardSaveSwap(..) | Unicode(_) | PushMessage(_) => return Err(format!("host-only action is unavailable on standalone Pico: {c:?}")),
            _ => return Err(format!("Pico runtime does not yet implement {c:?}; refusing to change its behavior")),
        })
    }
    fn sequence(&mut self, events: &[SequenceEvent<'_, &CustomAction>]) -> Result<String> {
        let mut out = Vec::new();
        for e in events {
            use SequenceEvent::*;
            out.push(match e {
                NoOp => "SequenceEvent::NoOp".into(),
                Press(k) => format!("SequenceEvent::Press({})", self.key(*k)?),
                Release(k) => format!("SequenceEvent::Release({})", self.key(*k)?),
                Tap(k) => format!("SequenceEvent::Tap({})", self.key(*k)?),
                Delay { duration } => format!("SequenceEvent::Delay {{ duration: {duration} }}"),
                Custom(c) => format!("SequenceEvent::Custom(&{})", self.custom(c)?),
                Complete => "SequenceEvent::Complete".into(),
                _ => return Err("unsupported upstream sequence event".into()),
            });
        }
        Ok(format!("&(&[{}] as &[SequenceEvent<'static, Custom>])", out.join(",")))
    }
    fn action(&mut self, a: &Ac<'_>, depth: usize) -> Result<String> {
        self.nodes += 1;
        if depth > 64 || self.nodes > 150_000 { return Err("configuration exceeds Pico compiler complexity limit".into()); }
        use Action::*;
        Ok(match a {
            NoOp => "Action::NoOp".into(), Trans => "Action::Trans".into(), Src => "Action::Src".into(),
            KeyCode(k) => format!("Action::KeyCode({})", self.key(*k)?),
            MultipleKeyCodes(ks) => format!("Action::MultipleKeyCodes(&(&[{}] as &[KeyCode]))", self.keys(ks)?),
            MultipleActions(acs) => {
                let xs = acs.iter().map(|a| self.action(a, depth + 1)).collect::<Result<Vec<_>>>()?;
                format!("Action::MultipleActions(&(&[{}] as &[Action<'static, Custom>]))", xs.join(","))
            },
            Layer(n) => format!("Action::Layer({n})"), DefaultLayer(n) => format!("Action::DefaultLayer({n})"),
            Sequence { events } => format!("Action::Sequence {{ events: {} }}", self.sequence(events)?),
            RepeatableSequence { events } => format!("Action::RepeatableSequence {{ events: {} }}", self.sequence(events)?),
            CancelSequences => "Action::CancelSequences".into(), Repeat => "Action::Repeat".into(),
            ReleaseState(s) => format!("Action::ReleaseState({})", match s {
                ReleasableState::KeyCode(k) => format!("ReleasableState::KeyCode({})", self.key(*k)?),
                ReleasableState::Layer(l) => format!("ReleasableState::Layer({l})"),
            }),
            HoldTap(h) => {
                let config = match h.config {
                    HoldTapConfig::Default => "HoldTapConfig::Default".into(),
                    HoldTapConfig::HoldOnOtherKeyPress => "HoldTapConfig::HoldOnOtherKeyPress".into(),
                    HoldTapConfig::PermissiveHold => "HoldTapConfig::PermissiveHold".into(),
                    HoldTapConfig::Order { buffer } => format!("HoldTapConfig::Order {{ buffer: {buffer} }}"),
                    _ => return Err("custom tap-hold callbacks are not yet portable to Pico".into()),
                };
                let tap = self.action(&h.tap, depth + 1)?;
                let hold = self.action(&h.hold, depth + 1)?;
                let timeout_action = self.action(&h.timeout_action, depth + 1)?;
                let reset = h.on_press_reset_timeout_to.map_or("None".into(), |n| format!("core::num::NonZeroU16::new({n})"));
                format!("Action::HoldTap(&HoldTapAction {{ timeout: {}, tap: {tap}, hold: {hold}, timeout_action: {timeout_action}, config: {config}, tap_hold_interval: {}, on_press_reset_timeout_to: {reset}, require_prior_idle: {:?} }})", h.timeout, h.tap_hold_interval, h.require_prior_idle)
            },
            Custom(c) => format!("Action::Custom({})", self.custom(c)?),
            OneShot(o) => format!("Action::OneShot(&OneShot {{ action: &{}, timeout: {}, end_config: OneShotEndConfig::{:?} }})", self.action(o.action, depth + 1)?, o.timeout, o.end_config),
            OneShotIgnoreEventsTicks(n) => format!("Action::OneShotIgnoreEventsTicks({n})"),
            TapDance(t) => {
                let actions = t.actions.iter().map(|a| self.action(a, depth + 1).map(|s| format!("&{s}"))).collect::<Result<Vec<_>>>()?;
                format!("Action::TapDance(&TapDance {{ actions: &[{}], timeout: {}, config: TapDanceConfig::{:?} }})", actions.join(","), t.timeout, t.config)
            },
            Chords(c) => {
                let chords = c.chords.iter().map(|(keys, a)| self.action(a, depth + 1).map(|s| format!("({keys}, &{s})"))).collect::<Result<Vec<_>>>()?;
                format!("Action::Chords(&ChordsGroup {{ coords: &{:?}, chords: &[{}], timeout: {} }})", c.coords, chords.join(","), c.timeout)
            },
            Fork(f) => format!("Action::Fork(&ForkConfig {{ left: {}, right: {}, right_triggers: &[{}] }})", self.action(&f.left, depth + 1)?, self.action(&f.right, depth + 1)?, self.keys(f.right_triggers)?),
            Switch(s) => {
                if s.init_fn.is_some() || !s.callbacks.is_empty() { return Err("switch callbacks require an embedded implementation".into()); }
                let mut cases = Vec::new();
                for (ops, action, mode) in s.cases {
                    let ops = ops.iter().map(|op| format!("OpCode::from_raw({})", op.raw())).collect::<Vec<_>>().join(",");
                    cases.push(format!("(&[{ops}], &{}, BreakOrFallthrough::{mode:?})", self.action(action, depth + 1)?));
                }
                format!("Action::Switch(&Switch {{ init_fn: None, callbacks: &[], cases: &[{}] }})", cases.join(","))
            },
        })
    }
}

// Inspect all files, including unused aliases. No OS options are silently ignored.
fn audit(path: &Path, files: &mut BTreeSet<PathBuf>) -> Result<()> {
    let path = path.canonicalize().map_err(|e| format!("{}: {e}", path.display()))?;
    if files.contains(&path) { return Ok(()); }
    if files.len() >= 64 { return Err("too many included configuration files".into()); }
    files.insert(path.clone());
    let text = std::fs::read_to_string(&path).map_err(|e| e.to_string())?;
    let exprs = sexpr::parse(&text, &path.to_string_lossy()).map_err(|e| format!("{e:?}"))?;
    for top in exprs {
        let xs = &top.t;
        let head = xs.first().and_then(|x| x.atom(None)).unwrap_or("");
        match head {
            "defsrc" | "deflayer" | "deflayermap" | "defalias" | "defvar" | "defvirtualkeys"
            | "deffakekeys" | "deftemplate" | "template-expand" | "t!" | "defchords" => {},
            "include" => for inc in &xs[1..] {
                let name = inc.atom(None).ok_or("include path must be a string")?.trim_matches('"');
                audit(&path.parent().unwrap().join(name), files)?;
            },
            "defcfg" => for pair in xs[1..].chunks(2) {
                let key = pair[0].atom(None).ok_or("defcfg key must be a string")?;
                if !supported_option(key) {
                    return Err(format!("{}:{}: defcfg option {key} is unsupported on standalone Pico", path.display(), pair[0].span().start.line + 1));
                }
            },
            _ => return Err(format!("{}: {head} is not supported by the Pico runtime", path.display())),
        }
        audit_actions(xs)?;
    }
    Ok(())
}
fn audit_actions(xs: &[SExpr]) -> Result<()> {
    for x in xs {
        if let SExpr::List(l) = x {
            let head = l.t.first().and_then(|x| x.atom(None)).unwrap_or("");
            if head == "defcfg" {
                for pair in l.t[1..].chunks(2) {
                    let key = pair[0].atom(None).ok_or("defcfg key must be a string")?;
                    if !supported_option(key) {
                        return Err(format!("unsupported standalone Pico defcfg option {key} inside a template"));
                    }
                }
            }
            if head == "include" {
                return Err("include inside a template is unsupported; use a top-level include".into());
            }
            if head.starts_with("def") && !matches!(head, "defcfg" | "defsrc" | "deflayer" | "deflayermap"
                | "defalias" | "defvar" | "defvirtualkeys" | "deffakekeys" | "deftemplate" | "defchords") {
                return Err(format!("unsupported standalone Pico declaration {head} inside a template"));
            }
            if head.starts_with("clipboard-") || matches!(head, "cmd" | "cmd-log" | "cmd-output-keys" | "unicode" | "push-msg") {
                return Err(format!("{}:{}: host-only action {head} is unavailable on standalone Pico", l.span.file_name, l.span.start.line + 1));
            }
            audit_actions(&l.t)?;
        }
    }
    Ok(())
}
fn supported_option(key: &str) -> bool {
    matches!(key, "process-unmapped-keys" | "block-unmapped-keys" | "concurrent-tap-hold"
        | "delegate-to-first-layer" | "trans-resolution-behavior-v2" | "rapid-event-delay"
        | "tap-hold-require-prior-idle" | "movemouse-inherit-accel-state" | "log-layer-changes")
}

fn compile(input: &Path, output: &Path) -> Result<()> {
    let mut files = BTreeSet::new();
    audit(input, &mut files)?;
    let cfg = cfg::new_from_file(input).map_err(|e| format!("{e:?}"))?;
    let layout = cfg.layout.b();
    if layout.layers.len() > 16 { return Err("Pico supports at most 16 logical layers".into()); }
    if layout.chords_v2.is_some() || !cfg.sequences.is_empty() || !cfg.overrides.is_empty() || cfg.input_devices.is_some() || cfg.zippy.is_some() || !layout.action_queue.is_empty() {
        return Err("configuration uses runtime metadata that is not yet supported on Pico".into());
    }
    let mut g = Generator::default();
    let mut out = String::from("// Generated by keyboard-connect-config; Kanata v1.12.0. Do not edit.\nuse kanata_keyberon::{action::*, key_code::KeyCode};\nuse crate::Custom;\n");
    writeln!(out, "pub const COLS: usize = {KEYS_IN_ROW};").unwrap();
    writeln!(out, "pub const SOURCE: [Action<'static, Custom>; COLS] = [").unwrap();
    for (col, a) in layout.src_keys.iter().enumerate() { writeln!(out, "{},", if receivable(col) { g.action(a, 0)? } else { "Action::NoOp".into() }).unwrap(); }
    out.push_str("];\npub const LAYERS: &[[[Action<'static, Custom>; COLS]; 2]] = &[\n");
    for layer in layout.layers {
        out.push_str("[\n");
        for (r, row) in layer.iter().enumerate() { out.push_str("[\n"); for (col, a) in row.iter().enumerate() { writeln!(out, "{},", if r != 0 || receivable(col) { g.action(a, 0)? } else { "Action::NoOp".into() }).unwrap(); } out.push_str("],\n"); }
        out.push_str("],\n");
    }
    out.push_str("];\n");
    let mut columns = [u16::MAX; 256];
    let mut mapped = [false; 256];
    let mut outputs = [0u8; kanata_keyberon::key_code::KEY_MAX as usize + 1];
    let mut buttons = [0u8; kanata_keyberon::key_code::KEY_MAX as usize + 1];
    for col in 0..KEYS_IN_ROW {
        if let Some(os) = OsCode::from_u16(col as u16) {
            let key: KeyCode = os.into();
            buttons[key as usize] = button(key);
            if let Some(usage) = usage(key).map(usize::from) {
                outputs[key as usize] = usage as u8;
                // Some OS code tables have aliases. The parser's canonical mapping wins.
                let is_mapped = cfg.mapped_keys.contains(&os);
                if columns[usage] == u16::MAX || (is_mapped && !mapped[usage]) { columns[usage] = col as u16; mapped[usage] = is_mapped; }
            } else if cfg.mapped_keys.contains(&os) && !cfg.options.process_unmapped_keys {
                return Err(format!("input key {os:?} cannot be received from a USB keyboard report"));
            }
        }
    }
    for key in &g.output_keys {
        outputs[*key as usize] = usage(*key).unwrap_or(0);
        buttons[*key as usize] = button(*key);
    }
    writeln!(out, "pub const INPUT_COLUMNS: [u16; 256] = {columns:?};\npub const MAPPED: [bool; 256] = {mapped:?};\npub const OUTPUT_USAGES: [u8; {}] = {outputs:?};", outputs.len()).unwrap();
    writeln!(out, "pub const OUTPUT_BUTTONS: [u8; {}] = {buttons:?};", buttons.len()).unwrap();
    writeln!(out, "pub const HAS_MOUSE: bool = {};", g.mouse).unwrap();
    let o = &cfg.options;
    writeln!(out, "pub const TRANS_V2: bool = {};\npub const DELEGATE: bool = {};\npub const CONCURRENT: bool = {};\npub const PRIOR_IDLE: u16 = {};\npub const RAPID_DELAY: u16 = {};\npub const BLOCK_UNMAPPED: bool = {};\npub const INHERIT_ACCEL: bool = {};", o.trans_resolution_behavior_v2, o.delegate_to_first_layer, o.concurrent_tap_hold, o.tap_hold_require_prior_idle, o.rapid_event_delay, o.block_unmapped_keys, o.movemouse_inherit_accel_state).unwrap();
    // Write only after all validation/serialization succeeds.
    std::fs::write(output, out).map_err(|e| e.to_string())?;
    let mut fingerprint = 0xcbf29ce484222325u64;
    for file in &files {
        for byte in std::fs::read(file).map_err(|e| e.to_string())? {
            fingerprint = (fingerprint ^ u64::from(byte)).wrapping_mul(0x100000001b3);
        }
    }
    let header = format!("#pragma once\n#define KEYBOARD_ADAPTER_HAS_MOUSE {}\n#define KEYMAP_FINGERPRINT \"{fingerprint:016x}\"\n#define KEYMAP_LAYER_COUNT {}\n#define KEYMAP_KEY_COUNT {}\n", u8::from(g.mouse), cfg.layer_info.len(), cfg.mapped_keys.len());
    std::fs::write(output.with_extension("h"), header).map_err(|e| e.to_string())?;
    let deps = files.iter().map(|f| format!("\"{}\"", f.to_string_lossy().replace('\\', "/"))).collect::<Vec<_>>().join("\n");
    std::fs::write(output.with_extension("cmake"), format!("set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS\n{deps}\n)\n")).map_err(|e| e.to_string())?;
    println!("Compiled {}: {} layers, {} mapped keys, mouse={}", input.display(), cfg.layer_info.len(), cfg.mapped_keys.len(), g.mouse);
    Ok(())
}
fn usage(k: KeyCode) -> Option<u8> {
    if k == KeyCode::SysReq { return Some(0x46); }
    let os: OsCode = k.into();
    let pc = PageCode::try_from(os).ok()?;
    (pc.page == 7 && (4..=255).contains(&pc.code)).then_some(pc.code as u8)
}
fn receivable(col: usize) -> bool {
    OsCode::from_u16(col as u16).and_then(|os| usage(os.into())).is_some()
}
fn button(k: KeyCode) -> u8 {
    match OsCode::from(k) { OsCode::BTN_LEFT => 1, OsCode::BTN_RIGHT => 2, OsCode::BTN_MIDDLE => 4, OsCode::BTN_SIDE => 8, OsCode::BTN_EXTRA => 16, _ => 0 }
}
fn main() {
    let args: Vec<_> = std::env::args_os().collect();
    if args.len() != 3 { eprintln!("Usage: keyboard-connect-config INPUT.kbd OUTPUT.rs"); std::process::exit(2); }
    if let Err(e) = compile(Path::new(&args[1]), Path::new(&args[2])) { eprintln!("Configuration rejected: {e}"); std::process::exit(1); }
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn changes_includes_and_rejections() {
        let root = PathBuf::from(env!("CARGO_MANIFEST_DIR")).join("../../build/kanata-compiler-tests");
        std::fs::create_dir_all(&root).unwrap();
        let input = root.join("test.kbd");
        let output = root.join("test.rs");
        std::fs::write(&input, "(defsrc a)(deflayer base b)").unwrap();
        compile(&input, &output).unwrap();
        let first = std::fs::read_to_string(&output).unwrap();
        let first_id = std::fs::read_to_string(output.with_extension("h")).unwrap();
        std::fs::write(&input, "(defvar time 180)(defalias hold (tap-hold $time 220 x lctl))(defsrc a)(deflayer changed @hold)(deflayer new-layer C-z)").unwrap();
        compile(&input, &output).unwrap();
        let changed = std::fs::read_to_string(&output).unwrap();
        assert_ne!(first, changed);
        assert!(changed.contains("tap_hold_interval: 180"));
        assert!(changed.contains("timeout: 220"));
        assert_ne!(first_id, std::fs::read_to_string(output.with_extension("h")).unwrap());

        std::fs::write(root.join("aliases.kbd"), "(defalias future (tap-dance 150 (a b)))").unwrap();
        std::fs::write(&input, "(include aliases.kbd)(defsrc a)(deflayer base @future)").unwrap();
        compile(&input, &output).unwrap();
        assert!(std::fs::read_to_string(&output).unwrap().contains("TapDance"));
        assert!(std::fs::read_to_string(output.with_extension("cmake")).unwrap().contains("aliases.kbd"));
        std::fs::write(root.join("aliases.kbd"), "(defalias future (one-shot 400 lsft))").unwrap();
        compile(&input, &output).unwrap();
        assert!(std::fs::read_to_string(&output).unwrap().contains("OneShot"));

        // Unmapped processing is another future edit, not a hard-coded fixture property.
        std::fs::write(&input, "(defcfg process-unmapped-keys yes)(defsrc a)(deflayermap (base) a x b y)").unwrap();
        compile(&input, &output).unwrap();

        std::fs::write(&input, "(defsrc ssrq kprt)(deflayer base a b)").unwrap();
        compile(&input, &output).unwrap();
        let generated = std::fs::read_to_string(&output).unwrap();
        let columns: Vec<u16> = generated.lines().find(|l| l.starts_with("pub const INPUT_COLUMNS:"))
            .unwrap().split_once(" = [").unwrap().1.trim_end_matches("];").split(',')
            .map(|s| s.trim().parse().unwrap()).collect();
        assert_eq!(columns[0x46], 99); // stable SysRq position on every build host
        assert_eq!(columns[0x58], 96); // keypad Enter is distinct from Enter

        let good = std::fs::read_to_string(&output).unwrap();
        for (text, expected) in [
            ("(defsrc a)(deflayer base (unicode X))", "host-only"),
            ("(defsrc a)(deflayer base (clipboard-set hello))", "host-only"),
            ("(defcfg linux-dev /dev/input/event0)(defsrc a)(deflayer base b)", "unsupported"),
            ("(deftemplate host () (defcfg linux-dev /dev/input/event0))(t! host)(defsrc a)(deflayer base b)", "unsupported"),
            ("(defsrc a)(deflayer base (dynamic-macro-record 1))", "does not yet implement"),
            ("(defsrc a)(deflayer base (mwheel-up 20 60))", "120-unit"),
            ("(defsrc a b)(deflayer base a)", ""),
            ("(defsrc a)(deflayer base @missing)", ""),
            ("(defsrc a)(deflayer base (not-a-kanata-action a))", ""),
        ] {
            std::fs::write(&input, text).unwrap();
            let error = compile(&input, &output).expect_err(text);
            assert!(error.contains(expected), "{error}");
            assert_eq!(good, std::fs::read_to_string(&output).unwrap(), "invalid config replaced the prior output");
        }
    }
}
