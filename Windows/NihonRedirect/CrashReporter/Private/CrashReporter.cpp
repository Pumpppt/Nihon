#include "../Public/CrashReporter.h"
#include "../../Engine/Stage.h"
#include <TlHelp32.h>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace
{
    constexpr int MaxModules = 512;
    constexpr int MaxRegions = 8;
    constexpr int MaxRecordedSites = 64; // distinct (code, rip, target) triples that get logged, repeats are dropped
    constexpr int MaxFrames = 32;
    constexpr int MaxRecordedFrames = 12;

    struct FModuleEntry
    {
        uint64_t Base;
        uint64_t Size;
        char Name[40];
    };

    struct FRegion
    {
        uint64_t Base;
        uint64_t Size;
        char Name[32];
    };

    // Two tables so RefreshModules() can build a new one while a crash is reading the current one.
    FModuleEntry g_Modules[2][MaxModules];
    volatile LONG g_ModuleCount[2] = {};
    volatile LONG g_ActiveModules = 0;

    FRegion g_Regions[MaxRegions];
    volatile LONG g_RegionCount = 0;

    HANDLE g_CrashLog = INVALID_HANDLE_VALUE;
    HANDLE g_Console = INVALID_HANDLE_VALUE;
    PVOID g_VectoredHandler = nullptr;
    LPTOP_LEVEL_EXCEPTION_FILTER g_PreviousFilter = nullptr;
    HANDLE g_Watchdog = nullptr;
    volatile LONG g_WatchdogStop = 0;
    volatile LONG g_Registered = 0;

    volatile LONG g_Reporting = 0;
    volatile LONG g_RecorderThread = 0;
    volatile LONG64 g_RecordedSites[MaxRecordedSites] = {};

    char g_ExePath[MAX_PATH] = {};
    uint64_t g_ExeBase = 0;
    uint32_t g_ExeTimestamp = 0;
    char g_Context[256] = {};

    // Fixed buffer, no heap: the fault may have happened while the heap lock is held.
    struct FLogLine
    {
        char Buffer[12288];
        size_t Length = 0;

        void Add(const char* Format, ...)
        {
            if (Length >= sizeof(Buffer) - 1)
                return;

            va_list Args;
            va_start(Args, Format);
            const int Written = vsnprintf(Buffer + Length, sizeof(Buffer) - Length, Format, Args);
            va_end(Args);

            if (Written > 0)
                Length = Length + static_cast<size_t>(Written) < sizeof(Buffer) ? Length + static_cast<size_t>(Written) : sizeof(Buffer) - 1;
        }
    };

    FLogLine g_FinalReport; // static: the final report never touches the stack of a possibly overflowed thread

    bool SafeCopy(const void* Source, void* Destination, size_t Size)
    {
        __try
        {
            memcpy(Destination, Source, Size);
            return true;
        }
        __except (EXCEPTION_EXECUTE_HANDLER)
        {
            return false;
        }
    }

    const char* FileName(const char* Path)
    {
        const char* Slash = strrchr(Path, '\\');
        return Slash ? Slash + 1 : Path;
    }

    void WriteOut(const FLogLine& Line)
    {
        DWORD Written = 0;
        if (g_CrashLog != INVALID_HANDLE_VALUE)
            WriteFile(g_CrashLog, Line.Buffer, static_cast<DWORD>(Line.Length), &Written, nullptr);
        if (g_Console != INVALID_HANDLE_VALUE)
            WriteFile(g_Console, Line.Buffer, static_cast<DWORD>(Line.Length), &Written, nullptr);
        if (IsDebuggerPresent())
            OutputDebugStringA(Line.Buffer);
    }

    // ---- module table (built outside of any crash) ---------------------------------------------------------
    void BuildModuleTable()
    {
        const LONG Target = 1 - g_ActiveModules;
        FModuleEntry* Table = g_Modules[Target];
        LONG Count = 0;

        HANDLE Snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, GetCurrentProcessId());
        if (Snapshot != INVALID_HANDLE_VALUE)
        {
            MODULEENTRY32W Entry{};
            Entry.dwSize = sizeof(Entry);
            if (Module32FirstW(Snapshot, &Entry))
            {
                do
                {
                    if (Count < MaxModules)
                    {
                        FModuleEntry& Out = Table[Count++];
                        Out.Base = reinterpret_cast<uint64_t>(Entry.modBaseAddr);
                        Out.Size = Entry.modBaseSize;
                        WideCharToMultiByte(CP_UTF8, 0, Entry.szModule, -1, Out.Name, sizeof(Out.Name), nullptr, nullptr);
                        Out.Name[sizeof(Out.Name) - 1] = 0;
                    }
                    Entry.dwSize = sizeof(Entry);
                } while (Module32NextW(Snapshot, &Entry));
            }
            CloseHandle(Snapshot);
        }

        g_ModuleCount[Target] = Count;
        InterlockedExchange(&g_ActiveModules, Target);
    }

    // Lock free. Falls back to VirtualQuery for images loaded after the last refresh.
    void AddAddress(FLogLine& Line, ULONG64 Address)
    {
        const LONG Active = g_ActiveModules;
        const FModuleEntry* Table = g_Modules[Active];
        const LONG Count = g_ModuleCount[Active];

        for (LONG i = 0; i < Count; i++)
        {
            if (Address >= Table[i].Base && Address < Table[i].Base + Table[i].Size)
            {
                Line.Add("0x%016llx (%s+0x%llx%s)", Address, Table[i].Name, Address - Table[i].Base, Table[i].Base == g_ExeBase ? ", exe" : "");
                return;
            }
        }

        const LONG Regions = g_RegionCount;
        for (LONG i = 0; i < Regions && i < MaxRegions; i++)
        {
            if (Address >= g_Regions[i].Base && Address < g_Regions[i].Base + g_Regions[i].Size)
            {
                Line.Add("0x%016llx (%s+0x%llx)", Address, g_Regions[i].Name, Address - g_Regions[i].Base);
                return;
            }
        }

        MEMORY_BASIC_INFORMATION Info{};
        if (VirtualQuery(reinterpret_cast<const void*>(Address), &Info, sizeof(Info)) && Info.State == MEM_COMMIT && Info.AllocationBase)
            Line.Add("0x%016llx (unlisted module/allocation 0x%llx+0x%llx)", Address, static_cast<ULONG64>(reinterpret_cast<uintptr_t>(Info.AllocationBase)),
                Address - reinterpret_cast<uintptr_t>(Info.AllocationBase));
        else
            Line.Add("0x%016llx (not in any mapped image)", Address);
    }

    const char* ExceptionName(DWORD Code)
    {
        switch (Code)
        {
        case EXCEPTION_ACCESS_VIOLATION: return "ACCESS_VIOLATION";
        case EXCEPTION_ARRAY_BOUNDS_EXCEEDED: return "ARRAY_BOUNDS_EXCEEDED";
        case EXCEPTION_BREAKPOINT: return "BREAKPOINT";
        case EXCEPTION_DATATYPE_MISALIGNMENT: return "DATATYPE_MISALIGNMENT";
        case EXCEPTION_FLT_DIVIDE_BY_ZERO: return "FLT_DIVIDE_BY_ZERO";
        case EXCEPTION_FLT_INVALID_OPERATION: return "FLT_INVALID_OPERATION";
        case EXCEPTION_ILLEGAL_INSTRUCTION: return "ILLEGAL_INSTRUCTION";
        case EXCEPTION_IN_PAGE_ERROR: return "IN_PAGE_ERROR";
        case EXCEPTION_INT_DIVIDE_BY_ZERO: return "INT_DIVIDE_BY_ZERO";
        case EXCEPTION_INT_OVERFLOW: return "INT_OVERFLOW";
        case EXCEPTION_INVALID_DISPOSITION: return "INVALID_DISPOSITION";
        case EXCEPTION_NONCONTINUABLE_EXCEPTION: return "NONCONTINUABLE_EXCEPTION";
        case EXCEPTION_PRIV_INSTRUCTION: return "PRIV_INSTRUCTION";
        case EXCEPTION_STACK_OVERFLOW: return "STACK_OVERFLOW";
        case 0xC0000409: return "STACK_BUFFER_OVERRUN (fast fail)";
        case 0xC0000374: return "HEAP_CORRUPTION";
        default: return "UNKNOWN";
        }
    }

    // Walks the stack of the faulting context on a copy. A bad RIP (call through a garbage pointer) has no unwind info, so
    // the return address is read from the top of the stack instead.
    int CaptureFrames(CONTEXT Context, ULONG64* Frames, int Max)
    {
        int Count = 0;

        __try
        {
            while (Count < Max)
            {
                Frames[Count++] = Context.Rip;

                DWORD64 UnwindBase = 0;
                PRUNTIME_FUNCTION Function = RtlLookupFunctionEntry(Context.Rip, &UnwindBase, nullptr);
                if (Function)
                {
                    PVOID HandlerData = nullptr;
                    DWORD64 EstablisherFrame = 0;
                    RtlVirtualUnwind(UNW_FLAG_NHANDLER, UnwindBase, Context.Rip, Function, &Context, &HandlerData, &EstablisherFrame, nullptr);
                }
                else
                {
                    ULONG64 ReturnAddress = 0;
                    if (!SafeCopy(reinterpret_cast<const void*>(Context.Rsp), &ReturnAddress, sizeof(ReturnAddress)))
                        break;

                    Context.Rip = ReturnAddress;
                    Context.Rsp += sizeof(ULONG64);
                }

                if (!Context.Rip)
                    break;
            }
        }
        __except (EXCEPTION_EXECUTE_HANDLER)
        {
        }

        return Count;
    }

    void AddHeader(FLogLine& Line, const char* Title)
    {
        SYSTEMTIME Time{};
        GetLocalTime(&Time);

        Line.Add("[CrashReporter] %s at %04u-%02u-%02u %02u:%02u:%02u.%03u (PID %lu, TID %lu)\n", Title, Time.wYear, Time.wMonth, Time.wDay, Time.wHour,
            Time.wMinute, Time.wSecond, Time.wMilliseconds, GetCurrentProcessId(), GetCurrentThreadId());
        Line.Add("[CrashReporter] exe %s (base 0x%llx, build timestamp 0x%08x)\n", FileName(g_ExePath), g_ExeBase, g_ExeTimestamp);
        if (g_Context[0])
            Line.Add("[CrashReporter] %s\n", g_Context);
        Line.Add("[CrashReporter] last hook stage: %s\n", Nihon::Stage ? Nihon::Stage : "?");
    }

    void AddException(FLogLine& Line, const EXCEPTION_RECORD& Record)
    {
        Line.Add("  exception %s (0x%08lx)", ExceptionName(Record.ExceptionCode), Record.ExceptionCode);

        if ((Record.ExceptionCode == EXCEPTION_ACCESS_VIOLATION || Record.ExceptionCode == EXCEPTION_IN_PAGE_ERROR) && Record.NumberParameters >= 2)
        {
            const ULONG64 Type = Record.ExceptionInformation[0];
            Line.Add(" - %s 0x%016llx", Type == 8 ? "executing" : (Type == 1 ? "writing" : "reading"), Record.ExceptionInformation[1]);
        }
        Line.Add("\n");
    }

    void AddRegisters(FLogLine& Line, const CONTEXT& Context)
    {
        Line.Add("  RIP ");
        AddAddress(Line, Context.Rip);
        Line.Add("\n");

        Line.Add("  RAX=%016llx RCX=%016llx RDX=%016llx RBX=%016llx\n", Context.Rax, Context.Rcx, Context.Rdx, Context.Rbx);
        Line.Add("  RSP=%016llx RBP=%016llx RSI=%016llx RDI=%016llx\n", Context.Rsp, Context.Rbp, Context.Rsi, Context.Rdi);
        Line.Add("  R8 =%016llx R9 =%016llx R10=%016llx R11=%016llx\n", Context.R8, Context.R9, Context.R10, Context.R11);
        Line.Add("  R12=%016llx R13=%016llx R14=%016llx R15=%016llx\n", Context.R12, Context.R13, Context.R14, Context.R15);

        uint8_t Code[16] = {};
        if (SafeCopy(reinterpret_cast<const void*>(Context.Rip), Code, sizeof(Code)))
        {
            Line.Add("  code at RIP:");
            for (uint8_t Byte : Code)
                Line.Add(" %02X", Byte);
            Line.Add("\n");
        }
    }

    void AddStack(FLogLine& Line, const CONTEXT& Context, int Max)
    {
        ULONG64 Frames[MaxFrames] = {};
        const int FrameCount = CaptureFrames(Context, Frames, Max < MaxFrames ? Max : MaxFrames);

        for (int i = 1; i < FrameCount; i++)
        {
            Line.Add("  #%d ", i);
            AddAddress(Line, Frames[i]);

            // The 10 bytes before a return address show the call form (FF 50 xx = call [rax+xx], FF 15 = call [rip+x], ...).
            uint8_t CallBytes[10] = {};
            if (SafeCopy(reinterpret_cast<const void*>(Frames[i] - sizeof(CallBytes)), CallBytes, sizeof(CallBytes)))
            {
                Line.Add("  before-ret:");
                for (uint8_t Byte : CallBytes)
                    Line.Add(" %02X", Byte);
            }
            Line.Add("\n");
        }
    }

    bool IsKnownProbe(const EXCEPTION_RECORD& Record)
    {
        // the known anti-debug probe of the client (kernel address read), always handled by the game itself
        return (Record.ExceptionCode == EXCEPTION_ACCESS_VIOLATION || Record.ExceptionCode == EXCEPTION_IN_PAGE_ERROR) && Record.NumberParameters >= 2 &&
            Record.ExceptionInformation[1] == 0xFFFFF78000000900;
    }

    // ---- first chance recorder ------------------------------------------------------------------------------
    // A vectored handler runs BEFORE any __try/__except in the game, so it sees faults that are raised and handled on
    // purpose (this includes the guarded probes of the patch finder and the contained faults of the redirect hooks).
    // It only records. Terminating here would kill clients over faults the game would have survived.
    LONG CALLBACK FirstChanceRecorder(PEXCEPTION_POINTERS ExceptionInfo)
    {
        const EXCEPTION_RECORD& Record = *ExceptionInfo->ExceptionRecord;

        switch (Record.ExceptionCode)
        {
        case EXCEPTION_ACCESS_VIOLATION:
        case EXCEPTION_IN_PAGE_ERROR:
        case EXCEPTION_ILLEGAL_INSTRUCTION:
        case EXCEPTION_PRIV_INSTRUCTION:
        case EXCEPTION_INT_DIVIDE_BY_ZERO:
            break;
        default:
            return EXCEPTION_CONTINUE_SEARCH;
        }

        if (IsKnownProbe(Record))
            return EXCEPTION_CONTINUE_SEARCH;

        const bool bMemoryFault = Record.ExceptionCode == EXCEPTION_ACCESS_VIOLATION || Record.ExceptionCode == EXCEPTION_IN_PAGE_ERROR;
        const ULONG64 FaultAddress = bMemoryFault && Record.NumberParameters >= 2 ? Record.ExceptionInformation[1] : 0;
        const CONTEXT& Context = *ExceptionInfo->ContextRecord;
        const LONG64 Key = static_cast<LONG64>(Context.Rip * 31 + FaultAddress + (static_cast<ULONG64>(Record.ExceptionCode) << 40));

        // Single slot instead of a thread_local flag: a fault raised while this handler runs, or by another thread
        // meanwhile, is skipped instead of waited for.
        const LONG ThreadId = static_cast<LONG>(GetCurrentThreadId());
        if (InterlockedCompareExchange(&g_RecorderThread, ThreadId, 0) != 0)
            return EXCEPTION_CONTINUE_SEARCH;

        bool bFirstTimeSeen = false;
        for (int i = 0; i < MaxRecordedSites; i++)
        {
            const LONG64 Existing = g_RecordedSites[i];
            if (Existing == Key)
                break;

            if (Existing == 0 && InterlockedCompareExchange64(&g_RecordedSites[i], Key, 0) == 0)
            {
                bFirstTimeSeen = true;
                break;
            }
        }

        if (bFirstTimeSeen)
        {
            FLogLine Line;
            AddHeader(Line, "first-chance fault (the game keeps running if it handles this itself; if the client dies right after, this is the culprit)");
            AddException(Line, Record);
            AddRegisters(Line, Context);
            AddStack(Line, Context, MaxRecordedFrames);
            Line.Add("\n");
            WriteOut(Line);
        }

        InterlockedExchange(&g_RecorderThread, 0);
        return EXCEPTION_CONTINUE_SEARCH; // never swallow it and never terminate: the game decides what happens next
    }

    // ---- top level filter ----------------------------------------------------------------------------------
    LONG WINAPI UnhandledFilter(LPEXCEPTION_POINTERS ExceptionInfo)
    {
        const EXCEPTION_RECORD& Record = *ExceptionInfo->ExceptionRecord;

        if (IsKnownProbe(Record))
            return EXCEPTION_CONTINUE_SEARCH;

        // one report per process; a second thread that crashes while it is written just waits for the process to end
        if (InterlockedExchange(&g_Reporting, 1) != 0)
        {
            Sleep(INFINITE);
            return EXCEPTION_CONTINUE_SEARCH;
        }

        FLogLine& Line = g_FinalReport;
        Line.Length = 0;
        AddHeader(Line, "unhandled exception, the process is going down");
        AddException(Line, Record);
        AddRegisters(Line, *ExceptionInfo->ContextRecord);
        AddStack(Line, *ExceptionInfo->ContextRecord, MaxFrames);
        Line.Add("[CrashReporter] report written to NihonCrash.log next to the dll\n\n");
        WriteOut(Line);

        if (g_CrashLog != INVALID_HANDLE_VALUE)
            FlushFileBuffers(g_CrashLog);

        Sleep(1500); // time to read the console
        TerminateProcess(GetCurrentProcess(), Record.ExceptionCode);
        return EXCEPTION_CONTINUE_SEARCH;
    }

    // UE and anti-cheat both like to install their own top-level filter. Put ours back whenever it was replaced.
    DWORD WINAPI WatchdogThread(LPVOID)
    {
        while (!g_WatchdogStop)
        {
            Sleep(2000);

            LPTOP_LEVEL_EXCEPTION_FILTER Current = SetUnhandledExceptionFilter(UnhandledFilter);
            if (Current && Current != UnhandledFilter)
                g_PreviousFilter = Current;
        }
        return 0;
    }

    void OpenCrashLog()
    {
        if (g_CrashLog != INVALID_HANDLE_VALUE)
            return;

        wchar_t Path[MAX_PATH * 2] = {};
        HMODULE Self = nullptr;
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<LPCWSTR>(&OpenCrashLog), &Self);

        DWORD Length = GetModuleFileNameW(Self, Path, MAX_PATH);
        if (Length && Length < MAX_PATH)
        {
            wchar_t* Slash = wcsrchr(Path, L'\\');
            if (Slash)
            {
                wcscpy_s(Slash + 1, MAX_PATH - static_cast<size_t>(Slash + 1 - Path), L"NihonCrash.log");
                g_CrashLog = CreateFileW(Path, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
            }
        }

        if (g_CrashLog == INVALID_HANDLE_VALUE)
        {
            wchar_t Temp[MAX_PATH] = {};
            if (GetTempPathW(MAX_PATH, Temp))
            {
                wcscpy_s(Path, Temp);
                wcscat_s(Path, L"NihonCrash.log");
                g_CrashLog = CreateFileW(Path, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
            }
        }
    }

    void CaptureExeInfo()
    {
        wchar_t Path[MAX_PATH] = {};
        g_ExeBase = reinterpret_cast<uint64_t>(GetModuleHandleW(nullptr));
        GetModuleFileNameW(nullptr, Path, MAX_PATH);
        WideCharToMultiByte(CP_UTF8, 0, Path, -1, g_ExePath, sizeof(g_ExePath), nullptr, nullptr);

        __try
        {
            auto Dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(g_ExeBase);
            auto Nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(g_ExeBase + Dos->e_lfanew);
            g_ExeTimestamp = Nt->FileHeader.TimeDateStamp;
        }
        __except (EXCEPTION_EXECUTE_HANDLER)
        {
        }
    }
} // namespace

