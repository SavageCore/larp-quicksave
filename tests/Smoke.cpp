// Loads quicksave.dll, lets the worker start, stops it, and checks that it
// logged its startup and its wait for the title image. Run by CTest with the
// built DLL path.

#include <windows.h>

#include <cstdio>
#include <cstring>

int main(int argc, char** argv)
{
    if (argc < 2) {
        std::printf("usage: quicksave_smoke <quicksave.dll>\n");
        return 2;
    }
    char log_path[MAX_PATH]{};
    std::snprintf(log_path, sizeof(log_path), "%s", argv[1]);
    char* const backslash = std::strrchr(log_path, '\\');
    char* const forwardslash = std::strrchr(log_path, '/');
    char* const slash = reinterpret_cast<uintptr_t>(backslash) > reinterpret_cast<uintptr_t>(forwardslash)
                            ? backslash
                            : forwardslash;
    char* const dot = std::strrchr(slash ? slash + 1 : log_path, '.');
    if (dot)
        *dot = 0;
    const size_t used = std::strlen(log_path);
    std::snprintf(log_path + used, sizeof(log_path) - used, ".log");
    DeleteFileA(log_path);

    HMODULE module = LoadLibraryA(argv[1]);
    if (!module) {
        std::printf("load failed: %lu\n", GetLastError());
        return 1;
    }
    Sleep(1500);

    using stop_fn = int(__cdecl*)();
    const auto stop = reinterpret_cast<stop_fn>(
        reinterpret_cast<void*>(GetProcAddress(module, "quicksave_stop")));
    if (!stop) {
        std::printf("quicksave_stop is not exported\n");
        return 1;
    }
    const int can_unload = stop();
    if (can_unload)
        FreeLibrary(module);
    Sleep(100);

    FILE* log = nullptr;
    fopen_s(&log, log_path, "r");
    if (!log) {
        std::printf("no log at %s\n", log_path);
        return 1;
    }
    char text[8192]{};
    const size_t read = std::fread(text, 1, sizeof(text) - 1, log);
    text[read] = 0;
    std::fclose(log);

    const bool loaded = std::strstr(text, "standalone ") != nullptr;
    const bool waited = std::strstr(text, "waiting for the title image") != nullptr;
    std::printf("%s", text);
    std::printf("smoke: %s\n", (loaded && waited) ? "ok" : "missing expected log lines");
    return (loaded && waited) ? 0 : 1;
}
