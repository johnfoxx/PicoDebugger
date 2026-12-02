#pragma once
#include "picodbg/types.hpp"
#include <array>

namespace picodbg {
class ReferenceClock {
public:
    explicit ReferenceClock(Chip chip) : chip_(chip) { reset(); }
    void reset();
    bool handles(uint32_t address) const;
    uint32_t read(uint32_t address) const;
    void write(uint32_t address, uint32_t value);
    uint64_t advance(uint64_t microseconds);
    bool running() const;
    bool canRun() const;
    static constexpr unsigned maxCyclesPerMicrosecond = 12 * 32;

private:
    Chip chip_;
    uint32_t refCtrl_, refDiv_, refPhase_;
    uint32_t xoscCtrl_, xoscRange_, xoscStartup_, xoscDelay_, xoscCount_;
    bool xoscEnabled_, xoscDormant_, xoscBadWrite_;
    uint32_t roscCtrl_, roscDiv_, roscPhase_, roscCount_, roscRemainder_;
    std::array<uint32_t, 2> roscFreq_;
    uint32_t roscSeed_, roscEntropy_;
    bool roscDormant_, roscBadWrite_;

    bool pico2() const { return chip_ == Chip::RP2350; }
    uint32_t clocksBase() const { return pico2() ? 0x40010000u : 0x40008000u; }
    uint32_t xoscBase() const { return pico2() ? 0x40048000u : 0x40024000u; }
    uint32_t roscBase() const { return pico2() ? 0x400e8000u : 0x40060000u; }
    unsigned roscResetDiv() const { return pico2() ? 32u : 16u; }
    unsigned roscMaxDiv() const { return pico2() ? 128u : 32u; }
    uint32_t roscDivKey() const { return pico2() ? 0xaa00u : 0xaa0u; }
    bool crystalSelected() const { return (refCtrl_ & 3u) == 2u; }
    bool roscEnabled() const;
    bool roscRunning() const;
    bool xoscRunning() const;
    void startCrystal();
};
}
