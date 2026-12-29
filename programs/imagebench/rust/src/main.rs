//! imgb, the Rust port of Imagebench (spec/m1.md, spec/m2.md, spec/m3.md).
//! Command line, buffers, dispatch (once per run, outside the pixel loops),
//! timer and output.

mod cli;
mod kernels;
mod pam;
mod vector;
mod view;

use std::io::Write;
use std::os::unix::ffi::OsStringExt;
use std::time::Instant;

use cli::{Cmd, Parsed};
use pam::{Fail, EXIT_IO};
use view::{AxisTap, View, ViewMut};

const GUARD_IN: u8 = 0x5A;
const GUARD_OUT: u8 = 0xA5;
const GUARD_TAIL: usize = 64;

/// A vector of `n` copies of `v`, or the memory error (a failed allocation
/// is reported instead of aborting). `resize` writes every element, so this
/// is also the spec/m2.md pre-touch: first-touch page faults happen here,
/// before the timer, not in the processing passes.
fn filled<T: Clone>(n: usize, v: T) -> Result<Vec<T>, Fail> {
    let mut out = Vec::new();
    out.try_reserve_exact(n).map_err(|_| Fail::memory())?;
    out.resize(n, v);
    Ok(out)
}

/// Pre-touch value for the blur temporary and the resize tables (any value
/// is allowed; every element is overwritten by the pass that uses it).
const TOUCH_U16: u16 = 0xA5A5;
const TOUCH_TAP: AxisTap = AxisTap { i0: 0xA5A5_A5A5, i1: 0xA5A5_A5A5, w0: 0xA5A5_A5A5, w1: 0xA5A5_A5A5 };

/// One image buffer, every byte written with `fill` at allocation (0xA5
/// for outputs and intermediates: the spec/m2.md pre-touch), its first
/// pixel on a 64-byte boundary (`base`; spec/m2.md). Contiguous normally;
/// with `--test-layout O:P` the first pixel is `O` bytes after that
/// boundary, each row has `P` extra bytes and a 64-byte
/// tail follows, and `fill` is the guard value of every non-pixel byte.
struct Buf {
    mem: Vec<u8>,
    base: usize,
    len: usize,
    off: usize,
    width: usize,
    height: usize,
    stride: usize,
    name: &'static str,
    fill: u8,
}

impl Buf {
    fn alloc(layout: Option<(usize, usize)>, w: usize, h: usize, name: &'static str, fill: u8) -> Result<Buf, Fail> {
        let (off, pad, tail) = match layout {
            Some((o, p)) => (o, p, GUARD_TAIL),
            None => (0, 0, 0),
        };
        let stride = w * 4 + pad;
        let len = off + stride * h + tail;
        let mem = filled(len + 63, fill)?;
        let addr = mem.as_ptr() as usize;
        let base = (64 - addr % 64) % 64;
        Ok(Buf { mem, base, len, off, width: w, height: h, stride, name, fill })
    }

    fn pixel_range(&self) -> std::ops::Range<usize> {
        let start = self.base + self.off;
        start..start + self.stride * self.height
    }

    fn view(&self) -> View<'_> {
        View { data: &self.mem[self.pixel_range()], width: self.width, height: self.height, stride: self.stride }
    }

    fn view_mut(&mut self) -> ViewMut<'_> {
        let r = self.pixel_range();
        ViewMut { data: &mut self.mem[r], width: self.width, height: self.height, stride: self.stride }
    }

    /// The first changed guard byte (index from the 64-byte boundary).
    fn check_guard(&self) -> Result<(), Fail> {
        let mem = &self.mem[self.base..self.base + self.len];
        let rowb = self.width * 4;
        for (k, &byte) in mem.iter().enumerate() {
            let pixel = k >= self.off
                && k < self.off + self.stride * self.height
                && (k - self.off) % self.stride < rowb;
            if !pixel && byte != self.fill {
                return Err(Fail::guard(self.name, k));
            }
        }
        Ok(())
    }

    /// The pixels as one contiguous `width * height * 4` byte run.
    fn contiguous(&self) -> Result<std::borrow::Cow<'_, [u8]>, Fail> {
        let rowb = self.width * 4;
        if self.stride == rowb {
            return Ok(std::borrow::Cow::Borrowed(&self.mem[self.pixel_range()]));
        }
        let mut out = Vec::new();
        out.try_reserve_exact(rowb * self.height).map_err(|_| Fail::memory())?;
        let v = self.view();
        for y in 0..self.height {
            out.extend_from_slice(v.row(y));
        }
        Ok(std::borrow::Cow::Owned(out))
    }
}

