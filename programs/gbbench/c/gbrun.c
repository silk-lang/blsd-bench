/* gbbench headless driver for the SameBoy core (Track A).
 *
 * Runs one ROM for a fixed number of frames with a fixed input script and
 * prints a deterministic run digest (see spec/RUN.md). The core is the
 * vendored SameBoy source, unchanged; this file only uses its public API
 * plus GB_INTERNAL reads of CPU registers for the final state line.
 */
#ifndef GB_INTERNAL
#define GB_INTERNAL
#endif
#include <Core/gb.h>
#include <Core/random.h>

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define FNV_OFFSET 0xcbf29ce484222325ULL
#define FNV_PRIME 0x100000001b3ULL

static uint32_t pixels[256 * 224];
static unsigned frames_done;
static unsigned frames_target;
static unsigned checkpoint_every = 60;
static uint64_t frame_chain = FNV_OFFSET;
static uint64_t audio_hash = FNV_OFFSET;
static uint64_t audio_count;
static uint64_t vblank_types[5];
static FILE *trace_file;
static uint64_t trace_left;

/* input script: sorted (frame, mask) events */
typedef struct { unsigned frame; unsigned mask; } input_event_t;
static input_event_t *events;
static size_t event_count, event_next;

static uint64_t fnv_bytes(uint64_t h, const uint8_t *p, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        h ^= p[i];
        h *= FNV_PRIME;
    }
    return h;
}

static uint64_t fnv_u64(uint64_t h, uint64_t v)
{
    uint8_t b[8];
    for (int i = 0; i < 8; i++) b[i] = (uint8_t)(v >> (8 * i));
    return fnv_bytes(h, b, 8);
}

static uint64_t framebuffer_hash(void)
{
    uint64_t h = FNV_OFFSET;
    for (unsigned i = 0; i < 160 * 144; i++) {
        uint32_t px = pixels[i];
        uint8_t b[3] = {(uint8_t)(px >> 16), (uint8_t)(px >> 8), (uint8_t)px};
        h = fnv_bytes(h, b, 3);
    }
    return h;
}

static uint32_t rgb_encode(GB_gameboy_t *gb, uint8_t r, uint8_t g, uint8_t b)
{
    (void)gb;
    return ((uint32_t)r << 16) | ((uint32_t)g << 8) | b;
}

static void vblank(GB_gameboy_t *gb, GB_vblank_type_t type)
{
    (void)gb;
    if (frames_done >= frames_target) return;
    if ((unsigned)type < 5) vblank_types[type]++;
    frames_done++;
    if (frames_done % checkpoint_every == 0 || frames_done == frames_target) {
        uint64_t fb = framebuffer_hash();
        frame_chain = fnv_u64(fnv_u64(fnv_u64(frame_chain, frames_done), (uint64_t)type), fb);
        printf("frame %u %u %016llx\n", frames_done, (unsigned)type, (unsigned long long)fb);
    }
}

static void sample(GB_gameboy_t *gb, GB_sample_t *s)
{
    (void)gb;
    if (frames_done >= frames_target) return;
    uint8_t b[4] = {
        (uint8_t)((uint16_t)s->left), (uint8_t)((uint16_t)s->left >> 8),
        (uint8_t)((uint16_t)s->right), (uint8_t)((uint16_t)s->right >> 8),
    };
    audio_hash = fnv_bytes(audio_hash, b, 4);
    audio_count++;
}

static void log_cb(GB_gameboy_t *gb, const char *string, GB_log_attributes_t attributes)
{
    (void)gb; (void)string; (void)attributes;
}

/* Debug aid for ports (not part of timed runs): one line per executed
 * instruction, before it runs. See spec/RUN.md "Trace". */
static void trace_cb(GB_gameboy_t *gb, uint16_t address, uint8_t opcode)
{
    if (!trace_left) return;
    trace_left--;
    fprintf(trace_file, "%u %04x %02x af=%04x bc=%04x de=%04x hl=%04x sp=%04x ly=%02x div=%04x ime=%d\n",
            frames_done, address, opcode, gb->af, gb->bc, gb->de, gb->hl, gb->sp,
            gb->io_registers[GB_IO_LY], gb->div_counter, gb->ime ? 1 : 0);
}

