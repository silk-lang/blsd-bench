# Silk benchmarks

Build times, times after an edit, run times, memory use and program sizes of Silk and `silk cc`, next to Clang, GCC, FTLC, Rust, Zig, Go and Blood.

## Run them

You need [Silk](https://github.com/silk-lang/silk). Nothing else is required: compilers that you don't have are left out.

~~~sh
silk task doctor     # which compilers are here, and how to get the others
silk task bench      # measure everything, then write the report
~~~

The report is one HTML file in `results/`. On a Mac it opens by itself.

A run with all compilers takes about half an hour on a machine with four processors. One program with Silk alone takes less than a minute. Words choose what is measured:

~~~sh
silk task bench silk                       # only Silk and silk cc
silk task bench sqlbench raybench rust zig # two programs, two compilers
silk task bench silk-direct opt build      # clean release builds with the Direct backend
silk task bench --full                     # more samples, and every edit for every compiler
~~~

| Kind | Words |
| --- | --- |
| Programs | `sqlbench` `raybench` `sitebench` `gbbench` `imagebench` `physbench` `toolbench` `blsd` `self` |
| Compilers | `silk-direct` `silk-llvm` `c-silkcc-direct` `c-silkcc-direct-one` `c-silkcc-llvm` `c-clang` `c-ftlc` `cpp-gcc` `cpp-clang` `cpp-ftlc` `rust` `zig` `go` `blood` `blood-direct` |
| Groups | `silk` (with `silk cc`), `c`, `cpp`, `clang`, `ftlc` |
| Profiles | `dev` `opt` |
| Parts | `build` `run` `edit` |

Compare two runs, for example before and after a change to the compiler:

~~~sh
silk task report results/NEW.jsonl results/OLD.jsonl
~~~

Compilers are taken from the `PATH`. To use another one, set `SILK`, `CLANG`, `CLANGXX`, `GXX`, `FTLC`, `RUSTC` and `CARGO`, `ZIG`, `GO`, `BLOOD` or `NINJA` to its path. With `SILK_SOURCE` set to a checkout of the compiler, Silk also builds itself.

## What is measured

| Program | What it is |
| --- | --- |
| `sqlbench` | a small SQL database |
| `raybench` | a ray tracer |
| `sitebench` | a static site generator |
| `gbbench` | a Game Boy emulator |
| `imagebench` | image operations, with plain and with vector code |
| `physbench` | a physics engine with bodies, joints and cloth |
| `toolbench` | 101 command line tools in one program |
| `blsd` | an `ls` with icons, colours and trees (x86-64 Linux only) |
| `self` | the Silk compiler building itself (through LLVM only with `--full`) |

Each program is written in every language, under `programs/<name>/<language>`, and all of them have to give the same result. `blsd` has no C or C++ version, and `physbench` and `self` are only Silk: they compare its two backends.

- **Clean build**: nothing is cached from the project. Compilers take turns, so a slow moment of the machine hits all of them. The first round is not counted, except for builds that take over five seconds. The first build with a compiler in a run never counts.
- **After install**: the first build of a project with what the compiler's installer has prepared. Silk's runs `silk warm`, which compiles common modules of the standard library, and clean builds do not use the result. For the other compilers there is no difference, as Rust brings its library compiled and Go starts clean builds with it, so the report shows their clean builds.
- **After an edit**: the program was built, one change is made, and the next build is timed. The changes are ordinary patches in `programs/<name>/edits`: a comment, a message, the body of a function, a parameter, a field, a constant, a new function or file, several files at once, a type error, and going back. The build has to succeed and the program has to change; a type error has to be reported. Compilers whose clean build takes over a second get the four most telling edits, and over ten seconds just one, unless `--full` is given.
- **Run**: every program does the same work in shuffled rounds, on one processor on Linux. Every result is checked against a digest from an independent implementation, or between all programs where it depends on the machine.
- **Memory** is the peak of the largest process of a build or run. The tools `sort` and `du` run once more without the shell for it, which is larger than they are. **Size** is that of the program, as it is and stripped.

`dev` is `-O0 -g` or the debug profile, `opt` is `-O2` or the release profile. No compiler gets a profile of these programs, and all build for any processor of the architecture. [`runner/build.silk`](runner/build.silk) has every command.

Times come from one machine and one moment. Run the comparison you care about again before you rely on a few percent.

## What the numbers do not show

This compares programs, not languages by themselves. Every version of a program does the same job, writes the same bytes and reads the same formats, but each one is written the way its language is usually written. So a version can use another data structure, another sort or another way to read a file, and a language's own standard library is part of what is measured. A few percent between two languages may well come from such a choice.

- To compare **compilers**, look at rows with the same source: `silk cc`, Clang and FTLC build the same C files, GCC, Clang and FTLC the same C++ files, and the two backends of Silk the same Silk files.
- To compare **languages**, take the numbers as those of one careful program in each, and read the sources before you draw a conclusion.
- Starting a program counts too. Those of GCC and Clang load the shared C and C++ libraries, which takes a C++ tool about 1.4 ms here, against 0.13 ms for those of Silk and FTLC, which are linked statically. Those of Rust and Blood take about 1 ms longer than Silk's. That is most of the difference in short runs such as `find` and `du`.
- A compiler may replace a whole loop. On x86-64 Linux Silk's computes the plain table loop of `cksum` with carry-less multiplications, in C files too, and that decides the `base64` row of `toolbench`.
- Memory comes from each language's usual allocator. Those of Silk and FTLC ask Linux for huge pages, and glibc does not unless it is told to. This helps programs that work on large blocks, such as `transpose` in `imagebench`.
- C and C++ are built file by file with `-O2`, without optimization across files, as most of their projects are. Silk and Rust see all of a program or package at once.

A version that is slower because it was written with less care is a mistake here, and so is a check that only some versions make. Please report both.

## Files

- `tasks.silk` and `runner/`: the benchmark itself, in Silk
- `programs/`: the programs, their edits and their inputs
- `report/template.html`: the page
- `results/`: one line of JSON per result
- `studies/blsd/`: the earlier study of `blsd` across Blood, Silk and Rust, with its raw data and scripts

## Licences and sources

- `programs/blsd` is adapted from [stolinski/blsd at 74ac3e25](https://github.com/stolinski/blsd/tree/74ac3e258143ca48e1bbe8d625f668f3d75c143d) under Apache-2.0. Its icon tables derive from lsd-rs/lsd at 84aee40. See [LICENSE](programs/blsd/blood/LICENSE) and [LICENSE-lsd](programs/blsd/blood/LICENSE-lsd). The ports are under Apache-2.0 too.
- `programs/physbench` comes from the `physics`, `gfx_math` and `graphics_math` modules of [silk-modules](https://github.com/silk-lang/silk-modules), without the parts that its scenes don't use.
- `programs/gbbench` follows [SameBoy](https://github.com/LIJI32/SameBoy) 1.0.5, whose Expat licence is in [c/sameboy/LICENSE](programs/gbbench/c/sameboy/LICENSE) and, for the C++ version, in [cpp/LICENSE](programs/gbbench/cpp/LICENSE). Its boot programs come from there. The test images [dmg-acid2](https://github.com/mattcurrie/dmg-acid2) and [cgb-acid2](https://github.com/mattcurrie/cgb-acid2) are under MIT; their licences are beside them.
- The photo of `programs/imagebench` is a smaller crop of "Moraine Lake 17092005" by Gorgo, which the author has placed in the public domain (Wikimedia Commons).
