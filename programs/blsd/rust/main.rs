mod cli;
mod render;
pub mod scan;
mod tables;
use cli::*;
use render::*;
use scan::*;
use std::ffi::{CStr, CString};
use std::fmt::Write as _;
use std::{
    env, fs,
    io::{self, IsTerminal, Write},
    mem, process,
};
fn valid_glob(v: &str) -> bool {
    let mut it = v.chars();
    while let Some(c) = it.next() {
        if c == '[' {
            if matches!(it.next(), None | Some(']')) || !it.any(|x| x == ']') {
                return false;
            }
        } else if c == '\\' && it.next().is_none() {
            return false;
        }
    }
    true
}
fn valid_date(v: &str) -> bool {
    if !v.starts_with('+') || v.lines().count() > 2 {
        return false;
    }
    let mut it = v.chars();
    while let Some(c) = it.next() {
        if c == '%' {
            loop {
                match it.next() {
                    Some(c) if ".:#_-0369".contains(c) => continue,
                    Some(c) if "AaBbCcDdeFfGgHhIjklMmNnPpRrSsTtUuVvWwXxYyZz+%".contains(c) => break,
                    _ => return false,
                }
            }
        }
    }
    true
}
fn envval(k: &str) -> String {
    env::var(k).unwrap_or_default()
}
fn parse(o: &mut Options, args: &[String]) -> Result<(), String> {
    let mut pos = false;
    let mut iter = args.iter();
    while let Some(a) = iter.next() {
        if pos || a == "-" || !a.starts_with('-') {
            o.paths.push(a.clone());
            continue;
        }
        if a == "--" {
            pos = true;
            continue;
        }
        let full = a.starts_with("--");
        let mut p = if full { 2 } else { 1 };
        while p < a.len() {
            let end = if full {
                a.find('=').unwrap_or(a.len())
            } else {
                p + 1
            };
            let k = a.get(p..end).ok_or_else(|| a.clone())?;
            p = end;
            if full && k.len() < 2 {
                return Err(a.clone());
            }
            if toggle(o, k) {
                if full && p < a.len() {
                    return Err(a.clone());
                }
                continue;
            }
            let k = match k {
                "w" => "width",
                "I" => "ignore-glob",
                _ if !full => return Err(a.clone()),
                _ => k,
            };
            let v = if p < a.len() {
                a[p..].strip_prefix('=').unwrap_or(&a[p..])
            } else {
                iter.next().ok_or_else(|| a.clone())?
            };
            if !option(o, k, v) {
                return Err(a.clone());
            }
            break;
        }
    }
    Ok(())
}
fn config_key(o: &mut Options, k: &str, v: &str) -> bool {
    let yes = v == "true";
    match k {
        "color.theme" => {
            o.light = v.into();
            o.dark = v.into()
        }
        "color.theme.dark" => o.dark = v.into(),
        "color.theme.light" => o.light = v.into(),
        "icons.separator" => o.separator = v.into(),
        "sorting.reverse" => o.reverse = yes,
        "recursion.enabled" => o.recursive = yes,
        "layout" => o.configured = v.into(),
        "symlink-arrow" => o.arrow = v.into(),
        "display" => {
            o.show = v.into();
            o.dirs = v == "directory-only"
        }
        "indicators" => {
            if yes {
                o.indicator = "classify".into()
            }
        }
        _ if yes || v == "false" => return !yes || toggle(o, k),
        _ => {
            return option(
                o,
                match k {
                    "sorting.column" => "sort",
                    "sorting.dir-grouping" => "group-dirs",
                    "icons.when" => "icon",
                    "color.when" => "color",
                    "icons.theme" => "icon-theme",
                    "ignore-globs" => "ignore-glob",
                    "recursion.depth" => "depth",
                    "truncate-owner.after" => "truncate-owner-after",
                    "truncate-owner.marker" => "truncate-owner-marker",
                    _ => k,
                },
                v,
            )
        }
    }
    true
}
fn configure(o: &mut Options, flags: &Options) -> bool {
    if flags.skip {
        return true;
    }
    let mut paths = vec![];
    if !flags.config.is_empty() {
        paths.push(flags.config.clone())
    } else {
        for (key, sub) in [("HOME", ".config/lsd"), ("XDG_CONFIG_HOME", "lsd")] {
            let base = envval(key);
            if base.is_empty() || key.starts_with('X') && !base.starts_with('/') {
                continue;
            }
            for ext in ["yaml", "yml"] {
                paths.push(format!("{base}/{sub}/config.{ext}"))
            }
        }
    }
    for path in paths {
        let Ok(text) = fs::read_to_string(&path) else {
            if !flags.config.is_empty() {
                eprintln!("blsd: warning: cannot read {}", safe(&path));
                return false;
            }
            continue;
        };
        let mut stack: Vec<(usize, &str)> = vec![];
        for raw in text.lines() {
            let a = raw.trim();
            if a.is_empty() || a.starts_with('#') || a == "---" || a == "..." {
                continue;
            }
            let indent = raw.len() - raw.trim_start().len();
            let item = a.starts_with("- ");
            while stack
                .last()
                .is_some_and(|&(i, _)| i > indent || !item && i == indent)
            {
                stack.pop();
            }
            let (k, v) = if item {
                ("", &a[2..])
            } else if let Some((k, v)) = a.split_once(':') {
                (k.trim(), v.trim())
            } else {
                eprintln!("blsd: warning: invalid YAML");
                return flags.config.is_empty();
            };
            if v.is_empty() {
                stack.push((indent, k));
                continue;
            }
            let key = stack
                .iter()
                .map(|x| x.1)
                .chain([k])
                .filter(|x| !x.is_empty())
                .collect::<Vec<_>>()
                .join(".");
            let xs = if v.starts_with('[') && v.ends_with(']') {
                v[1..v.len() - 1].split(',').collect()
            } else {
                vec![v]
            };
            for x in xs {
                if !config_key(o, &key, x.trim().trim_matches(['\'', '"'])) {
                    eprintln!(
                        "blsd: warning: invalid configuration field {} in {}",
                        safe(&key),
                        safe(&path)
                    )
                }
            }
        }
        o.defaults = mem::take(&mut o.blocks);
        break;
    }
    true
}
fn has(v: &[String], k: &str) -> bool {
    v.iter().any(|x| x == k)
}
fn resolve(o: &mut Options) -> bool {
    if o.paths.is_empty() {
        o.paths.push(".".into())
    }
    if o.numeric {
        o.long = true
    }
    if o.recursive && (o.dirs || o.layout == "tree") {
        return false;
    }
    if o.first {
        o.group = "first".into()
    }
    if o.classic {
        o.color = "never".into();
        o.icon = "never".into();
        o.link = "never".into();
        o.group = "none".into();
        o.size = "bytes".into();
        o.date = "date".into();
        o.perm = "rwx".into();
        o.arrow = "->".into()
    }
    if o.sort == "git-status" {
        o.sort = "git".into()
    }
    if o.json {
        o.layout = "json".into()
    }
    let tty = io::stdout().is_terminal();
    let mut win = [0u16; 4];
    if tty {
        extern "C" {
            fn ioctl(fd: i32, r: usize, p: *mut u16) -> i32;
        }
        unsafe {
            ioctl(1, 0x5413, win.as_mut_ptr());
        }
    } else {
        o.literal = true
    }
    if o.layout.is_empty() {
        o.layout = if o.long
            || o.inode
            || o.context
            || o.blocks.len() > 1
            || o.allocated && o.configured != "tree"
        {
            "oneline".into()
        } else {
            o.configured.clone()
        };
        if o.layout == "grid" && o.width == 0 && (!tty || win[1] == 0) {
            o.layout = "oneline".into()
        }
    }
    if o.width == 0 {
        o.width = if win[1] == 0 { 80 } else { win[1] as usize }
    }
    if o.blocks.is_empty() {
        if !o.long {
            o.blocks.push("name".into())
        } else if !o.defaults.is_empty() {
            o.blocks = mem::take(&mut o.defaults)
        } else {
            option(o, "blocks", "permission,user,group,size,date,name");
        }
    }
    let mut fields = vec![];
    if o.inode && !has(&o.blocks, "inode") {
        fields.push("inode".into())
    }
    if o.allocated && !has(&o.blocks, "allocated_size") {
        fields.push("allocated_size".into())
    }
    let ctx = o.context && !has(&o.blocks, "context");
    let after = if has(&o.blocks, "group") {
        "group"
    } else if has(&o.blocks, "user") {
        "user"
    } else {
        ""
    };
    if ctx && after.is_empty() {
        fields.push("context".into())
    }
    let insert = o.git && o.long && !has(&o.blocks, "git");
    for k in &o.blocks {
        if k == "name" && insert {
            fields.push("git".into())
        }
        if k != "permission" || o.perm != "disable" {
            fields.push(k.clone())
        }
        if ctx && k == after {
            fields.push("context".into())
        }
    }
    if insert && !has(&fields, "git") {
        fields.push("git".into())
    }
    o.blocks = fields;
    for k in [&mut o.color, &mut o.icon, &mut o.link] {
        *k = if !o.json && (*k == "always" || tty && *k == "auto") {
            "always"
        } else {
            "never"
        }
        .into()
    }
    true
}
fn main() {
    let args = env::args_os()
        .skip(1)
        .map(|x| x.to_string_lossy().into_owned())
        .collect::<Vec<_>>();
    let mut flags = defaults();
    if let Err(k) = parse(&mut flags, &args) {
        eprintln!("blsd: invalid option or value: {}", safe(&k));
        process::exit(2)
    }
    let mut o = defaults();
    if flags.action.is_empty() {
        if !configure(&mut o, &flags) {
            process::exit(2)
        }
        if o.color == "auto" && !envval("NO_COLOR").is_empty() {
            o.color = "never".into()
        }
        option(&mut o, "ftime", &envval("LSD_FILE_TIME"));
        option(
            &mut o,
            "date",
            match envval("TIME_STYLE").as_str() {
                "long-iso" => "+%F %H:%M",
                "full-iso" => "+%F %T.%f %z",
                x => x,
            },
        );
        if !flags.ignores.is_empty() {
            o.ignores.clear()
        }
        if !flags.filters.is_empty() {
            o.filters.clear()
        }
        let _ = parse(&mut o, &args);
    } else {
        o = flags
    }
    if !resolve(&mut o) {
        eprintln!("blsd: -R conflicts with -d and --tree");
        process::exit(2)
    }
    let result = if !o.action.is_empty() {
        io::stdout()
            .write_all(
                match o.action.as_str() {
                    "help" => tables::HELP,
                    "config" => tables::CONFIG,
                    _ => "blsd 0.1.0\n",
                }
                .as_bytes(),
            )
            .map(|_| 0)
    } else {
        run(&mut o)
    };
    process::exit(match result {
        Ok(code) => code,
        Err(e) if e.kind() == io::ErrorKind::BrokenPipe => 141,
        Err(_) => {
            eprintln!("blsd: cannot write output");
            2
        }
    })
}
