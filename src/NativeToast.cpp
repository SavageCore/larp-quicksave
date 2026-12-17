// Quicksave - toast through the title's own HUD message path.
//
// The sequence for a type-11 (toast) message: take the scripts' UI lock, get
// the HUD message manager, allocate and construct the record, fill its header
// and text, post it, unlock.
//
// SPDX-License-Identifier: GPL-3.0-or-later

#include "NativeToast.hpp"

#include "Common.hpp"

#include <cstdio>
#include <cstring>

namespace quicksave::native_toast {
namespace {

using lock_fn = void (*)(void*);
using manager_fn = void* (*)();
using alloc_fn = void* (*)(uint64_t);
using set_string_fn = void (*)(void*, const char*);
using post_fn = uint32_t (*)(void*, uint32_t, void*);
using ctor_fn = void (*)(void*);

constexpr uint32_t kToastType = 11;
constexpr uint64_t kRecordSize = 0x68;
constexpr size_t kCategory = 0x34;
constexpr size_t kButtons = 0x38;
constexpr size_t kSoundA = 0x3C;
constexpr size_t kSoundB = 0x40;
constexpr size_t kType = 0x48;
constexpr size_t kSeconds = 0x4C;
constexpr size_t kText = 0x60;
constexpr float kToastSeconds = 5.0f;

void put32(uint8_t* at, uint32_t value) { std::memcpy(at, &value, sizeof(value)); }
void put_float(uint8_t* at, float value) { std::memcpy(at, &value, sizeof(value)); }

bool g_failure_logged = false;

} // namespace

bool show(const char* text)
{
    const uint64_t base = g_game_base.load(std::memory_order_acquire);
    if (base == 0 || text == nullptr || text[0] == 0)
        return false;
    // The HUD takes at most 255 bytes of text.
    char clipped[256];
    std::snprintf(clipped, sizeof(clipped), "%s", text);

    bool locked = false;
    bool shown = false;
    __try {
        const auto lock = reinterpret_cast<lock_fn>(base + kLockAcquireRva);
        const auto unlock = reinterpret_cast<lock_fn>(base + kLockReleaseRva);
        void* const lock_object = reinterpret_cast<void*>(base + kScriptUiLockRva);
        lock(lock_object);
        locked = true;
        void* const manager = reinterpret_cast<manager_fn>(base + kHudManagerRva)();
        if (manager != nullptr) {
            auto* const record =
                static_cast<uint8_t*>(reinterpret_cast<alloc_fn>(base + kHudAllocateRva)(kRecordSize));
            if (record != nullptr) {
                reinterpret_cast<ctor_fn>(base + kHudCtorToastRva)(record);
                put32(record + kCategory, 0);
                put32(record + kButtons, 0);
                put32(record + kSoundA, 0);
                put32(record + kSoundB, 0);
                put32(record + kType, kToastType);
                put_float(record + kSeconds, kToastSeconds);
                reinterpret_cast<set_string_fn>(base + kHudSetStringRva)(record + kText, clipped);
                shown = reinterpret_cast<post_fn>(base + kHudPostRva)(manager, kToastType, record) != 0;
            }
        }
        unlock(lock_object);
        locked = false;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        shown = false;
    }
    if (locked)
        reinterpret_cast<lock_fn>(base + kLockReleaseRva)(
            reinterpret_cast<void*>(base + kScriptUiLockRva));
    if (!shown && !g_failure_logged) {
        g_failure_logged = true;
        log_info("toast: title HUD path failed");
    }
    return shown;
}

} // namespace quicksave::native_toast
