#pragma once

#include <Windows.h>
#include <cstdarg>
#include <cstdio>
#include <mutex>
#include <string>

namespace NihonConsole {

class Logger {
public:
    static void Init(HMODULE selfModule, bool enableConsole = true, bool enableLogFile = true) {
        std::lock_guard<std::mutex> lock(Mutex());
        if (enableConsole && !ConsoleAllocated()) {
            if (AllocConsole()) {
                ConsoleAllocated() = true;
                SetConsoleTitleW(L"NihonClient");
            }
            FILE* dummy = nullptr;
            freopen_s(&dummy, "CONOUT$", "w", stdout);
            freopen_s(&dummy, "CONOUT$", "w", stderr);
            freopen_s(&dummy, "CONIN$", "r", stdin);
        }
        if (!enableLogFile || File()) {
            return;
        }
        wchar_t path[MAX_PATH] = {};
        if (GetModuleFileNameW(selfModule, path, MAX_PATH) > 0) {
            std::wstring full(path);
            size_t slash = full.find_last_of(L"\\/");
            if (slash != std::wstring::npos) {
                full.resize(slash + 1);
            }
            full += L"NihonClient.log";
            File() = _wfopen(full.c_str(), L"w");
        }
    }

    static void Shutdown() {
        std::lock_guard<std::mutex> lock(Mutex());
        if (File()) {
            fclose(File());
            File() = nullptr;
        }
        if (ConsoleAllocated()) {
            FreeConsole();
            ConsoleAllocated() = false;
        }
    }

    static void Info(const char* fmt, ...) {
        va_list args;
        va_start(args, fmt);
        Write("info", "client", fmt, args);
        va_end(args);
    }

    static void Warn(const char* fmt, ...) {
        va_list args;
        va_start(args, fmt);
        Write("warn", "client", fmt, args);
        va_end(args);
    }

    static void Error(const char* fmt, ...) {
        va_list args;
        va_start(args, fmt);
        Write("error", "client", fmt, args);
        va_end(args);
    }

    static void SubInfo(const char* subsystem, const char* fmt, ...) {
        va_list args;
        va_start(args, fmt);
        Write("info", subsystem ? subsystem : "client", fmt, args);
        va_end(args);
    }

private:
    static std::mutex& Mutex() {
        static std::mutex m;
        return m;
    }

    static FILE*& File() {
        static FILE* f = nullptr;
        return f;
    }

    static bool& ConsoleAllocated() {
        static bool allocated = false;
        return allocated;
    }

    static void Write(const char* level, const char* subsystem, const char* fmt, va_list args) {
        char msg[1024];
        vsnprintf(msg, sizeof(msg), fmt, args);

        SYSTEMTIME st{};
        GetLocalTime(&st);

        char line[1200];
        snprintf(line, sizeof(line), "%02u:%02u:%02u %s %s %s\n",
                 st.wHour, st.wMinute, st.wSecond, level, subsystem, msg);

        if (IsDebuggerPresent()) {
            OutputDebugStringA(line);
        }

        std::lock_guard<std::mutex> lock(Mutex());
        if (stdout) {
            fputs(line, stdout);
            fflush(stdout);
        }
        if (File()) {
            fputs(line, File());
            fflush(File());
        }
    }
};

}
