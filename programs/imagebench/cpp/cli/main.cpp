// imgb, the C++ port of Imagebench (spec/m1.md, spec/m2.md, spec/m3.md).
// Dispatch happens once per run, outside the pixel loops.
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <memory>
#include <new>
#include <string>
#include <vector>

#include "failure.hpp"
#include "kernels.hpp"
#include "options.hpp"
#include "pam.hpp"

namespace imgb {
namespace {

constexpr std::uint8_t GuardIn = 0x5A;
constexpr std::uint8_t GuardOut = 0xA5;
constexpr std::size_t GuardTail = 64;

/// Memory on a 64-byte boundary.
template <typename T>
class AlignedArray {
public:
    AlignedArray() = default;
    explicit AlignedArray(std::size_t size)
        : data_(static_cast<T*>(::operator new(std::max<std::size_t>(size, 1) * sizeof(T), Alignment))), size_(size) {}

    T* data() const { return data_.get(); }
    std::span<T> span() const { return {data_.get(), size_}; }

private:
    static constexpr std::align_val_t Alignment{64};
    struct Release {
        void operator()(T* p) const { ::operator delete(p, Alignment); }
    };
    std::unique_ptr<T, Release> data_;
    std::size_t size_ = 0;
};

/// Pixels with the run's layout: contiguous from a 64-byte boundary normally. With `--test-layout`, the first
/// pixel sits some bytes after it, rows have extra bytes, a tail follows, and every byte that is no pixel holds
/// a guard value.
class Buffer {
public:
    Buffer() = default;
    Buffer(const Options& o, std::uint32_t width, std::uint32_t height, const char* name, std::uint8_t fill)
        : name_(name), fill_(fill) {
        const std::size_t stride = std::size_t{width} * 4 + (o.layout ? o.layout->padding : 0);
        const std::size_t offset = o.layout ? o.layout->offset : 0;
        memory_ = AlignedArray<std::uint8_t>(offset + stride * height + (o.layout ? GuardTail : 0));
        if (o.layout) std::ranges::fill(memory_.span(), fill);
        view_ = {memory_.data() + offset, width, height, stride};
    }

    MutView view() const { return view_; }

    /// Writes all of it, so that the page faults stay outside the timer (spec/m2.md).
    void touch() const { std::ranges::fill(memory_.span(), fill_); }

    void checkGuards() const {
        const auto bytes = memory_.span();
        const std::size_t offset = static_cast<std::size_t>(view_.data - memory_.data());
        const std::size_t end = offset + view_.stride * view_.height;
        for (std::size_t k = 0; k < bytes.size(); k++) {
            const bool isPixel = k >= offset && k < end && (k - offset) % view_.stride < view_.rowBytes();
            if (!isPixel && bytes[k] != fill_)
                throw Failure{Exit::Guard, "guard: " + std::string(name_) + " byte " + std::to_string(k) + " changed"};
        }
    }

private:
    AlignedArray<std::uint8_t> memory_;
    MutView view_;
    const char* name_ = "";
    std::uint8_t fill_ = 0;
};

void copyRows(View from, MutView to) {
    for (std::uint32_t y = 0; y < from.height; y++) std::ranges::copy(from.row(y), to.row(y).begin());
}

std::string sizeText(View v) { return std::to_string(v.width) + "x" + std::to_string(v.height); }

void checkComposite(const Options& o, View background, View overlay) {
    if (background.width != overlay.width || background.height != overlay.height)
        throw inputFailure(o.inputs[1], "size " + sizeText(overlay) + " does not match background " + sizeText(background));
    for (std::uint32_t y = 0; y < background.height; y++) {
        const auto row = background.row(y);
        for (std::uint32_t x = 0; x < background.width; x++)
            if (row[4 * std::size_t{x} + 3] != 255)
                throw inputFailure(o.inputs[0], "background not opaque at " + std::to_string(x) + "," + std::to_string(y));
    }
}

/// Every buffer of a run. All are allocated and written before the timer starts.
struct Workspace {
    std::vector<Buffer> inputs;
    Buffer output, resized, blurred;
    AlignedArray<std::uint16_t> sums;
    std::vector<AxisTap> xs, ys;
    Histogram counts;

