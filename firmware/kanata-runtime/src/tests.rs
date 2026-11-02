use super::*;

#[derive(Default)]
struct Recorder { keyboards: std::vec::Vec<[u8; 8]>, mice: std::vec::Vec<(u8, i16, i16, i8, i8)> }
impl Output for Recorder {
    fn keyboard(&mut self, r: &[u8; 8]) { self.keyboards.push(*r); }
    fn mouse(&mut self, b: u8, x: i16, y: i16, w: i8, p: i8) { self.mice.push((b, x, y, w, p)); }
}
fn report(keys: &[u8]) -> [u8; 8] {
    let mut r = [0; 8]; r[2..2 + keys.len()].copy_from_slice(keys); r
}
fn ticks(r: &mut Runtime<Recorder>, n: usize) { for _ in 0..n { r.tick(); } }
fn down(r: &mut Runtime<Recorder>, keys: &[u8]) { r.input(&report(keys)); ticks(r, 10); }
fn last(r: &Runtime<Recorder>) -> [u8; 8] { r.output.keyboards.last().copied().unwrap_or([0; 8]) }

#[test]
fn unchanged_config_has_five_layers_and_mouse() {
    assert_eq!(config::LAYERS.len(), 5);
    assert!(config::HAS_MOUSE);
    assert!(core::mem::size_of::<Runtime<Recorder>>() < 32768);
}
#[test]
fn remap_passthrough_and_no_duplicate_reports() {
    let mut r = Runtime::new(Recorder::default());
    down(&mut r, &[0x39]); // caps -> escape
    assert_eq!(last(&r), report(&[0x29]));
    let n = r.output.keyboards.len();
    down(&mut r, &[0x39]); assert_eq!(r.output.keyboards.len(), n);
    down(&mut r, &[]); assert_eq!(last(&r), [0; 8]);
    down(&mut r, &[0x3a]); assert_eq!(last(&r), report(&[0x3a])); // F1 outside defsrc
}
#[test]
fn tap_hold_tap_and_timeout_use_real_engine() {
    let mut r = Runtime::new(Recorder::default());
    down(&mut r, &[0x07]); // d taps d, holds ctrl
    assert_eq!(last(&r), [0; 8]);
    down(&mut r, &[]);
    assert!(r.output.keyboards.contains(&report(&[0x07])));
    assert_eq!(last(&r), [0; 8]);
    ticks(&mut r, 300);
    down(&mut r, &[0x07]); ticks(&mut r, 300);
    assert_eq!(last(&r)[0], 1);
    assert_eq!(&last(&r)[2..], &[0; 6]);
    down(&mut r, &[]); assert_eq!(last(&r), [0; 8]);
}
#[test]
fn held_layer_and_layer_switch_survive_trigger_release() {
    let mut r = Runtime::new(Recorder::default());
    down(&mut r, &[0x04]); ticks(&mut r, 300); // a -> numpad
    down(&mut r, &[0x04, 0x0d]); // j -> 4
    assert_eq!(last(&r), report(&[0x21]));
    down(&mut r, &[0x04]);
    down(&mut r, &[0x04, 0x15]); // r switches default layer to numpad
    down(&mut r, &[]);
    down(&mut r, &[0x0d]); assert_eq!(last(&r), report(&[0x21]));
    down(&mut r, &[]);
    down(&mut r, &[0x39]); // caps returns default
    down(&mut r, &[]);
    down(&mut r, &[0x0d]); assert_eq!(last(&r), report(&[0x0d]));
}
#[test]
fn repeated_alt_tab_keeps_alt_until_f_releases() {
    let mut r = Runtime::new(Recorder::default());
    down(&mut r, &[0x09]); ticks(&mut r, 300);
    for _ in 0..2 {
        down(&mut r, &[0x09, 0x0c]); ticks(&mut r, 30);
        down(&mut r, &[0x09]);
        assert_eq!(last(&r)[0], 4);
    }
    assert_eq!(r.output.keyboards.iter().filter(|r| r[2..].contains(&0x2b)).count(), 2);
    let start = r.output.keyboards.iter().position(|r| r[0] & 4 != 0).unwrap();
    assert!(r.output.keyboards[start..].iter().all(|r| r[0] & 4 != 0));
    down(&mut r, &[]); ticks(&mut r, 30);
    assert_eq!(last(&r), [0; 8]);
}
#[test]
fn both_virtual_modifiers_release_with_f() {
    let mut r = Runtime::new(Recorder::default());
    down(&mut r, &[0x09]); ticks(&mut r, 300);
    down(&mut r, &[0x09, 0x0c]); ticks(&mut r, 30);
    down(&mut r, &[0x09]);
    down(&mut r, &[0x09, 0x12]); ticks(&mut r, 30);
    down(&mut r, &[0x09]); assert_eq!(last(&r)[0] & 5, 5);
    down(&mut r, &[]); ticks(&mut r, 30); assert_eq!(last(&r), [0; 8]);
}
#[test]
fn accelerated_mouse_speed_buttons_and_release() {
    let mut r = Runtime::new(Recorder::default());
    down(&mut r, &[0x1d]); ticks(&mut r, 300); // z -> mouse
    down(&mut r, &[0x1d, 0x0b]); // h -> left
    assert!(r.output.mice.iter().any(|r| r.1 == -1));
    ticks(&mut r, 1100); assert_eq!(r.output.mice.last().unwrap().1, -5);
    down(&mut r, &[0x1d, 0x0b, 0x33]); assert_eq!(r.output.mice.last().unwrap().1, -10);
    down(&mut r, &[0x1d]);
    let n = r.output.mice.len(); ticks(&mut r, 20); assert_eq!(r.output.mice.len(), n);
    down(&mut r, &[0x1d, 0x2c]); assert_eq!(r.output.mice.last().unwrap().0, 1);
    down(&mut r, &[0x1d]); assert_eq!(r.output.mice.last().unwrap().0, 0);
}
#[test]
fn wheel_120_units_produces_one_notch_per_interval() {
    let mut r = Runtime::new(Recorder::default());
    down(&mut r, &[0x1d]); ticks(&mut r, 300);
    down(&mut r, &[0x1d, 0x0c]); // mouse layer i -> wheel up
    assert_eq!(r.output.mice.iter().map(|r| i32::from(r.3)).sum::<i32>(), 1);
    ticks(&mut r, 100);
    assert_eq!(r.output.mice.iter().map(|r| i32::from(r.3)).sum::<i32>(), 3);
    down(&mut r, &[]); let n = r.output.mice.len(); ticks(&mut r, 100); assert_eq!(r.output.mice.len(), n);
}
#[test]
fn rollover_preserves_pending_physical_state() {
    let mut r = Runtime::new(Recorder::default());
    down(&mut r, &[0x0d]); let before = last(&r);
    r.input(&[0, 0, 1, 1, 1, 1, 1, 1]); ticks(&mut r, 10);
    assert_eq!(last(&r), before);
    down(&mut r, &[]); assert_eq!(last(&r), [0; 8]);
}
#[test]
fn resetting_engine_clears_virtual_keys_layers_and_pending_macros() {
    let mut r = Runtime::new(Recorder::default());
    down(&mut r, &[0x09]); ticks(&mut r, 300);
    down(&mut r, &[0x09, 0x0c]);
    r = Runtime::new(Recorder::default());
    down(&mut r, &[0x0d]); assert_eq!(last(&r), report(&[0x0d]));
    ticks(&mut r, 100); assert_eq!(last(&r)[0], 0);
}

