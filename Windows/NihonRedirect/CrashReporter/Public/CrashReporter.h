#pragma once
#include <windows.h>

// Crash reporter for the redirect dll.
//
//   * a vectored handler records first-chance access violations (every distinct site once) and never swallows or
//     terminates anything, so the log shows what the game hit even when it survives it
//   * a top-level filter writes the full report for exceptions nothing handled, then ends the process
//
// Everything that runs at fault time uses static buffers and handles opened in Register(): no heap, no CreateFile,
// no DbgHelp, nothing that can wait on a lock held by a thread that is the one that crashed.
class FCrashReporter
{
public:
    // Opens NihonCrash.log (next to the dll, %TEMP% as fallback), snapshots the module list and installs both
    // handlers. Calling it again only re-arms the top-level filter.
    static void Register();
    static void Unregister();

    // Re-reads the loaded module list. Call after loading modules that frames may point into (eos sdk).
    static void RefreshModules();

    // Named address range for frames that don't belong to any image (hook stubs, trampolines).
    static void AddKnownRegion(const char* name, const void* base, size_t size);

    // One line printed at the top of every report (backend, redirect mode, ...).
    static void SetContext(const char* text);
};
