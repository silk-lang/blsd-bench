#![allow(dead_code)]
// Adapted from blsd and lsd (84aee40), Apache-2.0. See blood/LICENSE-lsd.
pub const HELP:&str="blsd 0.1.0 — list files\nUsage: blsd [options] [--] [files...]\n  -a, --all\n  -A, --almost-all\n  -d, --directory-only\n  -l, --long\n  -n, --numeric-uid-gid\n  -1, --oneline\n      --grid\n  -R, --recursive\n      --tree\n  -F, --classify\n  -p, --slash\n      --file-type\n  -h, --human-readable\n      --si\n  -s, --allocated-size\n      --total-size\n  -S, --sizesort\n  -t, --timesort\n  -X, --extensionsort\n  -v, --versionsort\n  -G, --gitsort\n      --namesort\n  -U, --no-sort\n  -f  (all, no sort)\n  -r, --reverse\n      --group-directories-first\n  -i, --inode\n  -Z, --context\n  -L, --dereference\n  -H, --dereference-command-line\n  -g, --git\n      --gitignore\n      --no-xattr\n      --header\n  -N, --literal\n      --no-symlink\n      --classic\n      --json\n      --ignore-config\n      --generate-config\n  -V, --version\n      --help\n  -w, --width N\n      --depth N\n      --max-shown N\n      --truncate-owner-after N\n      --truncate-owner-marker TEXT\n      --icon-separator TEXT\n      --config-file TEXT\n      --indicator-style none|slash|file-type|classify\n      --size default|short|iec|si|bytes\n      --size-separator none|en\n      --sort name|Name|size|time|version|extension|Extension|git|git-status|none\n      --ftime mtime|btime|ctime|atime\n      --group-dirs none|first|last\n      --color auto|always|never\n      --icon auto|always|never\n      --icon-theme fancy|unicode\n      --hyperlink auto|always|never\n      --permission rwx|octal|attributes|disable\n      --date date|iso|locale|relative|+FORMAT\n  -I, --ignore-glob glob\n      --tree-filter glob\n      --blocks permission,user,group,context,size,allocated_size,size_value,date,name,inode,links,git";
pub const CONFIG:&str="classic: false\nblocks: [permission, user, group, size, date, name]\ncolor:\n  when: auto\n  theme: default\nicons:\n  when: auto\n  theme: fancy\n  separator: \" \"\nlayout: grid\nsorting:\n  column: name\n  reverse: false\n  dir-grouping: none\nsize: default\npermission: rwx\nsymlink-arrow: ⇒\nhyperlink: never";
pub const FILENAMES:&str=".android \n.ash \n.ash_history \n.asoundrc \n.atom \n.audacity-data \n.bash_history 󱆃\n.bash_logout 󱆃\n.bash_profile 󱆃\n.bashrc 󱆃\n.bpython_history \n.cache 󰃨\n.cargo \n.ccls-cache 󰃨\n.clang-format \n.config \n.cshrc 󱆃\n.dbus \n.doom.d \n.ds_store \n.editorconfig \n.electron-gyp \n.emacs.d \n.env \n.eslintrc.js \n.eslintrc.json \n.eslintrc.yml \n.fastboot \n.fennelrc \n.git \n.git-credentials \n.gitattributes \n.gitconfig \n.github \n.gitignore \n.gitlab-ci.yml \n.gitmodules \n.gnupg 󰢬\n.htaccess \n.htpasswd \n.icons \n.idlerc \n.inputrc \n.java \n.jupyter \n.kshrc \n.lynxrc \n.mailcap 󰇰\n.mime.types 󰙅\n.mozilla \n.mutt \n.muttrc \n.mypy_cache 󰃨\n.neomuttrc \n.nix-channels \n.nix-defexpr \n.node-gyp \n.node_repl_history \n.npm \n.pki \n.profile \n.pypirc \n.python_history \n.release.toml \n.rustup \n.rvm \n.shellcheckrc \n.spacemacs \n.sqlite_history \n.ssh 󰢬\n.tox \n.trash \n.vim \n.viminfo \n.vimrc \n.vscode \n.wgetrc \n.xauthority \n.xinitrc \n.xmodmap \n.xprofile \n.xresources \n.yarnrc \n.zcompdump \n.zlogin 󱆃\n.zlogout 󱆃\n.zprofile 󱆃\n.zsh_history 󱆃\n.zshrc 󱆃\n__pycache__ \na.out \napi 󰒍\nassets \nauthorized_keys \nbackups 󰁯\nbin \nbspwmrc \nbuild \nbuild.ninja \ncache 󰃨\ncargo.lock \ncargo.toml \nchangelog \ncomposer.json \ncomposer.lock \nconf.d \nconfig \nconfig.ac \nconfig.el \nconfig.mk \nconfigure \ncontainerfile \ncontent \ncontributing \ncopyright \ncron.d \ncron.daily \ncron.deny \ncron.hourly \ncron.monthly \ncron.weekly \ncrontab \ncrypttab \ncsh.cshrc 󱆃\ncsh.login 󱆃\ncsh.logout 󱆃\ncss \ncustom.el \ndesktop \ndist \ndoc \ndocker-compose.yml \ndockerfile \ndocuments \ndownloads 󰉍\nenvironment \netc \nfavicon.ico \nfavicons \nfstab \ngitignore_global \ngo.mod \ngo.sum \ngo.work \ngradle \ngradle.properties \ngradlew \ngradlew.bat \ngroup \ngruntfile.coffee \ngruntfile.js \ngruntfile.ls \ngshadow \ngulpfile.coffee \ngulpfile.js \ngulpfile.ls \nheroku.yml \nhidden \nhome \nhostname \nhosts 󰀂\nhtoprc \nicons \nid_dsa 󰷖\nid_ecdsa 󰷖\nid_rsa 󰷖\nimg \ninclude \ninit.el \ninputrc \njenkinsfile \njs \njule.mod \nkbuild \nkconfig \nkdeglobals \nkdenliverc \nknown_hosts \nlib \nlib32 \nlib64 \nlibexec \nlicense \nlicense.md \nlicense.txt \nlicenses \nlocalized \nlsb-release \nmagic \nmail 󰇰\nmaintainers \nmakefile \nmakefile.ac \nmanifest \nmd5sum 󰕥\nmedia \nmeson.build \nmetadata \nmetadata.xml \nmime.types 󰙅\nmodule.symvers \nmusic 󱍙\nmuttrc \nneomuttrc \nnetlify.toml \nnode_modules \nnpmignore \nnvim \nobj \nos-release \npackage-lock.json \npackage.json \npackages.el \npam.d 󰢬\npasswd \npictures 󰉏\npkgbuild \nportage \nprofile \npublic \npyproject.toml \nrc.lua \nreadme \nrequirements.txt 󰌠\nrobots.txt 󰚩\nroot 󰉐\nrubydoc \nruntime.txt 󰌠\nrustfmt.toml \nsass \nsbin \nscripts \nscss \nsha256sum 󰕥\nshadow \nshare \nshells \nsource 󱧼\nsrc 󱧼\nstatic \nstd 󰅱\nstyles \nsubgid \nsubuid \nsudoers \nsxhkdrc \ntemplate \ntest 󰙨\ntests 󰙨\ntigrc \ntimezone \ntox.ini \nts \nunlicense \nurl \nuser-dirs.dirs \nvagrantfile \nvendor 󰫦\nvenv 󰌠\nvideos \nvim \nvimrc \nwebpack.config.js 󰜫\nwgetrc \nxbps-src \nxbps.d \nxmonad.hs \nxorg.conf.d \nyarn.lock \nzathurarc \n";
pub const EXTENSIONS:&str="1 \n2 \n3 \n4 \n5 \n6 \n7 \n7z \n8 \n890 󰅞\na \nai \nape \napk \napng \nar \nasc 󰦝\nasm \nasp \navi \navif \navro \nawk \nbak 󰁯\nbash \nbash_history \nbash_profile \nbashrc \nbat \nbin \nbio 󰐑\nblend 󰂫\nblend1 󰂫\nbmp \nbz2 \nc \nc++ \ncc \ncfg \ncip 󰅞\ncjs \ncl 󰅲\nclass \nclj \ncljs \ncls \ncmd \ncoffee \nconf \ncp \ncpp \ncs 󰌛\ncsh \ncshtml \ncsproj 󰌛\ncss \ncsv \ncsx 󰌛\ncts \ncue \ncxx \ncypher \ndart \ndat \ndb \ndeb \ndesktop \ndiff \ndll \ndoc \ndockerfile \ndocx \ndownload \nds_store \ndump \nebook \nebuild \neclass \neditorconfig \negg-info \nejs \nel 󰅲\nelc 󰅲\nelf \nelm \nenv \neot \nepub \nerb \nerl \nex \nexe \nexs \nfish \nflac \nflv \nfnl \nfont \nfpl 󰐑\nfs \nfsi \nfsx \ngdoc \ngemfile \ngemspec \ngform \ngif \ngit \ngo \ngpg 󰦝\ngradle \ngsheet \ngslides \nguardfile \ngv 󱁉\ngz \nh \nhbs \nheic \nheif \nheix \nhh \nhpp \nhs \nhtm \nhtml \nhxx \nico \nimage \nimg \niml \nin \ninfo \nini \nipynb \niso \nj2 \njar \njava \njinja \njl \njpeg \njpg \njs \njson \njsonc \njsx \njule \nkey 󰌆\nksh \nkt \nkts \nkusto \nld \nldb \nless \nlhs \nlicense \nlisp 󰅲\nlist \nlocalized \nlock \nlog \nlss \nlua \nlz \nm3u 󰐑\nm3u8 󰐑\nm4 \nm4a \nm4v \nmagnet \nmake \nmakefile \nmalloy \nman \nmarkdown \nmd \nmgc \nmjs \nmk \nmkd \nmkv \nml \nmli \nmll \nmly \nmobi \nmov \nmp3 \nmp4 \nmsi \nmts \nmustache \nnim \nnimble \nnix \nnpmignore \no \nodp \nods \nodt \nogg \nogv \nold 󰁯\nopus \norg \norig 󰁯\notf \npart \npatch \npdb 󰪪\npdf \npem 󰌆\nphar \nphp \npkg \npl \nplist \npls 󰐑\nplx \npm \npng \npod \npp \nppt \npptx \nprocfile \nproperties \nprql \nps1 \npsd \npub 󰌆\npug \npxm \npy \npyc \nr 󰟔\nrakefile \nrar \nrazor \nrb \nrdata 󰟔\nrdb \nrdoc \nrds 󰟔\nreadme \nrl \nrlib \nrmd \nrmeta \nrpm \nrproj 󰗆\nrq \nrs \nrspec \nrspec_parallel \nrspec_status \nrss \nrtf \nru \nrubydoc \ns \nsass \nsbv 󰅞\nscala \nscc 󰅞\nscpt \nscss \nsh \nshell \nsig \nslim \nsln \nslt 󰈡\nsmi 󰅞\nso \nsql \nsqlite3 \nsrt 󰨖\nstyl \nstylus \nsub 󰨖\nsublime-menu \nsublime-package \nsublime-project \nsublime-session \nsvelte \nsvg \nswift \nswp \nsym \nt \ntar \ntaz \ntbz \ntbz2 \ntex \ntgz \ntiff \ntimestamp \ntoml \ntorrent 󰒍\ntrash \nts \ntsx \nttc \nttf \ntwig \ntxt \nunity \nunity32 \nvideo \nvim \nvlc 󰐑\nvtt 󰅞\nvue 󰡄\nwav \nwebm \nwebp \nwhl \nwindows \nwma \nwmv \nwoff \nwoff2 \nwpl 󰐑\nxbps \nxcf \nxls \nxlsx \nxml \nxul \nxz \nyaml \nyml \nzig \nzip \nzon \nzsh \nzsh-theme \nzshrc \nzst \n";
pub const UNICODE: [&str; 10] = ["📂", "📄", "📩", "📬", "🏗️", "🗂️", "🔖", "🖨️", "💽", "📟"];
pub const FANCY: [&str; 10] = ["", "", "󰈲", "󰆨", "", "", "", "", "󰜫", ""];
pub const TYPES: [&str; 10] = [
    "dir",
    "file",
    "pipe",
    "socket",
    "executable",
    "symlink-dir",
    "symlink-file",
    "device-char",
    "device-block",
    "special",
];
pub const DIR_NAMES: [&str; 20] = [
    ".git",
    ".config",
    "desktop",
    "documents",
    "downloads",
    "node_modules",
    "pictures",
    "music",
    "videos",
    "bin",
    "src",
    "lib",
    "public",
    "private",
    "assets",
    "backups",
    "config",
    ".github",
    "target",
    "build",
];
pub const INDICATORS: [&str; 10] = ["di", "fi", "pi", "so", "ex", "ln", "ln", "cd", "bd", "no"];
pub const DARK: [u64; 10] = [33, 184, 44, 44, 40, 44, 44, 172, 44, 44];
pub const LIGHT: [u64; 10] = [20, 100, 30, 30, 28, 30, 30, 130, 30, 30];
pub const COLOR_KEYS: [&str; 10] = [
    "file-type.dir.no-uid",
    "file-type.file.no-exec-no-uid",
    "file-type.pipe",
    "file-type.socket",
    "file-type.file.exec-no-uid",
    "file-type.symlink.default",
    "file-type.symlink.default",
    "file-type.char-device",
    "file-type.block-device",
    "file-type.special",
];
