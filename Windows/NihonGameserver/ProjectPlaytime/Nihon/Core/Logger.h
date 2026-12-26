#pragma once

#include <Windows.h>
#include <cstdarg>
#include <cstdio>
#include <mutex>
#include <string>
#include <vector>

namespace NihonGS {

class Logger {
public:
    static void Init(HMODULE selfModule, bool enableLogFile = true) {
        std::lock_guard<std::mutex> lock(Mutex());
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
            full += L"NihonPlaytimeGS.log";
            File() = _wfopen(full.c_str(), L"w");
        }
    }

    static void Shutdown() {
        std::lock_guard<std::mutex> lock(Mutex());
        if (File()) {
            fclose(File());
            File() = nullptr;
        }
    }

    static void Info(const char* fmt, ...) {
        va_list args;
        va_start(args, fmt);
        Write("info", "gameserver", fmt, args);
        va_end(args);
    }

    static void Warn(const char* fmt, ...) {
        va_list args;
        va_start(args, fmt);
        Write("warn", "gameserver", fmt, args);
        va_end(args);
    }

    static void Error(const char* fmt, ...) {
        va_list args;
        va_start(args, fmt);
        Write("error", "gameserver", fmt, args);
        va_end(args);
    }

    static std::vector<std::string> GetLines() {
        std::lock_guard<std::mutex> lock(Mutex());
        return Lines();
    }

    static void ClearLines() {
        std::lock_guard<std::mutex> lock(Mutex());
        Lines().clear();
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

    static std::vector<std::string>& Lines() {
        static std::vector<std::string> l;
        return l;
    }

    static void Write(const char* level, const char* subsystem, const char* fmt, va_list args) {
        char msg[1024];
        vsnprintf(msg, sizeof(msg), fmt, args);

        SYSTEMTIME st{};
        GetLocalTime(&st);

        char line[1200];
        snprintf(line, sizeof(line), "%02u:%02u:%02u %s %s %s",
                 st.wHour, st.wMinute, st.wSecond, level, subsystem, msg);

        if (IsDebuggerPresent()) {
            OutputDebugStringA(line);
            OutputDebugStringA("\n");
        }

        std::lock_guard<std::mutex> lock(Mutex());
        auto& lines = Lines();
        lines.emplace_back(line);
        if (lines.size() > 400) {
            lines.erase(lines.begin());
        }
        if (stdout) {
            fputs(line, stdout);
            fputc('\n', stdout);
            fflush(stdout);
        }
        if (File()) {
            fputs(line, File());
            fputc('\n', File());
            fflush(File());
        }
    }
};

} // namespace NihonGS
