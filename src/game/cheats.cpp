// BMX XXX cheats.
//
// Speed switches scale the frame step handed to the guest at 0x27386C. The game cheats are not
// guessed: the title's own cheat table at 0x215510 holds 54 entries {code string, action mask/index},
// and its handler at 0x8E934 applies them like this (verified against the recompiled guest code):
//
//   mask 0x01  OR 1 into byte [0x2921B7 + rec*0x1FF4 + sub*0x206], 17 records x 12 subs
//   mask 0x02  OR 1 into dword [0x2B3960 + i*4], 20 entries
//   mask 0x04  AND 0xFE into byte [0x291A24 + rec*0x1FF4], 17 records
//   mask 0x08  MOV 5 into byte [0x291A67 + rec*0x1FF4], 17 records
//   mask 0x10  OR (1 << index) into the 16-bit words at 0x291A00 and 0x291A02
//
// "XXX RATED CHEAT" is mask 0x0F with index 0xFF (all records). This module writes exactly those
// fields, nothing else, and only while the matching panel switch is on.
#include "common/cheats.h"

#include <cstdint>

#include "app/app.h"
#include "core/log.h"
#include "kernel/kernel.h"

namespace cheats {

namespace {

constexpr uint64_t Bit(int bit) { return 1ull << uint32_t(bit); }

constexpr uint64_t kSpeedBits = 7ull;  // bits 0,1,2
constexpr uint64_t kUnlockBit = Bit(3);
constexpr uint64_t kGameCheatBits = 0xFF0ull;  // bits 4-11, one per 0x10-mask code index 0-7

uint64_t& Mask() { return app::Get().cheat_mask; }

// Guest layout of the fields the title's cheat handler writes.
constexpr uint32_t kRiderBase = 0x2921B7u;
constexpr uint32_t kRecordStride = 0x1FF4u;
constexpr uint32_t kRecordCount = 17;
constexpr uint32_t kSubStride = 0x206u;
constexpr uint32_t kSubCount = 12;

constexpr uint32_t kLevelBase = 0x2B3960u;
constexpr uint32_t kLevelCount = 20;

constexpr uint32_t kClearBase = 0x291A24u;
constexpr uint32_t kFeatureBase = 0x291A67u;

constexpr uint32_t kGameFlag0 = 0x291A00u;
constexpr uint32_t kGameFlag1 = 0x291A02u;

uint16_t Load16(uint8_t* base, uint32_t va) {
    return uint16_t(base[va]) | uint16_t(uint16_t(base[va + 1]) << 8);
}

void Store16(uint8_t* base, uint32_t va, uint16_t v) {
    base[va] = uint8_t(v);
    base[va + 1] = uint8_t(v >> 8);
}

uint32_t Load32(uint8_t* base, uint32_t va) {
    return uint32_t(base[va]) | (uint32_t(base[va + 1]) << 8) |
           (uint32_t(base[va + 2]) << 16) | (uint32_t(base[va + 3]) << 24);
}

void Store32(uint8_t* base, uint32_t va, uint32_t v) {
    base[va] = uint8_t(v);
    base[va + 1] = uint8_t(v >> 8);
    base[va + 2] = uint8_t(v >> 16);
    base[va + 3] = uint8_t(v >> 24);
}

void ApplyUnlockAll(uint8_t* base) {
    for (uint32_t rec = 0; rec < kRecordCount; ++rec) {
        uint8_t* p = base + kRiderBase + rec * kRecordStride;
        for (uint32_t sub = 0; sub < kSubCount; ++sub) p[sub * kSubStride] |= 1u;
        base[kClearBase + rec * kRecordStride] &= 0xFEu;
        base[kFeatureBase + rec * kRecordStride] = 5u;
    }
    for (uint32_t i = 0; i < kLevelCount; ++i) {
        uint32_t va = kLevelBase + i * 4u;
        Store32(base, va, Load32(base, va) | 1u);
    }
}

}  // namespace

float SpeedMultiplier() {
    const uint64_t mask = Mask() & kSpeedBits;
    if (mask & Bit(kFreeze)) return 0.0f;
    if (mask & Bit(kDoubleSpeed)) return 2.0f;
    if (mask & Bit(kHalfSpeed)) return 0.5f;
    return 1.0f;
}

bool On(Code c) {
    if (c == kNormal) return (Mask() & kSpeedBits) == 0;
    if (c < kHalfSpeed || c > kFreeze) return false;
    return (Mask() & Bit(c)) != 0;
}

void Set(Code c) {
    uint64_t speed = 0;
    if (c >= kHalfSpeed && c <= kFreeze) speed = Bit(c);
    Mask() = (Mask() & ~kSpeedBits) | speed;
}

bool UnlockAllOn() { return (Mask() & kUnlockBit) != 0; }
bool GameCheatOn(GameCheat c) {
    return c >= 0 && c <= 7 && (Mask() & kGameCheatBits & Bit(4 + c)) != 0;
}

bool ToggleUnlockAll() {
    Mask() ^= kUnlockBit;
    const bool on = UnlockAllOn();
    LOGI("cheats: unlock everything %s", on ? "on" : "off");
    return on;
}

bool ToggleGameCheat(GameCheat c) {
    if (c < 0 || c > 7) return false;
    Mask() ^= Bit(4 + c);
    const bool on = GameCheatOn(c);
    LOGI("cheats: game cheat index %d %s", int(c), on ? "on" : "off");
    return on;
}

bool ApplyGuest() {
    const uint64_t mask = Mask();
    if (!(mask & (kUnlockBit | kGameCheatBits))) return false;
    uint8_t* base = kernel::g_base;
    if (!base) return false;  // before boot; the next frame will do it

    if (mask & kUnlockBit) ApplyUnlockAll(base);

    const uint64_t flags = mask & kGameCheatBits;
    if (flags) {
        uint16_t a = Load16(base, kGameFlag0);
        uint16_t b = Load16(base, kGameFlag1);
        for (int c = 0; c <= 7; ++c) {
            if (flags & Bit(4 + c)) {
                const uint16_t bit = uint16_t(1u << c);
                a |= bit;
                b |= bit;
            }
        }
        Store16(base, kGameFlag0, a);
        Store16(base, kGameFlag1, b);
    }
    return true;
}

void Pad(int, input::Pad&) {}

}  // namespace cheats
