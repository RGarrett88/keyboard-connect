// SPDX-License-Identifier: LGPL-3.0-only
// Virtual-key and mouse behavior adapted from Kanata v1.12.0 (see third_party/kanata/PORT.md).
#![cfg_attr(feature = "embedded", no_std)]
extern crate alloc;

use kanata_keyberon::layout::{Layout, Event, CustomEvent, State};

#[derive(Debug, Clone, Copy, PartialEq)]
pub enum Custom {
    Virtual { row: u8, col: u16, action: u8, on_release: bool },
    Button(u8, bool),
    Wheel(u8, u16, u16),
    WheelNotch(u8),
    Move(u8, u16, u16, u16, u16),
    Speed(u16),
}
#[allow(dead_code, unused_imports)]
mod config { include!(env!("KEYBOARD_CONNECT_CONFIG_RS")); }

pub trait Output {
    fn keyboard(&mut self, report: &[u8; 8]);
    fn mouse(&mut self, buttons: u8, x: i16, y: i16, wheel: i8, pan: i8);
}

#[derive(Clone, Copy)]
struct Motion { direction: u8, interval: u16, remaining: u16, distance: u16, accel: Option<Accel> }
#[derive(Clone, Copy)]
struct Accel { elapsed: u16, remaining: u16, increment: f64, min: u16, max: u16 }
#[derive(Clone, Copy)]
struct Scroll { direction: u8, interval: u16, remaining: u16, distance: u16, residual: i32 }

pub struct Runtime<O: Output> {
    layout: Layout<'static, {config::COLS}, 2, Custom>,
    physical: [bool; 256],
    passthrough: [bool; 256],
    last: [u8; 8],
    buttons: u8,
    normal_buttons: u8,
    motion: [Option<Motion>; 2],
    scroll: [Option<Scroll>; 2],
    // Matches the upstream one-shot/state capacity; no unbounded allocation in the tick path.
    speeds: [u16; 64],
    speed_count: usize,
    pub output: O,
}

