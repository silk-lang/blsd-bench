use super::{valid_date, valid_glob};
pub struct Options {
    pub dirs: bool,
    pub long: bool,
    pub numeric: bool,
    pub recursive: bool,
    pub allocated: bool,
    pub total: bool,
    pub reverse: bool,
    pub first: bool,
    pub inode: bool,
    pub context: bool,
    pub git: bool,
    pub gitignore: bool,
    pub noattr: bool,
    pub header: bool,
    pub literal: bool,
    pub nolink: bool,
    pub classic: bool,
    pub json: bool,
    pub skip: bool,
    pub human: bool,
    pub show: String,
    pub layout: String,
    pub configured: String,
    pub follow: String,
    pub action: String,
    pub arrow: String,
    pub paths: Vec<String>,
    pub defaults: Vec<String>,
    pub dark: String,
    pub light: String,
    pub width: usize,
    pub depth: usize,
    pub limit: usize,
    pub truncate: usize,
    pub marker: String,
    pub separator: String,
    pub config: String,
    pub indicator: String,
    pub size: String,
    pub thousands: String,
    pub sort: String,
    pub field: String,
    pub group: String,
    pub color: String,
    pub icon: String,
    pub theme: String,
    pub link: String,
    pub perm: String,
    pub date: String,
    pub ignores: Vec<String>,
    pub filters: Vec<String>,
    pub blocks: Vec<String>,
}
pub fn defaults() -> Options {
    Options {
        dirs: false,
        long: false,
        numeric: false,
        recursive: false,
        allocated: false,
        total: false,
        reverse: false,
        first: false,
        inode: false,
        context: false,
        git: false,
        gitignore: false,
        noattr: false,
        header: false,
        literal: false,
        nolink: false,
        classic: false,
        json: false,
        skip: false,
        human: false,
        show: "visible-only".into(),
        layout: "".into(),
        configured: "grid".into(),
        follow: "never".into(),
        action: "".into(),
        arrow: "⇒".into(),
        paths: Vec::new(),
        defaults: Vec::new(),
        dark: "default".into(),
        light: "default".into(),
        width: 0,
        depth: usize::MAX,
        limit: usize::MAX,
        truncate: usize::MAX,
        marker: "".into(),
        separator: " ".into(),
        config: "".into(),
        indicator: "none".into(),
        size: "default".into(),
        thousands: "none".into(),
        sort: "name".into(),
        field: "mtime".into(),
        group: "none".into(),
        color: "auto".into(),
        icon: "auto".into(),
        theme: "fancy".into(),
        link: "never".into(),
        perm: "rwx".into(),
        date: "date".into(),
        ignores: Vec::new(),
        filters: Vec::new(),
        blocks: Vec::new(),
    }
}
pub fn toggle(o: &mut Options, k: &str) -> bool {
    match k {
        "a" | "all" => o.show = "all".into(),
        "A" | "almost-all" => o.show = "almost-all".into(),
        "d" | "directory-only" => o.dirs = true,
        "l" | "long" => o.long = true,
        "n" | "numeric-uid-gid" | "numeric" => o.numeric = true,
        "1" | "oneline" => o.layout = "oneline".into(),
        "grid" => o.layout = "grid".into(),
        "R" | "recursive" => o.recursive = true,
        "tree" => o.layout = "tree".into(),
        "F" | "classify" => o.indicator = "classify".into(),
        "p" | "slash" => o.indicator = "slash".into(),
        "file-type" => o.indicator = "file-type".into(),
        "h" | "human-readable" => {
            o.size = "default".into();
            o.human = true
        }
        "si" => o.size = "si".into(),
        "s" | "allocated-size" => o.allocated = true,
        "total-size" => o.total = true,
        "S" | "sizesort" => o.sort = "size".into(),
        "t" | "timesort" => o.sort = "time".into(),
        "X" | "extensionsort" => o.sort = "Extension".into(),
        "v" | "versionsort" => o.sort = "version".into(),
        "G" | "gitsort" => o.sort = "git".into(),
        "namesort" => o.sort = "name".into(),
        "U" | "no-sort" => o.sort = "none".into(),
        "f" => {
            o.sort = "none".into();
            o.show = "all".into()
        }
        "r" | "reverse" => o.reverse = true,
        "group-directories-first" => o.first = true,
        "i" | "inode" => o.inode = true,
        "Z" | "context" => o.context = true,
        "L" | "dereference" => o.follow = "all".into(),
        "H" | "dereference-command-line" => o.follow = "args".into(),
        "g" | "git" => o.git = true,
        "gitignore" => o.gitignore = true,
        "no-xattr" => o.noattr = true,
        "header" => o.header = true,
        "N" | "literal" => o.literal = true,
        "no-symlink" => o.nolink = true,
        "classic" => o.classic = true,
        "json" => o.json = true,
        "ignore-config" => o.skip = true,
        "generate-config" => o.action = "config".into(),
        "V" | "version" => o.action = "version".into(),
        "help" => o.action = "help".into(),
        _ => return false,
    }
    true
}
pub fn option(o: &mut Options, k: &str, v: &str) -> bool {
    match k {
        "width" => {
            if let Ok(n) = v.parse() {
                o.width = n
            } else {
                return false;
            }
        }
        "depth" => {
            if let Ok(n) = v.parse() {
                o.depth = n
            } else {
                return false;
            }
        }
        "max-shown" => {
            if let Ok(n) = v.parse() {
                o.limit = n
            } else {
                return false;
            }
        }
        "truncate-owner-after" => {
            if let Ok(n) = v.parse() {
                o.truncate = n
            } else {
                return false;
            }
        }
        "truncate-owner-marker" => {
            o.marker = v.into();
        }
        "icon-separator" => {
            o.separator = v.into();
        }
        "config-file" => {
            if v.is_empty() {
                return false;
            }
            o.config = v.into();
        }
        "indicator-style" => {
            if !matches!(v, "none" | "slash" | "file-type" | "classify") {
                return false;
            }
            o.indicator = v.into();
        }
        "size" => {
            if !matches!(v, "default" | "short" | "iec" | "si" | "bytes") {
                return false;
            }
            o.human = false;
            o.size = v.into();
        }
        "size-separator" => {
            if !matches!(v, "none" | "en") {
                return false;
            }
            o.thousands = v.into();
        }
        "sort" => {
            if !matches!(
                v,
                "name"
                    | "Name"
                    | "size"
                    | "time"
                    | "version"
                    | "extension"
                    | "Extension"
                    | "git"
                    | "git-status"
                    | "none"
            ) {
                return false;
            }
            o.sort = v.into();
        }
        "ftime" => {
            if !matches!(v, "mtime" | "btime" | "ctime" | "atime") {
                return false;
            }
            o.field = v.into();
        }
        "group-dirs" => {
            if !matches!(v, "none" | "first" | "last") {
                return false;
            }
            o.group = v.into();
        }
        "color" => {
            if !matches!(v, "auto" | "always" | "never") {
                return false;
            }
            o.color = v.into();
        }
        "icon" => {
            if !matches!(v, "auto" | "always" | "never") {
                return false;
            }
            o.icon = v.into();
        }
        "icon-theme" => {
            if !matches!(v, "fancy" | "unicode") {
                return false;
            }
            o.theme = v.into();
        }
        "hyperlink" => {
            if !matches!(v, "auto" | "always" | "never") {
                return false;
            }
            o.link = v.into();
        }
        "permission" => {
            if !matches!(v, "rwx" | "octal" | "attributes" | "disable") {
                return false;
            }
            o.perm = v.into();
        }
        "date" => {
            if !matches!(v, "date" | "iso" | "locale" | "relative") && !valid_date(v) {
                return false;
            }
            o.date = v.into();
        }
        "ignore-glob" => {
            if !valid_glob(v) {
                return false;
            }
            o.ignores.push(v.into());
        }
        "tree-filter" => {
            if !valid_glob(v) {
                return false;
            }
            o.filters.push(v.into());
        }
        "blocks" => {
            for b in v.split(',') {
                if !matches!(
                    b,
                    "permission"
                        | "user"
                        | "group"
                        | "context"
                        | "size"
                        | "allocated_size"
                        | "size_value"
                        | "date"
                        | "name"
                        | "inode"
                        | "links"
                        | "git"
                ) {
                    return false;
                }
                o.blocks.push(b.into());
            }
        }
        _ => return false,
    }
    true
}
