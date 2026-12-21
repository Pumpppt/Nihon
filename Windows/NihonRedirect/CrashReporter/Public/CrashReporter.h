#pragma once
#include <windows.h>

class FCrashReporter
{
public:

    static void Register();
    static void Unregister();

    static void RefreshModules();

    static void AddKnownRegion(const char* name, const void* base, size_t size);

    static void SetContext(const char* text);
};