impl<O: Output> Runtime<O> {
    pub fn new(output: O) -> Self {
        let mut layout = Layout::new_with_trans_action_settings(&config::SOURCE, config::LAYERS, config::TRANS_V2, config::DELEGATE);
        layout.quick_tap_hold_timeout = config::CONCURRENT;
        layout.tap_hold_require_prior_idle = config::PRIOR_IDLE;
        layout.oneshot.pause_input_processing_delay = config::RAPID_DELAY;
        Self { layout, physical: [false; 256], passthrough: [false; 256], last: [0; 8], buttons: 0, normal_buttons: 0,
            motion: [None; 2], scroll: [None; 2], speeds: [0; 64], speed_count: 0, output }
    }
    /// Accept a complete boot keyboard snapshot. Rollover/error snapshots do not release keys.
    pub fn input(&mut self, report: &[u8; 8]) {
        if report[2..].iter().any(|k| (1..=3).contains(k)) { return; }
        let mut next = [false; 256];
        for bit in 0..8 { next[0xe0 + bit] = report[0] & (1 << bit) != 0; }
        for k in &report[2..] { if *k >= 4 { next[*k as usize] = true; } }
        // Deterministic snapshot ordering: modifiers first on press and last on release.
        for modifiers in [false, true] {
            for k in 4..256 { if (k >= 0xe0) == modifiers && self.physical[k] && !next[k] { self.event(k, false); } }
        }
        for modifiers in [true, false] {
            for k in 4..256 { if (k >= 0xe0) == modifiers && !self.physical[k] && next[k] { self.event(k, true); } }
        }
        self.physical = next;
    }
    fn event(&mut self, usage: usize, press: bool) {
        let col = config::INPUT_COLUMNS[usage];
        if config::MAPPED[usage] && col != u16::MAX {
            self.layout.event(if press { Event::Press(0, col) } else { Event::Release(0, col) });
        } else if !config::BLOCK_UNMAPPED { self.passthrough[usage] = press; }
    }
    pub fn tick(&mut self) {
        let custom = self.layout.tick();
        self.keyboard();
        match custom {
            CustomEvent::Press(c) => self.custom(*c, true),
            CustomEvent::Release(c) => self.custom(*c, false),
            CustomEvent::NoEvent => {},
        }
        self.scrolling();
        self.moving();
    }
    fn keyboard(&mut self) {
        let mut keys = self.passthrough;
        let mut buttons = 0;
        for k in self.layout.keycodes() {
            let usage = config::OUTPUT_USAGES[k as usize];
            if usage != 0 { keys[usage as usize] = true; }
            buttons |= config::OUTPUT_BUTTONS[k as usize];
        }
        if buttons != self.normal_buttons {
            self.normal_buttons = buttons;
            self.output.mouse(self.buttons | self.normal_buttons, 0, 0, 0, 0);
        }
        let mut report = [0; 8];
        for bit in 0..8 { if keys[0xe0 + bit] { report[0] |= 1 << bit; } }
        let mut n = 2;
        for usage in 4..0xe0 {
            if keys[usage] {
                if n == 8 { report[2..].fill(1); break; }
                report[n] = usage as u8;
                n += 1;
            }
        }
        if report != self.last { self.output.keyboard(&report); self.last = report; }
    }
    fn custom(&mut self, c: Custom, press: bool) {
        match c {
            Custom::Virtual { row, col, action, on_release } if press != on_release => {
                let event = match action {
                    0 => Event::Press(row, col), 1 => Event::Release(row, col),
                    2 => { self.layout.event(Event::Press(row, col)); Event::Release(row, col) },
                    3 => {
                        let down = self.layout.states.iter().any(|s| match s {
                            State::NormalKey { coord, .. } | State::LayerModifier { coord, .. } | State::Custom { coord, .. }
                            | State::NoOpInput { coord } | State::RepeatingSequence { coord, .. } => *coord == (row, col),
                            _ => false,
                        });
                        if down { Event::Release(row, col) } else { Event::Press(row, col) }
                    },
                    _ => unreachable!(),
                };
                self.layout.event(event);
            },
            Custom::Button(button, tap) => {
                if press { self.buttons |= button; } else if !tap { self.buttons &= !button; }
                else { return; }
                self.output.mouse(self.buttons | self.normal_buttons, 0, 0, 0, 0);
                if tap { self.buttons &= !button; self.output.mouse(self.buttons | self.normal_buttons, 0, 0, 0, 0); }
            },
            Custom::Speed(speed) => {
                if press {
                    assert!(self.speed_count < self.speeds.len(), "too many mouse speed modifiers");
                    self.speeds[self.speed_count] = speed; self.speed_count += 1;
                } else if let Some(i) = self.speeds[..self.speed_count].iter().position(|s| *s == speed) {
                    self.speeds.copy_within(i + 1..self.speed_count, i); self.speed_count -= 1;
                }
            },
            Custom::Move(direction, interval, accel_time, min, max) => {
                let axis = usize::from(direction >= 2);
                if press {
                    let inherited = if config::INHERIT_ACCEL { self.motion[1].and_then(|s| s.accel).or(self.motion[0].and_then(|s| s.accel)) } else { None };
                    let accel = if accel_time == 0 { None } else { inherited.or(Some(Accel { elapsed: 0, remaining: accel_time,
                        increment: (f64::from(max) - f64::from(min)) / f64::from(accel_time), min, max })) };
                    self.motion[axis] = Some(Motion { direction, interval, remaining: 0, distance: min, accel });
                } else if self.motion[axis].is_some_and(|s| s.direction == direction) { self.motion[axis] = None; }
            },
            Custom::Wheel(direction, interval, distance) => {
                let axis = usize::from(direction >= 2);
                if press { self.scroll[axis] = Some(Scroll { direction, interval, remaining: 0, distance, residual: 0 }); }
                else if let Some(s) = &mut self.scroll[axis] { if s.direction == direction { s.distance = 0; } }
            },
            Custom::WheelNotch(direction) if press => self.wheel(direction, 1),
            _ => {},
        }
    }
    fn moving(&mut self) {
        for axis in 0..2 {
            let Some(s) = &mut self.motion[axis] else { continue; };
            if let Some(a) = &mut s.accel {
                if a.remaining != 0 {
                    s.distance = a.min + (a.increment * f64::from(a.elapsed)) as u16;
                    a.elapsed += 1; a.remaining -= 1;
                } else { s.distance = a.max; }
            }
            if s.remaining != 0 { s.remaining -= 1; continue; }
            s.remaining = s.interval - 1;
            let mut distance = s.distance;
            for modifier in &self.speeds[..self.speed_count] {
                distance = (libm::roundf((f32::from(distance) * (f32::from(*modifier) / 100.)).min(u16::MAX as f32)) as u16).max(1);
            }
            let mut left = i32::from(distance);
            while left != 0 {
                let amount = left.min(i16::MAX as i32) as i16;
                let (x, y) = match s.direction { 0 => (0, -amount), 1 => (0, amount), 2 => (-amount, 0), _ => (amount, 0) };
                self.output.mouse(self.buttons | self.normal_buttons, x, y, 0, 0);
                left -= i32::from(amount);
            }
        }
    }
    fn scrolling(&mut self) {
        for axis in 0..2 {
            let Some(s) = &mut self.scroll[axis] else { continue; };
            if s.remaining != 0 { s.remaining -= 1; continue; }
            if s.distance == 0 { self.scroll[axis] = None; continue; }
            s.remaining = s.interval - 1;
            // Kanata uses 120 units per notch. USB boot-style wheels use whole notches.
            s.residual += i32::from(s.distance);
            let notches = s.residual / 120;
            s.residual %= 120;
            let direction = s.direction;
            self.wheel(direction, notches);
        }
    }
    fn wheel(&mut self, direction: u8, mut notches: i32) {
        while notches > 0 {
            let amount = notches.min(127) as i8;
            let (wheel, pan) = match direction { 0 => (amount, 0), 1 => (-amount, 0), 2 => (0, -amount), _ => (0, amount) };
            self.output.mouse(self.buttons | self.normal_buttons, 0, 0, wheel, pan);
            notches -= i32::from(amount);
        }
    }
}

