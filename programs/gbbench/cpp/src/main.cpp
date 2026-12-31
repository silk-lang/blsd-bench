// Runs one ROM for a fixed number of frames with a fixed input script and prints a deterministic digest of the run
// (see spec/RUN.md).
#include <array>
#include <chrono>
#include <cinttypes>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "error.hpp"
#include "gameboy.hpp"

namespace {

using namespace gb;

struct CloseFile {
    void operator()(std::FILE* file) const { std::fclose(file); }
};
using File = std::unique_ptr<std::FILE, CloseFile>;

/// The FNV-1a hash.
class Hash {
public:
    void add(u8 byte) { value_ = (value_ ^ byte) * 0x100000001b3; }
    void addWord(u64 word) {
        for (int i = 0; i < 8; i++) add(u8(word >> (8 * i)));
    }
    u64 value() const { return value_; }

private:
    u64 value_ = 0xcbf29ce484222325;
};

struct Options {
    std::optional<Model> model;
    std::string boot, input, dump, trace, rom;
    unsigned frames = 0;
    unsigned every = 60;
    unsigned audioRate = 0;
    u64 traceLimit = 2000000;
    bool timings = false;
};

[[noreturn]] void usage() {
    std::fputs(
        "usage: gbrun --model dmg|cgb --boot BOOT.bin --frames N [--every K] [--input FILE] [--audio RATE] "
        "[--dump OUT.ppm] [--trace FILE [--trace-limit N]] [--timings] ROM\n",
        stderr);
    std::exit(2);
}

Options parseOptions(int argc, char** argv) {
    Options options;
    std::string model;
    for (int i = 1; i < argc; i++) {
        const std::string_view argument = argv[i];
        const char* const value = i + 1 < argc ? argv[i + 1] : nullptr;
        const auto takes = [&](std::string_view name) {
            if (argument != name || !value) return false;
            i++;
            return true;
        };
        const auto number = [&] { return std::strtoull(value, nullptr, 10); };

        if (takes("--model")) model = value;
        else if (takes("--boot")) options.boot = value;
        else if (takes("--frames")) options.frames = unsigned(number());
        else if (takes("--every")) options.every = unsigned(number());
        else if (takes("--input")) options.input = value;
        else if (takes("--audio")) options.audioRate = unsigned(number());
        else if (takes("--dump")) options.dump = value;
        else if (takes("--trace")) options.trace = value;
        else if (takes("--trace-limit")) options.traceLimit = number();
        else if (argument == "--timings") options.timings = true;
        else if (argument.starts_with('-')) usage();
        else options.rom = argument;
    }
    if (model == "dmg") options.model = Model::Dmg;
    else if (model == "cgb") options.model = Model::Cgb;
    if (!options.model || options.boot.empty() || options.rom.empty() || !options.frames || !options.every) usage();
    return options;
}

File openForReading(const std::string& path) {
    File file(std::fopen(path.c_str(), "rb"));
    if (!file) throw Error("cannot open " + path);
    return file;
}

File openForWriting(const std::string& path) {
    File file(std::fopen(path.c_str(), "wb"));
    if (!file) throw Error("cannot write " + path);
    return file;
}

/// Writes what is left and closes the file.
void finish(File file, const std::string& path) {
    const bool failed = std::ferror(file.get()) != 0;
    if (std::fclose(file.release()) != 0 || failed) throw Error("cannot write " + path);
}

std::vector<u8> readFile(const std::string& path) {
    const File file = openForReading(path);
    std::vector<u8> bytes;
    std::array<u8, 65536> buffer;
    while (const std::size_t count = std::fread(buffer.data(), 1, buffer.size(), file.get())) {
        bytes.insert(bytes.end(), buffer.begin(), buffer.begin() + count);
    }
    if (std::ferror(file.get())) throw Error("short read " + path);
    return bytes;
}

/// From that frame on these keys are held.
struct KeyEvent {
    unsigned frame;
    unsigned mask;
};

std::vector<KeyEvent> readInput(const std::string& path) {
    const File file = openForReading(path);
    std::vector<KeyEvent> events;
    std::array<char, 256> line;
    while (std::fgets(line.data(), line.size(), file.get())) {
        if (line[0] == '#' || line[0] == '\n') continue;
        KeyEvent event{};
        if (std::sscanf(line.data(), "%u %x", &event.frame, &event.mask) != 2) {
            std::string text = line.data();
            if (text.ends_with('\n')) text.pop_back();
            throw Error("bad input line: " + text);
        }
        if (!events.empty() && event.frame < events.back().frame) throw Error("input not sorted");
        events.push_back(event);
    }
    return events;
}

/// Counts and hashes what comes out of the machine.
class Run : public Host {
public:
    explicit Run(const Options& options)
        : options(options), pixels(Width * Lines), machine(*options.model, *this, pixels) {
        machine.loadBootRom(readFile(options.boot));
        machine.loadRom(readFile(options.rom));
        if (options.audioRate) machine.setSampleRate(options.audioRate);
        if (!options.input.empty()) events = readInput(options.input);
        if (!options.trace.empty()) {
            traceFile = openForWriting(options.trace);
            machine.setTracing(true);
        }
    }

