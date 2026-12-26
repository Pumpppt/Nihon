#pragma once

#include <Windows.h>

namespace NihonGS {

class NihonGUI {
public:
    static void Start(HMODULE selfModule);
    static void Stop();

private:
    static DWORD WINAPI GuiThread(LPVOID param);
    static inline HANDLE s_Thread = nullptr;
    static inline bool s_Running = false;
};

} // namespace NihonGS
