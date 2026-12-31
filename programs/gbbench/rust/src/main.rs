//! gbbench headless driver (Rust port of gbrun.c).

mod apu;
mod apu_constants;
mod cpu;
mod display;
mod gb;
mod host;
mod joypad;
mod mbc;
mod memory;
mod timing;

use std::fs::File;
use std::io::{BufWriter, Write};
use std::process::exit;
use std::time::Instant;

use gb::*;
use host::Host;

fn usage() -> ! {
    eprintln!("usage: gbrun --model dmg|cgb --boot BOOT.bin --frames N [--every K] [--input FILE] [--audio RATE] [--dump OUT.ppm] [--trace FILE [--trace-limit N]] [--timings] ROM");
    exit(2);
}

/// strtoul/strtoull with base 10: leading whitespace, optional sign, digits.
fn strtoul(s: &str) -> u64 {
    let s = s.trim_start();
    let (neg, digits) = if let Some(rest) = s.strip_prefix('-') {
        (true, rest)
    } else if let Some(rest) = s.strip_prefix('+') {
        (false, rest)
    } else {
        (false, s)
    };
    let mut v: u64 = 0;
    let mut overflow = false;
    for c in digits.bytes() {
        if !c.is_ascii_digit() {
            break;
        }
        match v.checked_mul(10).and_then(|x| x.checked_add((c - b'0') as u64)) {
            Some(x) => v = x,
            None => {
                overflow = true;
                break;
            }
        }
    }
    if overflow {
        return u64::MAX;
    }
    if neg {
        v.wrapping_neg()
    } else {
        v
    }
}

fn read_file(path: &str) -> Vec<u8> {
    match std::fs::read(path) {
        Ok(b) => b,
        Err(_) => {
            eprintln!("gbrun: cannot open {}", path);
            exit(2);
        }
    }
}

/// sscanf("%u %x") on one line; None when it does not match.
fn parse_event(line: &str) -> Option<(u32, u32)> {
    let mut it = line.split_whitespace();
    let a = it.next()?;
    let b = it.next()?;
    let frame_digits: String = a.chars().take_while(|c| c.is_ascii_digit()).collect();
    if frame_digits.is_empty() {
        return None;
    }
    let frame = strtoul(&frame_digits) as u32;
    let b = b.strip_prefix("0x").or_else(|| b.strip_prefix("0X")).unwrap_or(b);
    let hex_digits: String = b.chars().take_while(|c| c.is_ascii_hexdigit()).collect();
    if hex_digits.is_empty() {
        return None;
    }
    let mut mask: u32 = 0;
    for c in hex_digits.chars() {
        mask = mask.wrapping_mul(16).wrapping_add(c.to_digit(16).unwrap());
    }
    Some((frame, mask))
}

fn load_input(path: &str) -> Vec<(u32, u8)> {
    let data = match std::fs::read(path) {
        Ok(d) => d,
        Err(_) => {
            eprintln!("gbrun: cannot open {}", path);
            exit(2);
        }
    };
    let text = String::from_utf8_lossy(&data);
    let mut events: Vec<(u32, u8)> = Vec::new();
    for line in text.split_inclusive('\n') {
        if line.starts_with('#') || line.starts_with('\n') {
            continue;
        }
        let (frame, mask) = match parse_event(line) {
            Some(e) => e,
            None => {
                eprint!("gbrun: bad input line: {}", line);
                exit(2);
            }
        };
        if let Some(last) = events.last() {
            if frame < last.0 {
                eprintln!("gbrun: input not sorted");
                exit(2);
            }
        }
        events.push((frame, (mask & 0xFF) as u8));
    }
    events
}