    void play() {
        std::size_t next = 0;
        while (!finished()) {
            for (; next < events.size() && events[next].frame <= frames; next++) {
                machine.setKeys(events[next].mask & 0xFF);
            }
            cycles += machine.run();
        }
    }

    void report() const {
        std::printf("vblanks normal=%" PRIu64 " lcd_off=%" PRIu64 " artificial=%" PRIu64 " repeat=%" PRIu64
                    " skipped=%" PRIu64 "\n",
                    kinds[0], kinds[1], kinds[2], kinds[3], kinds[4]);
        std::printf("cycles %" PRIu64 "\n", cycles);
        std::printf("final_fb %016" PRIx64 "\n", hashScreen());
        std::printf("frame_chain %016" PRIx64 "\n", chain.value());
        std::printf("audio %" PRIu64 " %016" PRIx64 "\n", samples, audio.value());
        const Registers& reg = machine.registers();
        std::printf("cpu af=%04x bc=%04x de=%04x hl=%04x sp=%04x pc=%04x\n", reg.af, reg.bc, reg.de, reg.hl, reg.sp,
                    reg.pc);
    }

    void finishTrace(const std::string& path) {
        if (traceFile) finish(std::move(traceFile), path);
    }

    void dumpScreen(const std::string& path) const {
        File file = openForWriting(path);
        std::fprintf(file.get(), "P6\n%d %d\n255\n", Width, Lines);
        for (const u32 pixel : pixels) {
            const std::array<u8, 3> rgb{u8(pixel >> 16), u8(pixel >> 8), u8(pixel)};
            std::fwrite(rgb.data(), 1, rgb.size(), file.get());
        }
        finish(std::move(file), path);
    }

    void frame(Vblank kind) override {
        if (finished()) return;
        kinds[unsigned(kind)]++;
        frames++;
        if (frames % options.every != 0 && !finished()) return;

        const u64 screen = hashScreen();
        chain.addWord(frames);
        chain.addWord(unsigned(kind));
        chain.addWord(screen);
        std::printf("frame %u %u %016" PRIx64 "\n", frames, unsigned(kind), screen);
    }

    void sample(Sample sample) override {
        if (finished()) return;
        for (const i16 side : {sample.left, sample.right}) {
            audio.add(side & 0xFF);
            audio.add((side >> 8) & 0xFF);
        }
        samples++;
    }

    /// Debug aid for ports (not part of timed runs). See spec/RUN.md "Trace".
    void instruction(u16 address, u8 opcode) override {
        if (traced == options.traceLimit) return;
        traced++;
        const Registers& reg = machine.registers();
        std::fprintf(traceFile.get(),
                     "%u %04x %02x af=%04x bc=%04x de=%04x hl=%04x sp=%04x ly=%02x div=%04x ime=%d\n", frames, address,
                     opcode, reg.af, reg.bc, reg.de, reg.hl, reg.sp, machine.line(), machine.divider(),
                     machine.interruptsEnabled());
    }

private:
    bool finished() const { return frames >= options.frames; }

    u64 hashScreen() const {
        Hash hash;
        for (const u32 pixel : pixels) {
            hash.add(u8(pixel >> 16));
            hash.add(u8(pixel >> 8));
            hash.add(u8(pixel));
        }
        return hash.value();
    }

    const Options& options;
    std::vector<u32> pixels;
    GameBoy machine;
    std::vector<KeyEvent> events;
    File traceFile;
    u64 traced = 0;

    unsigned frames = 0;
    u64 cycles = 0;
    std::array<u64, VblankKinds> kinds{};
    Hash chain;
    Hash audio;
    u64 samples = 0;
};

}  // namespace

int main(int argc, char** argv) try {
    using Clock = std::chrono::steady_clock;
    const auto milliseconds = [](Clock::duration time) {
        return std::chrono::duration<double, std::milli>(time).count();
    };

    const Options options = parseOptions(argc, argv);
    const auto start = Clock::now();
    Run run(options);
    std::puts("gbrun 1");
    const auto ready = Clock::now();
    run.play();
    const auto end = Clock::now();

    run.report();
    run.finishTrace(options.trace);
    if (!options.dump.empty()) run.dumpScreen(options.dump);
    if (options.timings) {
        std::fprintf(stderr, "timing setup_ms=%.3f run_ms=%.3f\n", milliseconds(ready - start),
                     milliseconds(end - ready));
    }
    return 0;
} catch (const std::exception& error) {
    std::fprintf(stderr, "gbrun: %s\n", error.what());
    return 2;
}
