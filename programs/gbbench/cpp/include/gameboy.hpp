// The whole machine: a DMG (CPU B) or a CGB (CPU E). Its parts see each other's state all the time, so they are one
// class, and each has its own source file.
#pragma once

#include <array>
#include <span>
#include <vector>

#include "apu.hpp"
#include "cartridge.hpp"
#include "host.hpp"
#include "lcd_state.hpp"
#include "pixels.hpp"
#include "registers.hpp"
#include "types.hpp"

namespace gb {

enum class Model { Dmg, Cgb };

class GameBoy {
public:
    /// The screen gets 160 x 144 pixels, 0xRRGGBB each.
    GameBoy(Model model, Host& host, std::span<u32> screen);
    GameBoy(const GameBoy&) = delete;
    GameBoy& operator=(const GameBoy&) = delete;

    void loadBootRom(std::span<const u8> image);
    /// Throws an Error for a cartridge type that isn't supported.
    void loadRom(std::span<const u8> image);
    void setSampleRate(unsigned rate);
    void setTracing(bool on) { tracing = on; }
    /// One bit for each of: right, left, up, down, A, B, select, start.
    void setKeys(u8 mask);

    /// Runs one instruction, or a bit of waiting. Returns the time passed in 8 MHz ticks.
    unsigned run();

    const Registers& registers() const { return reg; }
    u8 line() const { return ioRegisters[io::LY]; }
    u16 divider() const { return divCounter; }
    bool interruptsEnabled() const { return ime; }

private:
    friend struct Instructions;

    bool isCgb() const { return cgb; }

    // Those that only their own file uses are inline, so that the compiler can put them into their callers.

    // cpu.cpp
    void runCpu();
    void runInstruction();
    void callInterrupt();
    void leaveHalt();
    void enterStopMode();
    void leaveStopMode();
    u8 cycleRead(u16 address);
    void cycleWrite(u16 address, u8 value);
    u8 cycleWriteIf(u8 value);
    void cycleNoAccess() { pendingCycles += 4; }
    void cycleOamBug(u16 address);
    void flushPendingCycles();

    // timing.cpp
    void advanceCycles(u8 cycles);
    inline void runTimers(u8 cycles);
    inline void runInfrared(u32 cycles);
    u16 infraredNoise() const;
    inline void advanceTimaState();
    void increaseTima();
    void emulateTimerGlitch(u8 oldTac, u8 newTac);
    void setDivCounter(u16 value);
    void serialMasterEdge();

    // joypad.cpp
    void updateJoyp();
    void selectKeys(u8 value);
    void runJoypad(unsigned cycles);

    // memory.cpp
    enum class Bus {
        Main,  // In DMG: Cart and RAM. In CGB: Cart only
        Ram,   // In CGB only.
        Vram,
    };
    inline Bus busOf(u16 address) const;
    inline bool usedByDma(u16 address) const;
    void syncDisplayFor(u8 ioRegister);
    u8 readMemory(u16 address);
    inline u8 readMapped(u16 address);
    inline u8 readRom(u16 address) const;
    u8 readBankedRom(u16 address) const;
    u8 readVram(u16 address);
    u8 readCartridgeRam(u16 address);
    u8 readHighMemory(u16 address);
    u8 readOamArea(u16 address);
    u8 readIo(u8 ioRegister);
    void writeMemory(u16 address, u8 value);
    void writeMapped(u16 address, u8 value);
    void writeVram(u16 address, u8 value);
    void writeCartridgeRam(u16 address, u8 value);
    void writeHighMemory(u16 address, u8 value);
    void writeOamArea(u16 address, u8 value);
    void writeIo(u8 ioRegister, u8 value);
    void writeLyc(u8 value);
    void writeLcdc(u8 value);
    void writeStat(u8 value);
    void writePalette(u8 ioRegister, u8 value);
    u8 vramAt(u16 address) const { return vram[(address & 0x1FFF) + (vramBank ? 0x2000 : 0)]; }