#[cfg(feature = "embedded")]
mod embedded {
    use super::*;
    use alloc::alloc::{GlobalAlloc, Layout as Allocation};
    use core::ffi::c_void;
    unsafe extern "C" {
        fn memalign(align: usize, size: usize) -> *mut c_void;
        fn free(p: *mut c_void);
        fn adapter_keyboard_output(report: *const u8);
        fn adapter_mouse_output(buttons: u8, x: i16, y: i16, wheel: i8, pan: i8);
        fn adapter_mapping_fault() -> !;
    }
    struct PicoAllocator;
    unsafe impl GlobalAlloc for PicoAllocator {
        unsafe fn alloc(&self, l: Allocation) -> *mut u8 { unsafe { memalign(l.align().max(8), l.size()) as *mut u8 } }
        unsafe fn dealloc(&self, p: *mut u8, _: Allocation) { unsafe { free(p as *mut c_void) } }
    }
    #[global_allocator] static ALLOCATOR: PicoAllocator = PicoAllocator;
    #[panic_handler] fn panic(_: &core::panic::PanicInfo<'_>) -> ! { unsafe { adapter_mapping_fault() } }
    struct Usb;
    impl Output for Usb {
        fn keyboard(&mut self, report: &[u8; 8]) { unsafe { adapter_keyboard_output(report.as_ptr()) } }
        fn mouse(&mut self, b: u8, x: i16, y: i16, w: i8, p: i8) { unsafe { adapter_mouse_output(b, x, y, w, p) } }
    }
    // All entry points are called serially by core 0's polling loop.
    static mut RUNTIME: Option<Runtime<Usb>> = None;
    #[no_mangle] pub unsafe extern "C" fn kanata_reset() { unsafe { RUNTIME = Some(Runtime::new(Usb)); } }
    #[no_mangle] pub unsafe extern "C" fn kanata_input(report: *const [u8; 8]) { unsafe {
        if let Some(r) = (&mut *core::ptr::addr_of_mut!(RUNTIME)).as_mut() { r.input(&*report); }
    } }
    #[no_mangle] pub unsafe extern "C" fn kanata_tick() { unsafe {
        if let Some(r) = (&mut *core::ptr::addr_of_mut!(RUNTIME)).as_mut() { r.tick(); }
    } }
}

#[cfg(test)]
mod tests;
