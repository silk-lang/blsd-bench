//! rayb: Raybench Rust port (contracts spec/m1.md, spec/m2.md, spec/m3.md m3.1, spec/m4.md m4.1).

mod bvh;
mod camera;
mod cli;
mod intersect;
mod ppm;
mod rays;
mod render;
mod sampling;
mod scene;
mod vecmath;

use cli::{BuildArgs, CliError, Command, RenderArgs, TraceArgs};
use intersect::{closest_brute, Counters, GPrim};
use std::io::Write;
use std::path::Path;
use std::time::Instant;
use vecmath::{Vec3, TMAX, TMIN};

fn lossy(p: &Path) -> String {
    p.as_os_str().to_string_lossy().into_owned()
}

fn read(path: &Path) -> Result<Vec<u8>, CliError> {
    std::fs::read(path).map_err(|_| CliError::Io { path: lossy(path), msg: "cannot read".to_string() })
}

fn write(path: &Path, data: &[u8]) -> Result<(), CliError> {
    std::fs::write(path, data).map_err(|_| CliError::Io { path: lossy(path), msg: "cannot write".to_string() })
}

fn load_scene(path: &Path) -> Result<scene::Scene, CliError> {
    let data = read(path)?;
    scene::parse_scene(&data, path.as_os_str()).map_err(|e| match e {
        scene::SceneError::Parse(e) => CliError::Parse {
            path: match &e.path {
                Some(p) => p.to_string_lossy().into_owned(),
                None => lossy(path),
            },
            line: e.line,
            msg: e.msg.to_string(),
        },
        scene::SceneError::Io(p) => CliError::Io { path: p.to_string_lossy().into_owned(), msg: "cannot read".to_string() },
    })
}

fn stats_line(line: String) {
    let _ = writeln!(std::io::stderr(), "{}", line);
}

/// Stage clock for `--timings` (spec m4.1): each `lap` adds the time since
/// the previous lap to one stage.
struct Timer {
    t: Instant,
    ms: [f64; 4],
}

const PARSE: usize = 0;
const BUILD: usize = 1;
const WORK: usize = 2;
const WRITE: usize = 3;

impl Timer {
    fn new() -> Timer {
        Timer { t: Instant::now(), ms: [0.0; 4] }
    }

    fn lap(&mut self, stage: usize) {
        let now = Instant::now();
        self.ms[stage] += now.duration_since(self.t).as_secs_f64() * 1000.0;
        self.t = now;
    }

    fn line(&self) -> String {
        format!(
            "timings parse_ms={:.3} build_ms={:.3} work_ms={:.3} write_ms={:.3}",
            self.ms[PARSE], self.ms[BUILD], self.ms[WORK], self.ms[WRITE]
        )
    }
}

fn run_render(args: &RenderArgs, tm: &mut Timer) -> Result<(), CliError> {
    let sc = load_scene(&args.scene)?;
    tm.lap(PARSE);
    let b = bvh::Bvh::build(&sc.prims);
    tm.lap(BUILD);
    let opts = render::Options { workers: args.workers, spp: args.spp, depth: args.depth, seed: args.seed };
    let (rgb, st, tiles) = render::render(&sc, b, &opts);
    tm.lap(WORK);
    write(&args.out, &ppm::encode(sc.width, sc.height, &rgb))?;
    tm.lap(WRITE);
    if args.stats {
        stats_line(format!(
            "stats rays={} shadow={} secondary={} nodes={} boxes={} prims={}",
            st.primary, st.shadow, st.secondary, st.trav.nodes, st.trav.boxes, st.trav.prims
        ));
        let mut w = format!("workers {} tiles", tiles.len());
        for t in &tiles {
            w.push_str(&format!(" {}", t));
        }
        stats_line(w);
    }
    Ok(())
}

fn run_build(args: &BuildArgs, tm: &mut Timer) -> Result<(), CliError> {
    let sc = load_scene(&args.scene)?;
    tm.lap(PARSE);
    let b = bvh::Bvh::build(&sc.prims);
    tm.lap(BUILD);
    write(&args.out, b.summary(sc.prims.len()).as_bytes())?;
    tm.lap(WRITE);
    if args.stats {
        stats_line(format!("stats primitives={} nodes={}", sc.prims.len(), b.nodes.len()));
    }
    Ok(())
}

fn run_trace(args: &TraceArgs, tm: &mut Timer) -> Result<(), CliError> {
    let sc = load_scene(&args.scene)?;
    let data = read(&args.rays)?;
    let rays = rays::parse_rays(&data).map_err(|m| CliError::Parse { path: lossy(&args.rays), line: 0, msg: m.to_string() })?;
    drop(data);
    tm.lap(PARSE);
    let mut ctr = Counters::default();
    let mut hits: Vec<(i64, f64)> = Vec::with_capacity(rays.len());
    let vec = |r: &[f64; 6]| (Vec3::new(r[0], r[1], r[2]), Vec3::new(r[3], r[4], r[5]));
    if args.brute {
        let geo: Vec<GPrim> = sc.prims.iter().enumerate().map(|(i, p)| GPrim::new(i as u32, p)).collect();
        tm.lap(BUILD);
        for r in &rays {
            let (o, d) = vec(r);
            hits.push(closest_brute(&geo, o, d, TMIN, TMAX, &mut ctr));
        }
    } else {
        let b = bvh::Bvh::build(&sc.prims);
        tm.lap(BUILD);
        let mut stack = Vec::with_capacity(64);
        for r in &rays {
            let (o, d) = vec(r);
            hits.push(b.closest(o, d, TMIN, TMAX, &mut stack, &mut ctr));
        }
    }
    tm.lap(WORK);
    write(&args.out, &rays::encode_hits(&hits))?;
    tm.lap(WRITE);
    if args.stats {
        let nh = hits.iter().filter(|h| h.0 >= 0).count();
        stats_line(format!(
            "stats rays={} hits={} nodes={} boxes={} prims={}",
            rays.len(),
            nh,
            ctr.nodes,
            ctr.boxes,
            ctr.prims
        ));
    }
    Ok(())
}

fn main() {
    let mut tm = Timer::new();
    let argv: Vec<std::ffi::OsString> = std::env::args_os().skip(1).collect();
    let result = cli::parse_args(&argv).and_then(|cmd| {
        let (r, timings) = match cmd {
            Command::Render(a) => (run_render(&a, &mut tm), a.timings),
            Command::Build(a) => (run_build(&a, &mut tm), a.timings),
            Command::Trace(a) => (run_trace(&a, &mut tm), a.timings),
        };
        if r.is_ok() && timings {
            stats_line(tm.line());
        }
        r
    });
    if let Err(e) = result {
        let _ = writeln!(std::io::stderr(), "{}", e.line());
        std::process::exit(e.exit_code());
    }
}