    // oam.cpp
    u8 readOam(u8 address) const;
    void writeOam(u8 address, u8 value);
    void triggerOamBug(u16 address);
    void triggerOamBugRead(u16 address);
    void corruptBlockedRead(u16 address);
    void corruptSecondaryRead();
    void corruptTertiaryRead();
    void corruptQuaternaryRead();
    void copyOamRow(unsigned to, unsigned from);
    u16 oamWord(unsigned at) const { return objectMemory[at] | (objectMemory[at + 1] << 8); }
    void setOamWord(unsigned at, u16 value);

    // dma.cpp
    bool dmaActive() const { return dmaCurrentDest != 0xA1; }
    void startDma(u8 value);
    void runDma();
    void runHdma();
    void writeHdma(u8 ioRegister, u8 value);

    // mapper.cpp
    void configureCartridge();
    std::size_t cartridgeRamIndex(u16 address) const;
    void writeMapper(u16 address, u8 value);
    void updateBanks();

    // display.cpp
    void runDisplay(unsigned cycles, bool force);
    void syncDisplay() { runDisplay(0, true); }
    void vblank(Vblank kind);
    void lcdOff();
    void updateStat();
    void setStatMode(u8 mode) { ioRegisters[io::STAT] = (ioRegisters[io::STAT] & ~3) | mode; }
    void checkWindowLine();
    inline void advanceDisplay(unsigned cycles, bool allowBatching);
    unsigned runToWindowCheck(unsigned cycles);
    bool windowStarts();
    void unblockMemory();
    bool abortedInsidePicture() const { return positionInLine >= 156 && positionInLine < u8(-16); }
    void finishRendering();
    void enterVblank();
    void syncDma(unsigned& cycles);
    u16 mode3BatchingLength() const;
    u8 objectMatchX() const;

    // fetcher.cpp
    void addObject(unsigned index);
    u8 readOamForObjects(u8 address);
    u8 readVramForTiles(u16 address);
    void updateWxGlitch();
    u8 currentFetcherY() const { return wxTriggered ? windowY : currentLine + ioRegisters[io::SCY]; }
    void advanceFetcher(unsigned& cycles);
    inline u16 tileIndexAddress();
    u16 tileDataAddress(u8 tile, u8 attributes, u8 y) const;
    inline void fetchTileData(unsigned& cycles, bool upper);
    inline void pushFetchedTile();
    u16 objectLineAddress(u8 y, u8 tile, u8 flags) const;
    void overlayObject();
    void renderPixel();

    // line.cpp
    void renderLine();
    struct Tile {
        u8 attributes, lower, upper;
    };
    Tile tileOfLine(u8 tileX, u8 y, u16 map) const;

    // palettes.cpp
    void setGreyPalette();
    void updatePalette(bool background, u8 index);

    // apu.cpp
    void runApu(bool force);  // Without force, only while it is due.
    void runChannels(unsigned cycles);
    bool apuIsDue(unsigned cycles) const {
        return cycles + output.cyclesSinceRender >= output.maxCyclesPerSample ||
               output.sampleCycles >= CpuFrequency || apu.sweep.calculateCountdown || apu.sweep.restartHold ||
               apu.sweep.reloadTimer || apu.wave.buggedReadCountdown || (apu.wave.enable && apu.wave.pulsed);
    }
    bool renderIfDue();
    void runSweep(unsigned cycles);
    void runSquare(unsigned channel, unsigned cycles);
    void runWave(unsigned cycles);
    void runNoise(unsigned cycles);
    bool dacEnabled(unsigned channel) const;
    u8 envelopeRegister(unsigned channel) const;
    void updateSample(unsigned channel, u8 value, unsigned cyclesOffset);
    void outputSample(unsigned channel, u8 value, unsigned cyclesOffset);
    void updateSquareSample(unsigned channel, unsigned cycles);
    void updateWaveSample(unsigned cycles);
    void updateNoiseSample(unsigned cycles);
    void renderSample();
    void sweepCalculationDone(unsigned cyclesOffset);
    void triggerSweepCalculation();
    void tickEnvelope(unsigned channel);
    void tickEnvelopes();
    void tickLengths();
    void apuDivEvent();
    void apuDivSecondaryEvent();
    void delayedEnvelopeTick();
    void expire(unsigned channel);
    u8 readWaveBus() const;