impl<'a> ViewMut<'a> {
    fn as_view(&self) -> View<'_> {
        View { data: self.data, width: self.width, height: self.height, stride: self.stride }
    }
}

fn run(args: &[Vec<u8>]) -> Result<(), Fail> {
    let o = match cli::parse(args)? {
        Parsed::Help => {
            let mut out = std::io::stdout().lock();
            if out.write_all(cli::HELP.as_bytes()).and_then(|_| out.flush()).is_err() {
                std::process::exit(EXIT_IO);
            }
            return Ok(());
        }
        Parsed::Run(o) => o,
    };
    let cmd = o.cmd;
    let op = cmd.name();
    let kernel = if o.vector { vector::kernel_name(op).ok_or_else(|| Fail::unsupported(op))? } else { "scalar" };

    let mut images = Vec::with_capacity(2);
    for p in &o.inputs {
        images.push(pam::read(p)?);
    }
    if cmd == Cmd::Composite {
        let b = images[0].view();
        let f = images[1].view();
        if b.width != f.width || b.height != f.height {
            let msg = format!("size {}x{} does not match background {}x{}", f.width, f.height, b.width, b.height);
            return Err(Fail::input(&o.inputs[1], &msg));
        }
        for y in 0..b.height {
            let row = b.row(y);
            for x in 0..b.width {
                if row[4 * x + 3] != 255 {
                    return Err(Fail::input(&o.inputs[0], &format!("background not opaque at {},{}", x, y)));
                }
            }
        }
    }

    // Inputs are copied into their own 64-byte aligned buffers (guarded with
    // --test-layout) before the timer (spec/m2.md).
    let mut in_bufs = Vec::new();
    {
        let names = ["input", "input2"];
        for (i, img) in images.iter().enumerate() {
            let mut nb = Buf::alloc(o.layout, img.width, img.height, names[i], GUARD_IN)?;
            let v = img.view();
            let mut nv = nb.view_mut();
            for y in 0..img.height {
                nv.row_mut(y).copy_from_slice(v.row(y));
            }
            in_bufs.push(nb);
        }
    }

    // Allocate every output, temporary and table before the timer.
    let (iw, ih) = (images[0].width, images[0].height);
    let (ow, oh) = match cmd {
        Cmd::Resize | Cmd::Pipeline => (o.dw, o.dh),
        Cmd::Transpose => (ih, iw),
        _ => (iw, ih),
    };
    let mut dst = if cmd != Cmd::Histogram { Some(Buf::alloc(o.layout, ow, oh, "output", GUARD_OUT)?) } else { None };
    let tmp_len = if matches!(cmd, Cmd::Blur | Cmd::Pipeline) { ow * oh * 4 } else { 0 };
    let mut tmp_mem: Vec<u16> = filled(tmp_len + 31, TOUCH_U16)?;
    let tmp_off = ((64 - tmp_mem.as_ptr() as usize % 64) % 64) / 2;
    let tmp = &mut tmp_mem[tmp_off..tmp_off + tmp_len];
    let (mut xt, mut yt) = if cmd.sized() { (filled(ow, TOUCH_TAP)?, filled(oh, TOUCH_TAP)?) } else { (Vec::new(), Vec::new()) };
    let (mut a, mut b) = if cmd == Cmd::Pipeline {
        (
            Some(Buf::alloc(o.layout, ow, oh, "intermediate-a", GUARD_OUT)?),
            Some(Buf::alloc(o.layout, ow, oh, "intermediate-b", GUARD_OUT)?),
        )
    } else {
        (None, None)
    };
    let mut counts = [0u32; 256];

    let ns;
    {
        let src = in_bufs[0].view();
        let src2 = if cmd == Cmd::Composite {
            Some(in_bufs[1].view())
        } else {
            None
        };
        let mut dv = dst.as_mut().map(|d| d.view_mut());
        let mut av = a.as_mut().map(|d| d.view_mut());
        let mut bv = b.as_mut().map(|d| d.view_mut());
        let vec = o.vector;
        let (sw, sh) = (src.width as u32, src.height as u32);

        let t0 = Instant::now();
        match cmd {
            Cmd::Gray => {
                let d = dv.as_mut().unwrap();
                if vec {
                    vector::gray(&src, d)
                } else {
                    kernels::gray(&src, d)
                }
            }
            Cmd::Composite => {
                let (f, d) = (src2.as_ref().unwrap(), dv.as_mut().unwrap());
                if vec {
                    vector::composite(&src, f, d)
                } else {
                    kernels::composite(&src, f, d)
                }
            }
            Cmd::Blur => {
                let d = dv.as_mut().unwrap();
                if vec {
                    vector::blur(&src, tmp, d)
                } else {
                    kernels::blur(&src, tmp, d)
                }
            }
            Cmd::Histogram => kernels::histogram(&src, &mut counts),
            Cmd::Copy => kernels::copy(&src, dv.as_mut().unwrap()),
            Cmd::Transpose => kernels::transpose(&src, dv.as_mut().unwrap()),
            Cmd::Resize => {
                kernels::resize_table(sw, ow as u32, &mut xt);
                kernels::resize_table(sh, oh as u32, &mut yt);
                kernels::resize(&src, &xt, &yt, dv.as_mut().unwrap());
            }
            Cmd::Pipeline => {
                let (av, bv, d) = (av.as_mut().unwrap(), bv.as_mut().unwrap(), dv.as_mut().unwrap());
                kernels::resize_table(sw, ow as u32, &mut xt);
                kernels::resize_table(sh, oh as u32, &mut yt);
                kernels::resize(&src, &xt, &yt, av);
                if vec {
                    vector::blur(&av.as_view(), tmp, bv);
                    vector::gray(&bv.as_view(), d);
                } else {
                    kernels::blur(&av.as_view(), tmp, bv);
                    kernels::gray(&bv.as_view(), d);
                }
            }
        }
        ns = t0.elapsed().as_nanos();
    }

    if o.layout.is_some() {
        for buf in in_bufs.iter().chain(dst.iter()).chain(a.iter()).chain(b.iter()) {
            buf.check_guard()?;
        }
    }
    let pixels = ow as u64 * oh as u64;
    match &dst {
        None => {
            let mut text = String::with_capacity(256 * 16);
            for (i, c) in counts.iter().enumerate() {
                text.push_str(&format!("{} {}\n", i, c));
            }
            pam::write_all(&o.out, text.as_bytes(), b"")?;
        }
        Some(d) => {
            let pixels = d.contiguous()?;
            pam::write(&o.out, ow, oh, &pixels)?;
        }
    }
    if o.timings {
        let line = format!(
            "timings op={} impl={} kernel={} pixels={} process_ns={}\n",
            op,
            if o.vector { "vector" } else { "portable" },
            kernel,
            pixels,
            ns
        );
        let _ = std::io::stderr().write_all(line.as_bytes());
    }
    Ok(())
}

fn main() {
    let args: Vec<Vec<u8>> = std::env::args_os().skip(1).map(|a| a.into_vec()).collect();
    let code = match run(&args) {
        Ok(()) => 0,
        Err(f) => f.report(),
    };
    std::process::exit(code);
}