#[test]
fn generated_layout_matches_upstream_parser_tick_for_tick() {
    use kanata_parser::{cfg, custom_action::{CustomAction, FakeKeyAction}, keys::{str_to_oscode, OsCode, PageCode}};
    let path = std::path::Path::new(env!("CARGO_MANIFEST_DIR")).join("../../tests/configs/current-keyboard.kbd");
    let mut reference = cfg::new_from_file(&path).unwrap();
    let mut r = Runtime::new(Recorder::default());
    let mut previous: std::vec::Vec<OsCode> = std::vec::Vec::new();
    let trace: &[(&[&str], usize)] = &[
        (&["d"], 50), (&[], 20), (&["d"], 320), (&["d", "j"], 20), (&[], 30),
        (&["a"], 320), (&["a", "j"], 20), (&["a"], 10), (&["a", "r"], 20), (&[], 20),
        (&["j"], 20), (&[], 10), (&["caps"], 10), (&[], 30),
        (&["f"], 320), (&["f", "i"], 40), (&["f"], 10), (&["f", "i"], 40), (&["f"], 10),
        (&["f", "o"], 40), (&["f"], 10), (&[], 40),
        (&["z"], 320), (&["z", "h"], 1100), (&["z", "h", ";"], 40), (&["z"], 20),
        (&["z", "spc"], 20), (&["z"], 20), (&["z", "i"], 120), (&[], 100),
    ];
    let mut time = 0;
    for (names, duration) in trace {
        let next: std::vec::Vec<_> = names.iter().map(|n| str_to_oscode(n).unwrap()).collect();
        for key in &previous { if !next.contains(key) { reference.layout.bm().event(Event::Release(0, u16::from(*key))); } }
        for key in &next { if !previous.contains(key) { reference.layout.bm().event(Event::Press(0, u16::from(*key))); } }
        let usages: std::vec::Vec<_> = next.iter().map(|k| PageCode::try_from(*k).unwrap().code as u8).collect();
        r.input(&report(&usages));
        previous = next;
        for _ in 0..*duration {
            let fake = match reference.layout.bm().tick() {
                CustomEvent::Press(c) => match **c { CustomAction::FakeKey { coord, action } => Some((coord, action)), _ => None },
                CustomEvent::Release(c) => match **c { CustomAction::FakeKeyOnRelease { coord, action } => Some((coord, action)), _ => None },
                _ => None,
            };
            if let Some((coord, action)) = fake {
                match action {
                    FakeKeyAction::Press => { reference.layout.bm().event(Event::Press(coord.x, coord.y)); },
                    FakeKeyAction::Release => { reference.layout.bm().event(Event::Release(coord.x, coord.y)); },
                    _ => panic!("fixture introduced an unhandled reference action"),
                }
            }
            r.tick();
            let expected: std::vec::Vec<_> = reference.layout.b().keycodes().collect();
            let actual: std::vec::Vec<_> = r.layout.keycodes().collect();
            assert_eq!(actual, expected, "upstream mismatch at tick {time}, inputs {names:?}");
            time += 1;
        }
    }
}