fn main() {
    let args: Vec<String> = std::env::args().collect();
    let mut model_name: Option<String> = None;
    let mut boot_path: Option<String> = None;
    let mut input_path: Option<String> = None;
    let mut rom_path: Option<String> = None;
    let mut dump_path: Option<String> = None;
    let mut trace_path: Option<String> = None;
    let mut trace_limit: u64 = 2000000;
    let mut audio_rate: u32 = 0;
    let mut frames_target: u32 = 0;
    let mut checkpoint_every: u32 = 60;
    let mut timings = false;

    let argc = args.len();
    let mut i = 1;
    while i < argc {
        let a = args[i].as_str();
        let has_next = i + 1 < argc;
        if a == "--model" && has_next {
            i += 1;
            model_name = Some(args[i].clone());
        } else if a == "--boot" && has_next {
            i += 1;
            boot_path = Some(args[i].clone());
        } else if a == "--frames" && has_next {
            i += 1;
            frames_target = strtoul(&args[i]) as u32;
        } else if a == "--every" && has_next {
            i += 1;
            checkpoint_every = strtoul(&args[i]) as u32;
        } else if a == "--input" && has_next {
            i += 1;
            input_path = Some(args[i].clone());
        } else if a == "--audio" && has_next {
            i += 1;
            audio_rate = strtoul(&args[i]) as u32;
        } else if a == "--dump" && has_next {
            i += 1;
            dump_path = Some(args[i].clone());
        } else if a == "--trace" && has_next {
            i += 1;
            trace_path = Some(args[i].clone());
        } else if a == "--trace-limit" && has_next {
            i += 1;
            trace_limit = strtoul(&args[i]);
        } else if a == "--timings" {
            timings = true;
        } else if a.starts_with('-') {
            usage();
        } else {
            rom_path = Some(args[i].clone());
        }
        i += 1;
    }
    let (model_name, boot_path, rom_path) = match (model_name, boot_path, rom_path) {
        (Some(m), Some(b), Some(r)) if frames_target != 0 && checkpoint_every != 0 => (m, b, r),
        _ => usage(),
    };
    let model = match model_name.as_str() {
        "dmg" => MODEL_DMG_B,
        "cgb" => MODEL_CGB_E,
        _ => usage(),
    };
    let events = match &input_path {
        Some(p) => load_input(p),
        None => Vec::new(),
    };

    let t0 = Instant::now();
    let mut gb = Gb::new(model, Host::new(frames_target, checkpoint_every));
    let boot = read_file(&boot_path);
    let rom = read_file(&rom_path);
    gb.load_boot_rom(&boot);
    if let Err(e) = gb.load_rom(&rom) {
        eprintln!("gbrun: {}", e);
        exit(2);
    }
    gb.set_rgb_encode_callback();
    gb.set_color_correction_mode_curves();
    if audio_rate != 0 {
        gb.set_sample_rate(audio_rate);
        gb.set_highpass_filter_mode(apu::HIGHPASS_ACCURATE);
    }
    if let Some(p) = &trace_path {
        match File::create(p) {
            Ok(f) => {
                gb.host.trace_file = Some(BufWriter::new(f));
                gb.host.trace_left = trace_limit;
                gb.host.trace_enabled = true;
            }
            Err(_) => {
                eprintln!("gbrun: cannot write {}", p);
                exit(2);
            }
        }
    }

    let _ = writeln!(gb.host.out, "gbrun 1");
    let t1 = Instant::now();
    let mut cycles: u64 = 0;
    let mut event_next = 0usize;
    while gb.host.frames_done < gb.host.frames_target {
        while event_next < events.len() && events[event_next].0 <= gb.host.frames_done {
            gb.set_key_mask(events[event_next].1);
            event_next += 1;
        }
        cycles += gb.run() as u64;
    }
    let t2 = Instant::now();

    let fb = gb.framebuffer_hash();
    let h = &mut gb.host;
    let _ = writeln!(
        h.out,
        "vblanks normal={} lcd_off={} artificial={} repeat={} skipped={}",
        h.vblank_types[0], h.vblank_types[1], h.vblank_types[2], h.vblank_types[3], h.vblank_types[4]
    );
    let _ = writeln!(h.out, "cycles {}", cycles);
    let _ = writeln!(h.out, "final_fb {:016x}", fb);
    let _ = writeln!(h.out, "frame_chain {:016x}", h.frame_chain);
    let _ = writeln!(h.out, "audio {} {:016x}", h.audio_count, h.audio_hash);
    let r = gb.s.regs;
    let _ = writeln!(
        gb.host.out,
        "cpu af={:04x} bc={:04x} de={:04x} hl={:04x} sp={:04x} pc={:04x}",
        r[REG_AF], r[REG_BC], r[REG_DE], r[REG_HL], r[REG_SP], r[REG_PC]
    );
    let _ = gb.host.out.flush();
    if let (Some(p), Some(mut f)) = (&trace_path, gb.host.trace_file.take()) {
        if f.flush().is_err() || gb.host.trace_failed {
            eprintln!("gbrun: cannot write {}", p);
            exit(2);
        }
    }
    if let Some(p) = &dump_path {
        let mut data = Vec::with_capacity(20 + 160 * 144 * 3);
        data.extend_from_slice(b"P6\n160 144\n255\n");
        for &px in &gb.screen[..160 * 144] {
            data.extend_from_slice(&[(px >> 16) as u8, (px >> 8) as u8, px as u8]);
        }
        if std::fs::write(p, &data).is_err() {
            eprintln!("gbrun: cannot write {}", p);
            exit(2);
        }
    }
    if timings {
        let setup = t1.duration_since(t0).as_secs_f64() * 1000.0;
        let run = t2.duration_since(t1).as_secs_f64() * 1000.0;
        eprintln!("timing setup_ms={:.3} run_ms={:.3}", setup, run);
    }
}