void FCrashReporter::Register()
{
    if (InterlockedExchange(&g_Registered, 1) != 0)
    {
        SetUnhandledExceptionFilter(UnhandledFilter);
        return;
    }

    CaptureExeInfo();
    OpenCrashLog();
    BuildModuleTable();

    // console output only when the redirect console exists, so we never create one on our own
    if (GetConsoleWindow())
        g_Console = CreateFileW(L"CONOUT$", GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);

    g_VectoredHandler = AddVectoredExceptionHandler(0, FirstChanceRecorder);

    LPTOP_LEVEL_EXCEPTION_FILTER Previous = SetUnhandledExceptionFilter(UnhandledFilter);
    if (Previous != UnhandledFilter)
        g_PreviousFilter = Previous;

    g_WatchdogStop = 0;
    g_Watchdog = CreateThread(nullptr, 0, WatchdogThread, nullptr, 0, nullptr);
}

void FCrashReporter::Unregister()
{
    if (InterlockedExchange(&g_Registered, 0) == 0)
        return;

    g_WatchdogStop = 1;
    if (g_VectoredHandler)
    {
        RemoveVectoredExceptionHandler(g_VectoredHandler);
        g_VectoredHandler = nullptr;
    }

    SetUnhandledExceptionFilter(g_PreviousFilter);
    // the watchdog exits on its own after its current sleep; the dll code it runs stays mapped until then
    if (g_Watchdog)
    {
        CloseHandle(g_Watchdog);
        g_Watchdog = nullptr;
    }
}

void FCrashReporter::RefreshModules()
{
    BuildModuleTable();
}

void FCrashReporter::AddKnownRegion(const char* name, const void* base, size_t size)
{
    LONG Index = g_RegionCount;
    if (!name || !base || Index >= MaxRegions)
        return;

    FRegion& Region = g_Regions[Index];
    Region.Base = reinterpret_cast<uint64_t>(base);
    Region.Size = size;
    strncpy_s(Region.Name, name, _TRUNCATE);
    g_RegionCount = Index + 1;
}

void FCrashReporter::SetContext(const char* text)
{
    if (text)
        strncpy_s(g_Context, text, _TRUNCATE);
}
