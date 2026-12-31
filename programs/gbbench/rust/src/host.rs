//! The driver side of the core's callbacks (vblank, sample, execution
//! trace), as in gbrun.c.

use std::fs::File;
use std::io::{BufWriter, Stdout, Write};

use crate::gb::*;

pub const FNV_OFFSET: u64 = 0xcbf29ce484222325;
pub const FNV_PRIME: u64 = 0x100000001b3;

#[inline]
pub fn fnv_bytes(mut h: u64, p: &[u8]) -> u64 {
    for &b in p {
        h ^= b as u64;
        h = h.wrapping_mul(FNV_PRIME);
    }
    h
}

#[inline]
pub fn fnv_u64(h: u64, v: u64) -> u64 {
    fnv_bytes(h, &v.to_le_bytes())
}

pub struct Host {
    pub frames_done: u32,
    pub frames_target: u32,
    pub checkpoint_every: u32,
    pub frame_chain: u64,
    pub audio_hash: u64,
    pub audio_count: u64,
    pub vblank_types: [u64; 5],
    pub out: BufWriter<Stdout>,
    pub trace_enabled: bool,
    pub trace_file: Option<BufWriter<File>>,
    pub trace_left: u64,
    pub trace_failed: bool,
}

impl Host {
    pub fn new(frames_target: u32, checkpoint_every: u32) -> Host {
        Host {
            frames_done: 0,
            frames_target,
            checkpoint_every,
            frame_chain: FNV_OFFSET,
            audio_hash: FNV_OFFSET,
            audio_count: 0,
            vblank_types: [0; 5],
            out: BufWriter::new(std::io::stdout()),
            trace_enabled: false,
            trace_file: None,
            trace_left: 0,
            trace_failed: false,
        }
    }
}

impl Gb {
    pub fn framebuffer_hash(&self) -> u64 {
        let mut h = FNV_OFFSET;
        for &px in &self.screen[..160 * 144] {
            h = fnv_bytes(h, &[(px >> 16) as u8, (px >> 8) as u8, px as u8]);
        }
        h
    }

    /// The vblank callback.
    pub fn on_vblank(&mut self, typ: u8) {
        if self.host.frames_done >= self.host.frames_target {
            return;
        }
        if (typ as usize) < 5 {
            self.host.vblank_types[typ as usize] += 1;
        }
        self.host.frames_done += 1;
        let frames_done = self.host.frames_done;
        if frames_done % self.host.checkpoint_every == 0 || frames_done == self.host.frames_target {
            let fb = self.framebuffer_hash();
            let h = &mut self.host;
            h.frame_chain = fnv_u64(fnv_u64(fnv_u64(h.frame_chain, frames_done as u64), typ as u64), fb);
            let _ = writeln!(h.out, "frame {} {} {:016x}", frames_done, typ, fb);
        }
    }

    /// The sample callback.
    pub fn on_sample(&mut self, left: i16, right: i16) {
        let h = &mut self.host;
        if h.frames_done >= h.frames_target {
            return;
        }
        let l = left as u16;
        let r = right as u16;
        h.audio_hash = fnv_bytes(h.audio_hash, &[l as u8, (l >> 8) as u8, r as u8, (r >> 8) as u8]);
        h.audio_count += 1;
    }

    /// The execution callback (trace).
    pub fn trace_instruction(&mut self, address: u16, opcode: u8) {
        if self.host.trace_left == 0 {
            return;
        }
        self.host.trace_left -= 1;
        let r = &self.s.regs;
        let line = format!(
            "{} {:04x} {:02x} af={:04x} bc={:04x} de={:04x} hl={:04x} sp={:04x} ly={:02x} div={:04x} ime={}\n",
            self.host.frames_done,
            address,
            opcode,
            r[REG_AF],
            r[REG_BC],
            r[REG_DE],
            r[REG_HL],
            r[REG_SP],
            self.s.io[IO_LY],
            self.s.div_counter,
            self.s.ime as u8
        );
        if let Some(f) = self.host.trace_file.as_mut() {
            self.host.trace_failed |= f.write_all(line.as_bytes()).is_err();
        }
    }
}