    // apu_registers.cpp
    void startApu();
    u8 readApu(u8 ioRegister);
    void writeApu(u8 ioRegister, u8 value);
    void writeNr52(u8 value);
    void writeNr10(u8 value);
    void writeNr10Glitch(u8 value);
    void writeSquareEnvelope(unsigned channel, u8 value);
    void writeSquareStart(unsigned channel, u8 value);
    void startSquare(unsigned channel, u8 value, u16 oldLength);
    void startSweep(bool wasActive);
    void writeNr30(u8 value);
    void writeNr34(u8 value);
    void corruptWaveRam();
    void writeNr42(u8 value);
    void writeNr44(u8 value);
    void enableLength(unsigned channel, u8 value, u16& length, bool& enabled, u16 whole);
    void changeVolume(u8& volume, u8 value, u8 oldValue, u8& countdown, EnvelopeClock& clock);

    // noise.cpp
    void shiftLfsr(unsigned cyclesOffset, bool feedback);
    void stepLfsr(unsigned cyclesOffset);
    void clockLfsr(unsigned cyclesOffset);
    void prepareNoiseStart();
    void writeNr43(u8 value);
    void selectNoiseClock(u8 value);
    void corruptLfsr(u8 value, u8 old, bool oldNarrow);
    void corruptLfsrFalling(u8 value, u8 old);

    const bool cgb;
    Host& host;
    const std::span<u32> screen;
    bool tracing = false;

    // CPU
    Registers reg;
    bool ime = false;
    bool imeToggle = false;  // EI has a delayed effect.
    u8 interruptEnable = 0;
    bool cgbMode = false;
    bool doubleSpeed = false;
    bool halted = false;
    bool justHalted = false;
    bool haltBug = false;
    bool stopped = false;
    unsigned pendingCycles = 0;
    unsigned cyclesSinceRun = 0;  // In 8MHz units

    // Memory
    std::vector<u8> rom;
    std::vector<u8> ram;
    std::vector<u8> vram;
    std::vector<u8> cartridgeRam;
    std::array<u8, 0x900> bootRom{};
    bool bootRomFinished = false;
    std::array<u8, 0x7F> hram{};
    std::array<u8, 0x80> ioRegisters{};
    u8 ramBank = 1;
    bool vramBank = false;
    u8 dataBus = 0;  // Cart data bus (MAIN)
    u32 dataBusDecay = 0;
    bool openBus = false;
    u16 addressBus = 0;

    /// The OAM and the palettes behind it: the OAM bug reaches a row further than the OAM goes.
    static constexpr unsigned OamSize = 0xA0, PaletteSize = 0x40;
    std::array<u8, OamSize + 2 * PaletteSize> objectMemory{};
    u8* paletteData(bool background) { return &objectMemory[background ? OamSize : OamSize + PaletteSize]; }

    // Cartridge
    CartridgeType cartridge;
    Banks banks;
    bool multicart = false;  // MBC1M
    bool mbc30 = false;

    // DMA
    bool hdmaOn = false;
    bool hdmaOnHblank = false;
    bool hdmaInProgress = false;
    u8 hdmaStepsLeft = 0;
    u16 hdmaCurrentSrc = 0, hdmaCurrentDest = 0;
    u16 addrForHdmaConflict = 0;
    u8 dmaCurrentDest = 0xA1;
    u16 dmaCurrentSrc = 0;
    u16 dmaCycles = 0;
    i8 dmaCyclesModulo = 0;
    bool dmaPpuVramConflict = false;
    u16 dmaPpuVramConflictAddr = 0;
    bool allowHdmaOnWake = false;
    bool dmaRestarting = false;
    bool inDmaRead = false;

