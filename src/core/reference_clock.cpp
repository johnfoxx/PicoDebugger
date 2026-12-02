#include "picodbg/reference_clock.hpp"
#include "atomic_alias.hpp"
#include <algorithm>

namespace picodbg {
namespace {
constexpr uint32_t enable = 0xfabu, disable = 0xd1eu;
constexpr uint32_t dormant = 0x636f6d61u, wake = 0x77616b65u;
constexpr uint32_t stable = 1u << 31, badWrite = 1u << 24, enabled = 1u << 12;
constexpr unsigned crystalCyclesPerMicrosecond = 12;

bool within(uint32_t address, uint32_t base) { return address >= base && address - base < 0x4000u; }

void countDown(uint32_t& count, uint64_t cycles) {
    count -= static_cast<uint32_t>(std::min<uint64_t>(count, cycles));
}

uint64_t divide(uint64_t cycles, unsigned divisor, uint32_t& remainder) {
    remainder += static_cast<uint32_t>(cycles % divisor);
    const auto output = cycles / divisor + remainder / divisor;
    remainder %= divisor;
    return output;
}
}

void ReferenceClock::reset() {
    refCtrl_ = refPhase_ = 0;
    refDiv_ = 1;
    xoscCtrl_ = xoscRange_ = xoscDelay_ = xoscCount_ = 0;
    xoscStartup_ = 0xc4;
    xoscEnabled_ = xoscDormant_ = xoscBadWrite_ = false;
    roscCtrl_ = 0xaa0;
    roscDiv_ = roscResetDiv();
    roscPhase_ = 8;
    roscCount_ = roscRemainder_ = roscEntropy_ = 0;
    roscFreq_ = {{pico2() ? 0x88u : 0u, 0u}};
    roscSeed_ = 0x3f04b16du;
    roscDormant_ = roscBadWrite_ = false;
}

bool ReferenceClock::roscEnabled() const { return (roscCtrl_ >> 12) != disable; }
bool ReferenceClock::roscRunning() const { return roscEnabled() && !roscDormant_; }
bool ReferenceClock::xoscRunning() const { return xoscEnabled_ && !xoscDormant_; }
bool ReferenceClock::canRun() const { return crystalSelected() ? xoscRunning() : roscRunning() && (roscPhase_ & 8u); }
bool ReferenceClock::running() const { return canRun() && (!crystalSelected() || !xoscDelay_); }

bool ReferenceClock::handles(uint32_t address) const {
    return within(address, clocksBase()) || within(address, xoscBase()) || within(address, roscBase());
}

uint32_t ReferenceClock::read(uint32_t address) const {
    const auto reg = address & 0xfffu;
    if (within(address, clocksBase())) {
        switch (reg) {
        case 0x30: return refCtrl_;
        case 0x34: return refDiv_ << (pico2() ? 16 : 8);
        case 0x38: return running() ? 1u << (refCtrl_ & 3u) : 0;
        }
    } else if (within(address, xoscBase())) {
        switch (reg) {
        case 0x00: return xoscCtrl_;
        case 0x04: return (xoscRunning() && !xoscDelay_ ? stable : 0u) |
                          (xoscEnabled_ ? enabled : 0u) | (xoscBadWrite_ ? badWrite : 0u) | xoscRange_;
        case 0x08: return xoscDormant_ ? dormant : wake;
        case 0x0c: return xoscStartup_;
        }
        if (reg == (pico2() ? 0x10u : 0x1cu)) return pico2() ? uint32_t(xoscCount_ != 0) : xoscCount_;
    } else if (within(address, roscBase())) {
        if (reg == 0x00) return roscCtrl_;
        if (reg == 0x04 || reg == 0x08) return roscFreq_[reg / 4u - 1u];
        if (pico2() && reg == 0x0c) return roscSeed_;
        switch (reg - (pico2() ? 0x04u : 0u)) {
        case 0x0c: return roscDormant_ ? dormant : wake;
        case 0x10: return roscDivKey() + (roscDiv_ % roscMaxDiv());
        case 0x14: return roscPhase_;
        case 0x18: return (roscRunning() ? (stable | (1u << 16)) : 0u) |
                          (roscEnabled() ? enabled : 0u) | (roscBadWrite_ ? badWrite : 0u);
        case 0x1c: {
            // Deterministic virtual noise. Reading it does not change the clock state.
            uint32_t sample = roscEntropy_ + roscSeed_;
            sample = (sample ^ (sample >> 16)) * 0x45d9f3bu;
            return (sample ^ (sample >> 16)) & 1u;
        }
        case 0x20: return roscCount_;
        }
    }
    throw Error(ErrorKind::Unsupported, "Registre d’horloge non émulé", address);
}

void ReferenceClock::startCrystal() {
    xoscDelay_ = (xoscStartup_ & 0x3fffu) * (xoscStartup_ & (1u << 20) ? 1024u : 256u);
}

void ReferenceClock::write(uint32_t address, uint32_t value) {
    const auto offset = address & 0x3fffu;
    const auto reg = offset & 0xfffu;
    const bool crystal = within(address, xoscBase());
    const bool ring = within(address, roscBase());
    const auto ringRegister = reg - (pico2() ? 0x04u : 0u);
    if ((crystal && reg == 0x04) || (ring && ringRegister == 0x18)) {
        if (offset != reg) throw Error(ErrorKind::Unsupported, "Utiliser l’adresse de base de STATUS", address);
        if (value & badWrite) (crystal ? xoscBadWrite_ : roscBadWrite_) = false;
        return;
    }
    if (offset != reg) {
        // RP2350 XOSC.COUNT reads as a busy flag, not as its write value.
        const auto old = crystal && pico2() && reg == 0x10 ? xoscCount_ : read(address);
        value = atomic(old, value, offset);
    }
    if (within(address, clocksBase())) {
        if (reg == 0x30) {
            const auto source = value & 3u;
            if (source != 0 && source != 2) throw Error(ErrorKind::Unsupported, "Source de clk_ref non émulée", address);
            if ((refCtrl_ & 3u) != source) refPhase_ = 0;
            refCtrl_ = value & 0x63u;
            return;
        }
        if (reg == 0x34) {
            refDiv_ = pico2() ? (value >> 16) & 0xffu : (value >> 8) & 3u;
            refPhase_ = 0;
            return;
        }
    } else if (crystal) {
        if (reg == (pico2() ? 0x10u : 0x1cu)) {
            xoscCount_ = value & (pico2() ? 0xffffu : 0xffu);
            if (pico2() && xoscCount_) xoscCount_ = std::max(4u, xoscCount_);
            return;
        }
        switch (reg) {
        case 0x00: {
            const bool wasRunning = xoscRunning();
            const auto key = (value >> 12) & 0xfffu;
            const auto range = value & 0xfffu;
            if (key == enable || key == disable) xoscEnabled_ = key == enable;
            else if (key || (xoscCtrl_ >> 12)) {
                xoscBadWrite_ = true;
                if (!pico2()) xoscEnabled_ = true;
            }
            if (range >= 0xaa0u && range <= (pico2() ? 0xaa3u : 0xaa0u)) xoscRange_ = range - 0xaa0u;
            else xoscBadWrite_ = true;
            xoscCtrl_ = value & 0xffffffu;
            if (xoscRunning() && !wasRunning) startCrystal();
            return;
        }
        case 0x08: {
            const bool wasDormant = xoscDormant_;
            xoscDormant_ = value == dormant;
            if (!xoscDormant_ && value != wake) xoscBadWrite_ = true;
            if (wasDormant && xoscRunning()) startCrystal();
            return;
        }
        case 0x0c: xoscStartup_ = value & 0x00103fffu; return;
        }
    } else if (ring) {
        if (reg == 0x00) {
            const auto key = (value >> 12) & 0xfffu;
            const auto range = value & 0xfffu;
            if ((key != enable && key != disable) || (range != 0xaa0u && (range < 0xfa4u || range > 0xfa7u)))
                roscBadWrite_ = true;
            roscCtrl_ = value & 0xffffffu;
            return;
        }
        if (reg == 0x04 || reg == 0x08) {
            const auto mask = pico2() && reg == 0x04 ? 0x77ffu : 0x7777u;
            const bool valid = (value >> 16) == 0x9696u;
            roscFreq_[reg / 4u - 1u] = valid ? value & mask : 0u;
            roscBadWrite_ |= !valid;
            return;
        }
        if (pico2() && reg == 0x0c) { roscSeed_ = value; roscEntropy_ = 0; return; }
        switch (ringRegister) {
        case 0x0c:
            roscDormant_ = value == dormant;
            roscBadWrite_ |= !roscDormant_ && value != wake;
            return;
        case 0x10: {
            const auto key = roscDivKey();
            const auto setting = value & (pico2() ? 0xffffu : 0xfffu);
            const bool valid = setting >= key && setting < key + roscMaxDiv();
            roscBadWrite_ |= !valid;
            roscDiv_ = valid ? setting - key : roscMaxDiv() - unsigned(!pico2());
            if (!roscDiv_) roscDiv_ = roscMaxDiv();
            roscRemainder_ = 0;
            return;
        }
        case 0x14:
            if (((value >> 4) & 0xffu) == 0xaau) roscPhase_ = value & 0xfu;
            else roscBadWrite_ = true;
            return;
        case 0x20: roscCount_ = value & (pico2() ? 0xffffu : 0xffu); return;
        }
    }
    throw Error(ErrorKind::Unsupported, "Écriture de registre d’horloge non émulée", address);
}

uint64_t ReferenceClock::advance(uint64_t microseconds) {
    const auto cycles = microseconds * crystalCyclesPerMicrosecond;
    uint64_t crystalCycles = 0, ringCycles = 0;
    if (xoscRunning()) {
        crystalCycles = cycles - std::min<uint64_t>(cycles, xoscDelay_);
        countDown(xoscDelay_, cycles);
        countDown(xoscCount_, crystalCycles);
    }
    if (roscRunning()) {
        ringCycles = divide(cycles * roscResetDiv(), roscDiv_, roscRemainder_);
        countDown(roscCount_, ringCycles);
        roscEntropy_ += static_cast<uint32_t>(ringCycles);
    }
    const auto sourceCycles = crystalSelected() ? crystalCycles : (roscPhase_ & 8u ? ringCycles : 0u);
    const auto divisor = refDiv_ ? refDiv_ : (pico2() ? 256u : 65536u);
    return divide(sourceCycles, divisor, refPhase_);
}
}
