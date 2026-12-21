#include <winsock2.h>
#include <ws2tcpip.h>
#include "BackendLoader.h"
#include "Logger.h"
#include "Options.h"
#include "../EmbeddedBackend/BackendResource.h"
#include <cstdio>
#include <string>

#pragma comment(lib, "ws2_32.lib")

namespace Nihon
{
    namespace BackendLoader
    {
        namespace
        {
            HANDLE g_job = nullptr;
            HANDLE g_process = nullptr;

            bool IsLocalPortOpen(int port)
            {
                WSADATA wsa{};
                const bool init = (WSAStartup(MAKEWORD(2, 2), &wsa) == 0);
                SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
                bool open = false;
                if (s != INVALID_SOCKET)
                {
                    sockaddr_in addr{};
                    addr.sin_family = AF_INET;
                    addr.sin_port = htons(static_cast<u_short>(port));
                    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
                    if (connect(s, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr)) == 0)
                        open = true;
                    closesocket(s);
                }
                if (init)
                    WSACleanup();
                return open;
            }

            std::wstring ExtractEmbeddedBackend(HMODULE self, int port)
            {
                HRSRC res = FindResourceW(self, MAKEINTRESOURCEW(IDR_NIHON_BACKEND), RT_RCDATA);
                if (!res)
                    return L"";

                HGLOBAL loaded = LoadResource(self, res);
                if (!loaded)
                    return L"";

                const void* data = LockResource(loaded);
                const DWORD size = SizeofResource(self, res);
                if (!data || size == 0)
                    return L"";

                wchar_t tempDir[MAX_PATH]{};
                DWORD len = GetTempPathW(MAX_PATH, tempDir);
                if (len == 0 || len >= MAX_PATH)
                    return L"";

                wchar_t outPath[MAX_PATH]{};
                swprintf_s(outPath, L"%lsNihonBackend_%d.exe", tempDir, port);

                HANDLE hFile = CreateFileW(outPath, GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
                if (hFile == INVALID_HANDLE_VALUE)
                {
                    swprintf_s(outPath, L"%lsNihonBackend_%d_%lu.exe", tempDir, port, GetCurrentProcessId());
                    hFile = CreateFileW(outPath, GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
                    if (hFile == INVALID_HANDLE_VALUE)
                        return L"";
                }

                DWORD written = 0;
                WriteFile(hFile, data, size, &written, nullptr);
                CloseHandle(hFile);
                return (written == size) ? std::wstring(outPath) : L"";
            }
        }

        int Start(HMODULE self, int requestedPort)
        {
            if (requestedPort <= 0)
                requestedPort = 5595;

            if (IsLocalPortOpen(requestedPort))
            {
                Logger::Info("backend", "backend already listening on port %d, reusing", requestedPort);
                return requestedPort;
            }

            std::wstring exePath = ExtractEmbeddedBackend(self, requestedPort);
            if (exePath.empty())
            {
                Logger::Error("backend", "embedded backend resource not found in module");
                return -2;
            }

            g_job = CreateJobObjectW(nullptr, nullptr);
            if (g_job)
            {
                JOBOBJECT_EXTENDED_LIMIT_INFORMATION info{};
                info.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
                SetInformationJobObject(g_job, JobObjectExtendedLimitInformation, &info, sizeof(info));
            }

            wchar_t cmdLine[512]{};
            swprintf_s(cmdLine, L"\"%ls\" -port %d", exePath.c_str(), requestedPort);

            STARTUPINFOW si{};
            si.cb = sizeof(si);
            PROCESS_INFORMATION pi{};
            DWORD flags = Options::Console ? CREATE_NEW_CONSOLE : CREATE_NO_WINDOW;

            if (!CreateProcessW(exePath.c_str(), cmdLine, nullptr, nullptr, FALSE, flags, nullptr, nullptr, &si, &pi))
            {
                Logger::Error("backend", "failed to launch embedded backend (err=%lu)", GetLastError());
                if (g_job) { CloseHandle(g_job); g_job = nullptr; }
                return -3;
            }

            if (g_job)
                AssignProcessToJobObject(g_job, pi.hProcess);

            CloseHandle(pi.hThread);
            g_process = pi.hProcess;

            for (int i = 0; i < 30; ++i)
            {
                if (IsLocalPortOpen(requestedPort))
                {
                    Logger::Info("backend", "embedded backend listening on port %d", requestedPort);
                    return requestedPort;
                }
                Sleep(100);
            }

            Logger::Warn("backend", "embedded backend started on port %d (health wait timed out)", requestedPort);
            return requestedPort;
        }

        void Stop()
        {
            if (g_job)
            {
                CloseHandle(g_job);
                g_job = nullptr;
            }
            if (g_process)
            {
                CloseHandle(g_process);
                g_process = nullptr;
            }
        }
    }
}
