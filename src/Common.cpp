// Quicksave - shared helpers: logging, toasts, guarded title-memory access
// and the gameplay check.
//
// SPDX-License-Identifier: GPL-3.0-or-later

#include "Common.hpp"

#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <share.h>
#include <string>

#include "NativeToast.hpp"

namespace quicksave {

std::atomic<uint64_t> g_game_base{0};
std::atomic<DWORD> g_last_poke{0};
Config g_config;

namespace {

// The folder the plugin was loaded from.
std::wstring module_dir()
{
    HMODULE self = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                                GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            reinterpret_cast<LPCWSTR>(&module_dir), &self))
        return {};
    wchar_t path[MAX_PATH]{};
    if (!GetModuleFileNameW(self, path, MAX_PATH))
        return {};
    std::wstring dir(path);
    const size_t slash = dir.find_last_of(L"\\/");
    if (slash == std::wstring::npos)
        return {};
    dir.resize(slash + 1);
    return dir;
}

std::mutex g_log_mutex;
FILE* g_log_file = nullptr;
bool g_log_opened = false;

void log_line(const char* line)
{
    std::lock_guard<std::mutex> lock(g_log_mutex);
    if (!g_log_opened) {
        g_log_opened = true;
        const std::wstring path = module_dir() + L"quicksave.log";
        g_log_file = _wfsopen(path.c_str(), L"a", _SH_DENYNO);
    }
    if (g_log_file) {
        fputs(line, g_log_file);
        fflush(g_log_file);
    }
    OutputDebugStringA(line);
}

char* trim(char* text)
{
    while (*text == ' ' || *text == '\t' || *text == '\r' || *text == '\n')
        ++text;
    char* end = text + strlen(text);
    while (end > text && (end[-1] == ' ' || end[-1] == '\t' || end[-1] == '\r' || end[-1] == '\n'))
        --end;
    *end = 0;
    return text;
}

// "F5" (F1..F24) or a number such as 0x74, or 0 when unreadable.
int parse_key(const char* value)
{
    if ((value[0] == 'F' || value[0] == 'f') && value[1]) {
        char* end = nullptr;
        const long n = strtol(value + 1, &end, 10);
        if (end && *end == 0 && n >= 1 && n <= 24)
            return VK_F1 + static_cast<int>(n) - 1;
        return 0;
    }
    char* end = nullptr;
    const unsigned long n = strtoul(value, &end, 0);
    if (end && *end == 0 && n > 0 && n < 256)
        return static_cast<int>(n);
    return 0;
}

DWORD parse_ms(const char* value, DWORD fallback)
{
    char* end = nullptr;
    const unsigned long n = strtoul(value, &end, 0);
    if (end && *end == 0 && n > 0)
        return static_cast<DWORD>(n);
    return fallback;
}

} // namespace

void log_info(const char* text)
{
    SYSTEMTIME now{};
    GetLocalTime(&now);
    char line[320];
    snprintf(line, sizeof(line), "[%02u:%02u:%02u] quicksave: %s\n", now.wHour, now.wMinute,
             now.wSecond, text);
    log_line(line);
}

// Toast through the title's own HUD message path; always log.
void toast(const char* text)
{
    log_info(text);
    native_toast::show(text);
}

void close_log()
{
    std::lock_guard<std::mutex> lock(g_log_mutex);
    if (g_log_file) {
        fclose(g_log_file);
        g_log_file = nullptr;
    }
}

// VirtualQuery-guarded readability probe. writable additionally requires a
// writable mapping (used before the writes this plugin performs).
bool readable64(uint64_t at, SIZE_T len, bool writable)
{
    uint8_t* p = reinterpret_cast<uint8_t*>(at);
    while (len > 0) {
        MEMORY_BASIC_INFORMATION mbi{};
        if (VirtualQuery(p, &mbi, sizeof(mbi)) == 0)
            return false;
        if ((mbi.State != MEM_COMMIT) || (mbi.Protect & (PAGE_GUARD | PAGE_NOACCESS)))
            return false;
        if (writable && !(mbi.Protect & (PAGE_READWRITE | PAGE_WRITECOPY | PAGE_EXECUTE_READWRITE |
                                        PAGE_EXECUTE_WRITECOPY)))
            return false;
        uint64_t end = reinterpret_cast<uint64_t>(mbi.BaseAddress) + mbi.RegionSize;
        uint64_t cover = end - reinterpret_cast<uint64_t>(p);
        if (cover > len)
            cover = len;
        if (cover == 0)
            return false;
        p += cover;
        len -= static_cast<SIZE_T>(cover);
    }
    return true;
}

uint8_t read_u8(uint64_t at) { return *reinterpret_cast<volatile uint8_t*>(at); }
uint32_t read_u32(uint64_t at) { return *reinterpret_cast<volatile uint32_t*>(at); }
uint64_t read_u64(uint64_t at) { return *reinterpret_cast<volatile uint64_t*>(at); }

// True while the player is in gameplay (no frontend, pause, map, or missing
// local player). Same four flags the layer checks before quicksaving.
bool in_play(uint64_t base)
{
    if (read_u8(base + kUiFrontendActiveRva) != 0)
        return false;
    if (read_u8(base + kUserPauseRva) != 0)
        return false;
    if (read_u8(base + kMenuPauseRva) != 0)
        return false;
    if (read_u8(base + kSysPauseRva) != 0)
        return false;
    return read_u64(base + kLocalPlayerRva) != 0;
}

void load_config()
{
    const std::wstring path = module_dir() + L"quicksave.ini";
    FILE* file = _wfopen(path.c_str(), L"r");
    if (!file) {
        log_info("config: defaults (no quicksave.ini)");
        return;
    }
    char line[256];
    while (fgets(line, sizeof(line), file)) {
        if (char* semi = strchr(line, ';'))
            *semi = 0;
        if (char* hash = strchr(line, '#'))
            *hash = 0;
        char* eq = strchr(line, '=');
        if (!eq)
            continue;
        *eq = 0;
        char* key = trim(line);
        char* value = trim(eq + 1);
        if (*key == '[' || !*key || !*value)
            continue;
        for (char* p = key; *p; ++p)
            *p = static_cast<char>(tolower(static_cast<unsigned char>(*p)));
        if (strcmp(key, "save") == 0) {
            if (const int vk = parse_key(value))
                g_config.save_vk = vk;
            else
                log_info("config: bad save key, keeping the default");
        } else if (strcmp(key, "load") == 0) {
            if (const int vk = parse_key(value))
                g_config.load_vk = vk;
            else
                log_info("config: bad load key, keeping the default");
        } else if (strcmp(key, "quiet_ms") == 0) {
            g_config.quiet_ms = parse_ms(value, g_config.quiet_ms);
        } else if (strcmp(key, "confirm_timeout_ms") == 0) {
            g_config.confirm_timeout_ms = parse_ms(value, g_config.confirm_timeout_ms);
        }
    }
    fclose(file);
    char buf[160];
    snprintf(buf, sizeof(buf), "config: save=0x%X load=0x%X quiet=%lu ms timeout=%lu ms",
             g_config.save_vk, g_config.load_vk, static_cast<unsigned long>(g_config.quiet_ms),
             static_cast<unsigned long>(g_config.confirm_timeout_ms));
    log_info(buf);
}

} // namespace quicksave