    // Timing
    i32 divCycles = 0;
    int divState = 0;
    u16 divCounter = 0;
    bool duringDivWrite = false;
    enum class Tima : u8 { Running, Reloading, Reloaded };
    Tima timaState = Tima::Running;  // After TIMA overflows, it becomes 0 for 4 cycles before actually reloading.
    bool serialMasterClock = false;
    u8 serialMask = 0x80;
    u8 serialCount = 0;
    u8 doubleSpeedAlignment = 0;
    i32 speedSwitchHaltCountdown = 0;
    u8 speedSwitchCountdown = 0;  // To compensate for the lack of pipeline emulation
    u8 speedSwitchFreeze = 0;     // Solely for realigning the PPU
    i32 infraredWarmup = 0, infraredDecay = 0;
    bool infraredInput = false;

    // Joypad
    u8 keys = 0;
    bool keysChanged = false;
    u8 joypSwitchingDelay = 0;
    u8 joypSwitchValue = 0;

    // Display
    i32 displayCycles = 0;
    LcdState displayState = LcdState::Start;
    u16 cyclesForLine = 0;
    u32 cyclesSinceVblank = 0;
    u32 frameRepeatCountdown = 0;
    bool firstFrame = true;  // After the LCD was turned on: a DMG renders a blank screen, a CGB repeats the last one.
    u16 mode3Batch = 0;
    u8 currentLine = 0;
    static constexpr u8 NoMode = 0xFF;
    u8 modeForInterrupt = 0;
    bool statInterruptLine = false;
    bool lycInterruptLine = false;
    static constexpr u16 NoLine = 0xFFFF;
    u16 lyForComparison = 0;
    bool delayedHblankInterrupt = false;
    bool oamReadBlocked = false, oamWriteBlocked = false, oamPpuBlocked = false;
    bool vramReadBlocked = false, vramWriteBlocked = false, vramPpuBlocked = false;
    bool palettesBlocked = false, palettesPpuBlocked = false;
    std::array<u32, 0x20> backgroundColors{}, objectColors{};

    // Background and window
    PixelQueue backgroundQueue, objectQueue;
    u8 positionInLine = 0;
    u8 lcdX = 0;  // The LCD can go out of sync since the push signal is skipped in some cases.
    u8 fetcherState = 0;
    u8 fetcherY = 0;
    u8 currentTile = 0;
    u8 currentTileAttributes = 0;
    std::array<u8, 2> currentTileData{};
    u16 lastTileDataAddress = 0;
    u16 lastTileIndexAddress = 0;
    bool lastTileset = false;
    bool tileSelectGlitch = false;
    u8 dataForSelectGlitch = 0;
    u8 cpuVramBus = 0;
    bool insertPixel = false;
    bool fractionalScrolling = false;
    u8 windowY = 0;
    u8 windowTileX = 0;
    bool wyTriggered = false, wxTriggered = false;
    bool windowBeingFetched = false;
    bool noWindowPixelGlitch = false;
    bool wxGlitch = false;  // CGB
    bool wxJustChanged = false;
    bool wx166Glitch = false;
    u8 wyCheckModulo = 0;
    bool wyCheckScheduled = false;
    bool wyJustChecked = false;

    // Objects
    std::array<u8, 11> visibleObjects{}, objectsX{}, objectsY{};
    u8 visibleCount = 0;
    u8 lineObjectCount = 0;
    bool priorityByIndex = false;
    u8 oamSearchIndex = 0;
    u8 accessedOamRow = 0xFF;
    u8 mode2YBus = 0;
    u8 mode2XBus = 0;  // Also takes the flags of an object: they're the same bus.
    std::array<u8, 2> objectTileData{};
    u16 objectLowLineAddress = 0;
    bool objectFetchAborted = false;
    bool duringObjectFetch = false;

    Apu apu;
    AudioOutput output;
};

}  // namespace gb
