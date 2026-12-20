#pragma once
#include <windows.h>
#include <cstdio>
#include <cstdarg>
#include <cwchar>

namespace Nihon
{
    namespace Logger
    {
        inline bool ConsoleEnabled = false;

        // Optional log file, opened once by OpenFile(). Writes are plain WriteFile calls on an append handle,
        // so logging from game threads never touches a CRT lock or the heap for the file part.
        inline HANDLE FileHandle = INVALID_HANDLE_VALUE;

        inline bool Enabled()
        {
            return ConsoleEnabled || FileHandle != INVALID_HANDLE_VALUE || IsDebuggerPresent();
        }

        inline void OpenFile(const wchar_t* path)
        {
            if (FileHandle != INVALID_HANDLE_VALUE || !path || !*path)
                return;

            FileHandle = CreateFileW(path, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS,
                                     FILE_ATTRIBUTE_NORMAL, nullptr);
        }

        inline void WriteToFile(const char* text, size_t length)
        {
            if (FileHandle == INVALID_HANDLE_VALUE || !length)
                return;

            DWORD written = 0;
            WriteFile(FileHandle, text, (DWORD)length, &written, nullptr);
        }

        inline void Write(const char* level, const char* subsystem, const char* fmt, va_list args)
        {
            SYSTEMTIME t;
            GetLocalTime(&t);

            char message[1024];
            vsnprintf(message, sizeof(message), fmt, args);

            char line[1200];
            int lineLength = snprintf(line, sizeof(line), "%02u:%02u:%02u %s %s %s\n",
                                      t.wHour, t.wMinute, t.wSecond, level, subsystem, message);
            if (lineLength < 0)
                return;
            if ((size_t)lineLength >= sizeof(line))
                lineLength = (int)sizeof(line) - 1;

            WriteToFile(line, (size_t)lineLength);

            wchar_t wline[1200];
            MultiByteToWideChar(CP_UTF8, 0, line, -1, wline, 1200);
            if (IsDebuggerPresent())
                OutputDebugStringW(wline);

            if (ConsoleEnabled)
                fputs(line, stdout);
        }

        inline void Info(const char* subsystem, const char* fmt, ...)
        {
            va_list args;
            va_start(args, fmt);
            Write("info", subsystem, fmt, args);
            va_end(args);
        }

        inline void Warn(const char* subsystem, const char* fmt, ...)
        {
            va_list args;
            va_start(args, fmt);
            Write("warn", subsystem, fmt, args);
            va_end(args);
        }

        inline void Error(const char* subsystem, const char* fmt, ...)
        {
            va_list args;
            va_start(args, fmt);
            Write("error", subsystem, fmt, args);
            va_end(args);
        }

        inline void UrlFound(const wchar_t* subsystem, const wchar_t* url, bool redirected, const wchar_t* target)
        {
            if (!Enabled())
                return;

            SYSTEMTIME t;
            GetLocalTime(&t);

            wchar_t line[1600];
            if (redirected)
                swprintf(line, 1600, L"%02u:%02u:%02u info %ls found %ls -> %ls\n",
                         t.wHour, t.wMinute, t.wSecond, subsystem, url, target);
            else
                swprintf(line, 1600, L"%02u:%02u:%02u info %ls found %ls\n",
                         t.wHour, t.wMinute, t.wSecond, subsystem, url);

            if (IsDebuggerPresent())
                OutputDebugStringW(line);

            if (ConsoleEnabled)
                fputws(line, stdout);

            if (FileHandle != INVALID_HANDLE_VALUE)
            {
                char utf8[3200];
                int bytes = WideCharToMultiByte(CP_UTF8, 0, line, -1, utf8, (int)sizeof(utf8), nullptr, nullptr);
                if (bytes > 1)
                    WriteToFile(utf8, (size_t)bytes - 1);
            }
        }
    }
}