    Workspace(const Options& o, const std::vector<Image>& images) {
        static constexpr const char* Names[] = {"input", "input2"};
        inputs.reserve(images.size());
        for (std::size_t i = 0; i < images.size(); i++) {
            const View from = images[i].view();
            copyRows(from, inputs.emplace_back(o, from.width, from.height, Names[i], GuardIn).view());
        }
        const View src = inputs[0].view();
        size_ = o.size ? *o.size : o.command == Command::Transpose ? Size{src.height, src.width} : Size{src.width, src.height};
        const auto make = [&](const char* name) {
            Buffer b(o, size_.width, size_.height, name, GuardOut);
            if (!o.layout) b.touch();
            return b;
        };
        if (o.command != Command::Histogram) output = make("output");
        if (o.command == Command::Blur || o.command == Command::Pipeline) {
            sums = AlignedArray<std::uint16_t>(pixels() * 4);
            std::ranges::fill(sums.span(), 0xA5A5);
        }
        if (o.size) {
            xs.resize(size_.width);
            ys.resize(size_.height);
        }
        if (o.command == Command::Pipeline) {
            resized = make("intermediate-a");
            blurred = make("intermediate-b");
        }
        counts.fill(0xA5A5A5A5);
    }

    std::uint64_t pixels() const { return std::uint64_t{size_.width} * size_.height; }

    void checkGuards() const {
        for (const Buffer& b : inputs) b.checkGuards();
        for (const Buffer* b : {&output, &resized, &blurred}) b->checkGuards();
    }

private:
    Size size_;
};

void resize(Workspace& w, MutView dst) {
    const View src = w.inputs[0].view();
    portable::resizeTable(src.width, dst.width, w.xs);
    portable::resizeTable(src.height, dst.height, w.ys);
    portable::resize(src, w.xs, w.ys, dst);
}

void process(const Options& o, Workspace& w) {
    const View src = w.inputs[0].view();
    const MutView dst = w.output.view();
    const auto gray = o.useVector ? vector::gray : portable::gray;
    const auto blur = o.useVector ? vector::blur : portable::blur;
    switch (o.command) {
    case Command::Gray: gray(src, dst); break;
    case Command::Composite: (o.useVector ? vector::composite : portable::composite)(src, w.inputs[1].view(), dst); break;
    case Command::Blur: blur(src, w.sums.span(), dst); break;
    case Command::Histogram: portable::histogram(src, w.counts); break;
    case Command::Copy: portable::copy(src, dst); break;
    case Command::Transpose: portable::transpose(src, dst); break;
    case Command::Resize: resize(w, dst); break;
    case Command::Pipeline:
        resize(w, w.resized.view());
        blur(w.resized.view(), w.sums.span(), w.blurred.view());
        gray(w.blurred.view(), dst);
        break;
    }
}

void writeResult(const Options& o, const Workspace& w) {
    if (o.command == Command::Histogram) {
        std::string text;
        for (std::size_t i = 0; i < w.counts.size(); i++) text += std::to_string(i) + " " + std::to_string(w.counts[i]) + "\n";
        writeFile(o.out, {text});
        return;
    }
    const View v = w.output.view();
    if (v.isContiguous()) {
        writePam(o.out, v);
        return;
    }
    const auto packed = std::make_unique_for_overwrite<std::uint8_t[]>(v.rowBytes() * v.height);
    const MutView p{packed.get(), v.width, v.height, v.rowBytes()};
    copyRows(v, p);
    writePam(o.out, p);
}

void run(const Options& o) {
    const std::string op(commandName(o.command));
    std::string kernel = "scalar";
    if (o.useVector) {
        kernel = vector::kernelName(op);
        if (kernel.empty()) throw Failure{Exit::Unsupported, "unsupported: --impl vector for " + op};
    }
    std::vector<Image> images;
    for (const std::string& path : o.inputs) images.push_back(Image::read(path));
    if (o.command == Command::Composite) checkComposite(o, images[0].view(), images[1].view());

    Workspace w(o, images);
    const auto start = std::chrono::steady_clock::now();
    process(o, w);
    const auto time = std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - start);

    if (o.layout) w.checkGuards();
    writeResult(o, w);
    if (o.showTimings) {
        const std::string line = "timings op=" + op + " impl=" + (o.useVector ? "vector" : "portable") + " kernel=" + kernel +
                                 " pixels=" + std::to_string(w.pixels()) + " process_ns=" + std::to_string(time.count()) + "\n";
        std::fputs(line.c_str(), stderr);
    }
}

int report(const Failure& f) {
    std::fputs(("imgb: error: " + f.message + "\n").c_str(), stderr);
    return static_cast<int>(f.code);
}

}  // namespace
}  // namespace imgb

int main(int argc, char** argv) {
    using namespace imgb;
    try {
        const std::span<char* const> args(argv, static_cast<std::size_t>(argc));
        if (const auto options = parseOptions(args.subspan(args.empty() ? 0 : 1))) run(*options);
    } catch (const Failure& f) {
        return report(f);
    } catch (const std::bad_alloc&) {
        return report({Exit::Io, "memory: out of memory"});
    }
    return std::fflush(stdout) == 0 ? 0 : static_cast<int>(Exit::Io);
}