static uint8_t *read_file(const char *path, size_t *size)
{
    FILE *f = fopen(path, "rb");
    if (!f) { fprintf(stderr, "gbrun: cannot open %s\n", path); exit(2); }
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *buf = malloc(n > 0 ? (size_t)n : 1);
    if (n > 0 && fread(buf, 1, (size_t)n, f) != (size_t)n) { fprintf(stderr, "gbrun: short read %s\n", path); exit(2); }
    fclose(f);
    *size = (size_t)n;
    return buf;
}

static void load_input(const char *path)
{
    FILE *f = fopen(path, "r");
    if (!f) { fprintf(stderr, "gbrun: cannot open %s\n", path); exit(2); }
    size_t cap = 64;
    events = malloc(cap * sizeof(*events));
    char line[256];
    while (fgets(line, sizeof(line), f)) {
        if (line[0] == '#' || line[0] == '\n') continue;
        unsigned frame, mask;
        if (sscanf(line, "%u %x", &frame, &mask) != 2) { fprintf(stderr, "gbrun: bad input line: %s", line); exit(2); }
        if (event_count && frame < events[event_count - 1].frame) { fprintf(stderr, "gbrun: input not sorted\n"); exit(2); }
        if (event_count == cap) { cap *= 2; events = realloc(events, cap * sizeof(*events)); }
        events[event_count].frame = frame;
        events[event_count].mask = mask & 0xFF;
        event_count++;
    }
    fclose(f);
}

static double now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000.0 + ts.tv_nsec / 1e6;
}

static void usage(void)
{
    fprintf(stderr, "usage: gbrun --model dmg|cgb --boot BOOT.bin --frames N [--every K] [--input FILE] [--audio RATE] [--dump OUT.ppm] [--trace FILE [--trace-limit N]] [--timings] ROM\n");
    exit(2);
}

