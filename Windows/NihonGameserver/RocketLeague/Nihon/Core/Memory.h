#pragma once

#include <Windows.h>
#include <cstdint>
#include <cstring>
#include <vector>

namespace NihonGS::Memory {

struct SectionView {
    const uint8_t* Base = nullptr;
    size_t Size = 0;
};

inline uintptr_t MainModuleBase() {
    return reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
}

inline SectionView GetSection(uintptr_t moduleBase, const char* sectionName) {
    if (!moduleBase) {
        return {};
    }
    auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(moduleBase);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) {
        return {};
    }
    auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(moduleBase + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) {
        return {};
    }
    auto* sec = IMAGE_FIRST_SECTION(nt);
    for (WORD i = 0; i < nt->FileHeader.NumberOfSections; ++i) {
        char name[9] = {};
        std::memcpy(name, sec[i].Name, 8);
        if (std::strcmp(name, sectionName) == 0) {
            return {
                reinterpret_cast<const uint8_t*>(moduleBase + sec[i].VirtualAddress),
                static_cast<size_t>(sec[i].Misc.VirtualSize)
            };
        }
    }
    return {};
}

inline uintptr_t ScanPattern(const SectionView& sec, const char* pattern) {
    if (!sec.Base || sec.Size == 0 || !pattern) {
        return 0;
    }

    std::vector<int> bytes;
    const char* cur = pattern;
    while (*cur) {
        while (*cur == ' ') ++cur;
        if (!*cur) break;
        if (*cur == '?') {
            bytes.push_back(-1);
            ++cur;
            if (*cur == '?') ++cur;
        } else {
            char* end = nullptr;
            unsigned long val = strtoul(cur, &end, 16);
            if (end == cur) break;
            bytes.push_back(static_cast<int>(val & 0xFF));
            cur = end;
        }
    }

    if (bytes.empty() || sec.Size < bytes.size()) {
        return 0;
    }

    const size_t limit = sec.Size - bytes.size();
    for (size_t i = 0; i <= limit; ++i) {
        bool match = true;
        for (size_t j = 0; j < bytes.size(); ++j) {
            if (bytes[j] != -1 && sec.Base[i + j] != static_cast<uint8_t>(bytes[j])) {
                match = false;
                break;
            }
        }
        if (match) {
            return reinterpret_cast<uintptr_t>(sec.Base + i);
        }
    }
    return 0;
}

inline uintptr_t ResolveRipRelative(uintptr_t instructionAddr, size_t dispOffset, size_t instrLen) {
    if (!instructionAddr) {
        return 0;
    }
    int32_t disp = 0;
    std::memcpy(&disp, reinterpret_cast<const void*>(instructionAddr + dispOffset), sizeof(disp));
    return instructionAddr + instrLen + static_cast<intptr_t>(disp);
}

inline bool IsReadable(const void* ptr, size_t len = sizeof(uintptr_t)) {
    if (!ptr) {
        return false;
    }
    MEMORY_BASIC_INFORMATION mbi{};
    if (VirtualQuery(ptr, &mbi, sizeof(mbi)) == 0) {
        return false;
    }
    if (mbi.State != MEM_COMMIT) {
        return false;
    }
    const DWORD protect = mbi.Protect & 0xFF;
    if (protect == PAGE_NOACCESS || (mbi.Protect & PAGE_GUARD)) {
        return false;
    }
    const uintptr_t start = reinterpret_cast<uintptr_t>(ptr);
    const uintptr_t regionEnd = reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
    return (start + len) <= regionEnd;
}

}
