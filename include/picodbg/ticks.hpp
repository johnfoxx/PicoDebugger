#pragma once
#include <cstdint>

namespace picodbg {
// Programmable divider for RP2350 TICKS and the RP2040 watchdog tick.
class TickGenerator {
public:
    static constexpr uint32_t base = 0x40108000u;
    static constexpr unsigned stride = 12, channelCount = 6;
    uint32_t control(bool clockRunning = true) const { return (enabled_ ? 1u : 0u) | (running() && clockRunning ? 2u : 0u); }
    uint32_t cycles() const { return cycles_; }
    uint32_t count() const { return remaining_; }
    bool running() const { return enabled_ && cycles_ != 0; }

    void setControl(uint32_t value) {
        const bool wasRunning = running();
        enabled_ = (value & 1u) != 0;
        if (!running()) remaining_ = 0;
        else if (!wasRunning) remaining_ = cycles_;
    }
    void setCycles(uint32_t value) {
        const bool wasRunning = running();
        cycles_ = value & 0x1ffu;
        if (!running()) remaining_ = 0;
        else if (!wasRunning) remaining_ = cycles_;
    }
    uint64_t advance(uint64_t referenceCycles) {
        if (!running()) return 0;
        if (referenceCycles < remaining_) {
            remaining_ -= static_cast<uint32_t>(referenceCycles);
            return 0;
        }
        referenceCycles -= remaining_;
        remaining_ = cycles_ - static_cast<uint32_t>(referenceCycles % cycles_);
        return 1 + referenceCycles / cycles_;
    }

private:
    uint32_t cycles_ = 0, remaining_ = 0;
    bool enabled_ = false;
};
}