int main(int argc, char **argv)
{
    const char *model_name = NULL, *boot_path = NULL, *input_path = NULL, *rom_path = NULL, *dump_path = NULL, *trace_path = NULL;
    unsigned long long trace_limit = 2000000;
    unsigned audio_rate = 0;
    int timings = 0;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--model") && i + 1 < argc) model_name = argv[++i];
        else if (!strcmp(argv[i], "--boot") && i + 1 < argc) boot_path = argv[++i];
        else if (!strcmp(argv[i], "--frames") && i + 1 < argc) frames_target = (unsigned)strtoul(argv[++i], NULL, 10);
        else if (!strcmp(argv[i], "--every") && i + 1 < argc) checkpoint_every = (unsigned)strtoul(argv[++i], NULL, 10);
        else if (!strcmp(argv[i], "--input") && i + 1 < argc) input_path = argv[++i];
        else if (!strcmp(argv[i], "--audio") && i + 1 < argc) audio_rate = (unsigned)strtoul(argv[++i], NULL, 10);
        else if (!strcmp(argv[i], "--dump") && i + 1 < argc) dump_path = argv[++i];
        else if (!strcmp(argv[i], "--trace") && i + 1 < argc) trace_path = argv[++i];
        else if (!strcmp(argv[i], "--trace-limit") && i + 1 < argc) trace_limit = strtoull(argv[++i], NULL, 10);
        else if (!strcmp(argv[i], "--timings")) timings = 1;
        else if (argv[i][0] == '-') usage();
        else rom_path = argv[i];
    }
    if (!model_name || !boot_path || !rom_path || !frames_target || !checkpoint_every) usage();
    GB_model_t model;
    if (!strcmp(model_name, "dmg")) model = GB_MODEL_DMG_B;
    else if (!strcmp(model_name, "cgb")) model = GB_MODEL_CGB_E;
    else usage();
    if (input_path) load_input(input_path);

    double t0 = now_ms();
    GB_random_set_enabled(false);
    static GB_gameboy_t gb;
    GB_init(&gb, model);
    size_t boot_size, rom_size;
    uint8_t *boot = read_file(boot_path, &boot_size);
    uint8_t *rom = read_file(rom_path, &rom_size);
    GB_load_boot_rom_from_buffer(&gb, boot, boot_size);
    GB_load_rom_from_buffer(&gb, rom, rom_size);
    GB_set_pixels_output(&gb, pixels);
    GB_set_rgb_encode_callback(&gb, rgb_encode);
    GB_set_vblank_callback(&gb, vblank);
    GB_set_log_callback(&gb, log_cb);
    GB_set_color_correction_mode(&gb, GB_COLOR_CORRECTION_CORRECT_CURVES);
    GB_set_emulate_joypad_bouncing(&gb, false);
    GB_set_rtc_mode(&gb, GB_RTC_MODE_SYNC_TO_HOST);
    if (audio_rate) {
        GB_set_sample_rate(&gb, audio_rate);
        GB_set_highpass_filter_mode(&gb, GB_HIGHPASS_ACCURATE);
        GB_apu_set_sample_callback(&gb, sample);
    }
    gb.turbo = gb.turbo_dont_skip = true;
    if (trace_path) {
        trace_file = fopen(trace_path, "w");
        if (!trace_file) { fprintf(stderr, "gbrun: cannot write %s\n", trace_path); return 2; }
        trace_left = trace_limit;
        GB_set_execution_callback(&gb, trace_cb);
    }

    printf("gbrun 1\n");
    double t1 = now_ms();
    uint64_t cycles = 0;
    while (frames_done < frames_target) {
        while (event_next < event_count && events[event_next].frame <= frames_done) {
            GB_set_key_mask(&gb, (GB_key_mask_t)events[event_next].mask);
            event_next++;
        }
        cycles += GB_run(&gb);
    }
    double t2 = now_ms();

    uint64_t fb = framebuffer_hash();
    printf("vblanks normal=%llu lcd_off=%llu artificial=%llu repeat=%llu skipped=%llu\n",
           (unsigned long long)vblank_types[0], (unsigned long long)vblank_types[1],
           (unsigned long long)vblank_types[2], (unsigned long long)vblank_types[3],
           (unsigned long long)vblank_types[4]);
    printf("cycles %llu\n", (unsigned long long)cycles);
    printf("final_fb %016llx\n", (unsigned long long)fb);
    printf("frame_chain %016llx\n", (unsigned long long)frame_chain);
    printf("audio %llu %016llx\n", (unsigned long long)audio_count, (unsigned long long)audio_hash);
    printf("cpu af=%04x bc=%04x de=%04x hl=%04x sp=%04x pc=%04x\n",
           gb.af, gb.bc, gb.de, gb.hl, gb.sp, gb.pc);
    if (trace_file) {
        int failed = ferror(trace_file);
        if (fclose(trace_file) || failed) { fprintf(stderr, "gbrun: cannot write %s\n", trace_path); return 2; }
    }
    if (dump_path) {
        FILE *f = fopen(dump_path, "wb");
        if (!f) { fprintf(stderr, "gbrun: cannot write %s\n", dump_path); return 2; }
        fprintf(f, "P6\n160 144\n255\n");
        for (unsigned i = 0; i < 160 * 144; i++) {
            uint8_t b[3] = {(uint8_t)(pixels[i] >> 16), (uint8_t)(pixels[i] >> 8), (uint8_t)pixels[i]};
            fwrite(b, 1, 3, f);
        }
        int failed = ferror(f);
        if (fclose(f) || failed) { fprintf(stderr, "gbrun: cannot write %s\n", dump_path); return 2; }
    }
    if (timings) {
        fprintf(stderr, "timing setup_ms=%.3f run_ms=%.3f\n", t1 - t0, t2 - t1);
    }
    return 0;
}
