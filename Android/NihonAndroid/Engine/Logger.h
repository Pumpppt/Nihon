#pragma once
#include <android/log.h>
#include <cstdarg>
#include <cstdio>
#include <ctime>
#include <fcntl.h>
#include <unistd.h>
#include "Options.h"

namespace Nihon
{
    namespace Logger
    {
        inline constexpr const char* LogTag = "nihon";
        inline int FileFd = -1;

        inline bool Enabled()
        {
            return Options::Console || FileFd >= 0;
        }

        inline void OpenFile(const char* path)
        {
            if (FileFd >= 0 || !path || !*path)
                return;

            FileFd = open(path, O_WRONLY | O_CREAT | O_APPEND, 0644);
        }

        inline void WriteToFile(const char* text, size_t length)
        {
            if (FileFd < 0 || !length)
                return;

            (void)write(FileFd, text, length);
        }

        inline void Write(int androidPrio, const char* level, const char* subsystem, const char* fmt, va_list args)
        {
            char message[1024];
            vsnprintf(message, sizeof(message), fmt, args);

            if (Options::Console || androidPrio >= ANDROID_LOG_WARN)
                __android_log_print(androidPrio, LogTag, "[%s] %s", subsystem, message);

            if (FileFd >= 0)
            {
                struct timespec ts{};
                clock_gettime(CLOCK_REALTIME, &ts);
                struct tm t{};
                localtime_r(&ts.tv_sec, &t);

                char line[1200];
                int len = snprintf(line, sizeof(line), "%02d:%02d:%02d %s %s %s\n",
                                   t.tm_hour, t.tm_min, t.tm_sec, level, subsystem, message);
                if (len > 0)
                {
                    if ((size_t)len >= sizeof(line))
                        len = (int)sizeof(line) - 1;
                    WriteToFile(line, (size_t)len);
                }
            }
        }

        inline void Info(const char* subsystem, const char* fmt, ...)
        {
            va_list args;
            va_start(args, fmt);
            Write(ANDROID_LOG_INFO, "info", subsystem, fmt, args);
            va_end(args);
        }

        inline void Warn(const char* subsystem, const char* fmt, ...)
        {
            va_list args;
            va_start(args, fmt);
            Write(ANDROID_LOG_WARN, "warn", subsystem, fmt, args);
            va_end(args);
        }

        inline void Error(const char* subsystem, const char* fmt, ...)
        {
            va_list args;
            va_start(args, fmt);
            Write(ANDROID_LOG_ERROR, "error", subsystem, fmt, args);
            va_end(args);
        }

        inline void UrlFound(const char* subsystem, const char* url, bool redirected, const char* target)
        {
            if (!Enabled())
                return;

            if (Options::Console)
            {
                if (redirected)
                    __android_log_print(ANDROID_LOG_INFO, LogTag, "[%s] %s -> %s", subsystem, url, target);
                else
                    __android_log_print(ANDROID_LOG_INFO, LogTag, "[%s] pass %s", subsystem, url);
            }

            if (FileFd >= 0)
            {
                struct timespec ts{};
                clock_gettime(CLOCK_REALTIME, &ts);
                struct tm t{};
                localtime_r(&ts.tv_sec, &t);

                char line[2048];
                int len = 0;
                if (redirected)
                    len = snprintf(line, sizeof(line), "%02d:%02d:%02d info %s found %s -> %s\n",
                                   t.tm_hour, t.tm_min, t.tm_sec, subsystem, url, target);
                else
                    len = snprintf(line, sizeof(line), "%02d:%02d:%02d info %s found %s\n",
                                   t.tm_hour, t.tm_min, t.tm_sec, subsystem, url);

                if (len > 0)
                {
                    if ((size_t)len >= sizeof(line))
                        len = (int)sizeof(line) - 1;
                    WriteToFile(line, (size_t)len);
                }
            }
        }
    }
}
