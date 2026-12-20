#include "CrashReporter.h"
#include "../Engine/Options.h"
#include "../Engine/Stage.h"
#include <atomic>
#include <cstdio>
#include <cstring>
#include <dlfcn.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/ucontext.h>
#include <unistd.h>

namespace Nihon
{
    namespace CrashReporter
    {
        namespace
        {
            struct KnownRegion
            {
                uintptr_t base;
                size_t size;
                char name[32];
            };

            constexpr int MaxRegions = 16;
            KnownRegion g_regions[MaxRegions]{};
            std::atomic<int> g_regionCount{0};

            char g_context[256] = {};
            int g_crashFd = -1;
            std::atomic<bool> g_registered{false};
            std::atomic<int> g_inCrash{0};

            constexpr int TrackedSignals[] = {SIGSEGV, SIGBUS, SIGILL, SIGABRT, SIGFPE};
            struct sigaction g_prevActions[32]{};

            const char* SignalName(int sig)
            {
                switch (sig)
                {
                case SIGSEGV: return "SIGSEGV";
                case SIGBUS: return "SIGBUS";
                case SIGILL: return "SIGILL";
                case SIGABRT: return "SIGABRT";
                case SIGFPE: return "SIGFPE";
                default: return "SIGNAL";
                }
            }

            bool IsArtManagedCode(const char* path)
            {
                if (!path)
                    return false;
                return strstr(path, ".odex") || strstr(path, ".vdex") || strstr(path, ".oat") ||
                       strstr(path, ".art") || strstr(path, "libart.so");
            }

            void ChainPreviousHandler(int sig, siginfo_t* info, void* uctx)
            {
                if (sig >= 0 && sig < 32)
                {
                    const struct sigaction& prev = g_prevActions[sig];
                    if ((prev.sa_flags & SA_SIGINFO) && prev.sa_sigaction)
                    {
                        prev.sa_sigaction(sig, info, uctx);
                        return;
                    }
                    if (!(prev.sa_flags & SA_SIGINFO) && prev.sa_handler != SIG_DFL && prev.sa_handler != SIG_IGN)
                    {
                        prev.sa_handler(sig);
                        return;
                    }
                }

                struct sigaction dfl{};
                dfl.sa_handler = SIG_DFL;
                sigaction(sig, &dfl, nullptr);
                raise(sig);
            }

            void SignalHandler(int sig, siginfo_t* info, void* uctx)
            {
                ucontext_t* uc = reinterpret_cast<ucontext_t*>(uctx);
                uintptr_t pc = 0;
#if defined(__aarch64__)
                if (uc)
                    pc = (uintptr_t)uc->uc_mcontext.pc;
#endif

                Dl_info dl{};
                bool hasDl = pc ? (dladdr((void*)pc, &dl) != 0) : false;

                // Android ART uses SIGSEGV for implicit null checks in compiled Java/OAT code.
                // Chain directly to ART without logging noise if the fault originated in ART/OAT code.
                if (sig == SIGSEGV && hasDl && IsArtManagedCode(dl.dli_fname))
                {
                    ChainPreviousHandler(sig, info, uctx);
                    return;
                }

                if (g_inCrash.exchange(1) == 0 && g_crashFd >= 0)
                {
                    char buf[2048];
                    int len = 0;

                    uintptr_t modBase = hasDl ? (uintptr_t)dl.dli_fbase : 0;
                    const char* modName = (hasDl && dl.dli_fname) ? dl.dli_fname : "<unknown>";

                    const char* regionName = nullptr;
                    for (int i = 0; i < g_regionCount.load(); i++)
                    {
                        if (pc >= g_regions[i].base && pc < g_regions[i].base + g_regions[i].size)
                        {
                            regionName = g_regions[i].name;
                            break;
                        }
                    }

                    len += snprintf(buf + len, sizeof(buf) - len,
                                    "=== NihonAndroid Crash Report ===\n"
                                    "Signal: %s (%d), Code: %d, FaultAddr: %p\n"
                                    "Stage: %s\n"
                                    "Context: %s\n"
                                    "PC: 0x%llx (%s + 0x%llx)%s%s\n",
                                    SignalName(sig), sig, info ? info->si_code : 0, info ? info->si_addr : nullptr,
                                    Stage ? Stage : "<null>",
                                    g_context,
                                    (unsigned long long)pc,
                                    modName,
                                    (unsigned long long)(modBase ? (pc - modBase) : 0),
                                    regionName ? " region=" : "",
                                    regionName ? regionName : "");

#if defined(__aarch64__)
                    if (uc && len > 0 && (size_t)len < sizeof(buf))
                    {
                        const auto& mc = uc->uc_mcontext;
                        len += snprintf(buf + len, sizeof(buf) - len,
                                        "SP: 0x%llx  LR(x30): 0x%llx  FP(x29): 0x%llx\n"
                                        "x0: 0x%llx  x1: 0x%llx  x2: 0x%llx  x3: 0x%llx\n"
                                        "x4: 0x%llx  x5: 0x%llx  x6: 0x%llx  x7: 0x%llx\n",
                                        (unsigned long long)mc.sp,
                                        (unsigned long long)mc.regs[30],
                                        (unsigned long long)mc.regs[29],
                                        (unsigned long long)mc.regs[0],
                                        (unsigned long long)mc.regs[1],
                                        (unsigned long long)mc.regs[2],
                                        (unsigned long long)mc.regs[3],
                                        (unsigned long long)mc.regs[4],
                                        (unsigned long long)mc.regs[5],
                                        (unsigned long long)mc.regs[6],
                                        (unsigned long long)mc.regs[7]);
                    }
#endif
                    if (len > 0)
                    {
                        if ((size_t)len >= sizeof(buf))
                            len = (int)sizeof(buf) - 1;
                        (void)write(g_crashFd, buf, (size_t)len);
                    }
                }

                ChainPreviousHandler(sig, info, uctx);
            }
        }

        void SetContext(const char* context)
        {
            if (!context)
                return;
            snprintf(g_context, sizeof(g_context), "%s", context);
        }

        void AddKnownRegion(const char* name, const void* base, size_t size)
        {
            int idx = g_regionCount.load();
            if (idx >= MaxRegions || !base || !size)
                return;
            if (g_regionCount.compare_exchange_strong(idx, idx + 1))
            {
                g_regions[idx].base = (uintptr_t)base;
                g_regions[idx].size = size;
                snprintf(g_regions[idx].name, sizeof(g_regions[idx].name), "%s", name ? name : "region");
            }
        }

        void Register()
        {
            if (g_registered.exchange(true))
                return;

            std::string dir = Options::Directory();
            if (!dir.empty())
            {
                std::string crashPath = dir + "NihonCrash.log";
                g_crashFd = open(crashPath.c_str(), O_WRONLY | O_CREAT | O_APPEND, 0644);
            }

            struct sigaction act{};
            act.sa_sigaction = SignalHandler;
            act.sa_flags = SA_SIGINFO | SA_ONSTACK;
            sigemptyset(&act.sa_mask);

            for (int sig : TrackedSignals)
                sigaction(sig, &act, &g_prevActions[sig]);
        }

        void Unregister()
        {
            if (!g_registered.exchange(false))
                return;

            for (int sig : TrackedSignals)
                sigaction(sig, &g_prevActions[sig], nullptr);

            if (g_crashFd >= 0)
            {
                close(g_crashFd);
                g_crashFd = -1;
            }
        }
    }
}
