#pragma once
#include <windows.h>
#include <intrin.h>
#include <cstdint>
#include <cwchar>
#include <cstring>
#include <string_view>
#include <vector>

namespace Nihon
{
    namespace PE
    {

        inline uint64_t ImageBase = *(uint64_t*)(__readgsqword(0x60) + 0x10);

        struct Range
        {
            uint8_t* begin = nullptr;
            size_t size = 0;
            explicit operator bool() const { return begin && size; }
        };

        IMAGE_SECTION_HEADER* GetSection(const char* name, uint64_t module = 0);
        Range Text(uint64_t module = 0);
        Range RData(uint64_t module = 0);

        bool IsExecutable(uint64_t address);
        bool IsReadable(const void* address, size_t size);
    }

    namespace Patchfinder
    {
        struct Pattern
        {
            std::vector<uint8_t> bytes;
            std::vector<bool> enabled;

            explicit Pattern(std::string_view text);
            uint64_t Scan(bool inRData = false) const;
            uint64_t Scan(const uint8_t* base, size_t size) const;
            uint64_t Scan(uint64_t module, bool inRData) const;
        };

        struct StringNeedle
        {
            const void* data;
            size_t bytes;
        };

        inline StringNeedle Wide(const wchar_t* s) { return {s, (wcslen(s) + 1) * sizeof(wchar_t)}; }
        inline StringNeedle Narrow(const char* s) { return {s, strlen(s) + 1}; }

        uint64_t FindFirstStringRef(const StringNeedle* needles, size_t count, uint64_t module = 0);

        uint64_t FindStringRef(const wchar_t* text, uint64_t module = 0);
        uint64_t FindStringRef(const char* text, uint64_t module = 0);

        uint64_t FindFunctionStart(uint64_t address, uint64_t module = 0);

        uint64_t FindPointerInRData(uint64_t value, uint64_t module = 0);

        size_t FindPointersInRData(uint64_t value, uint64_t module, uint64_t* out, size_t capacity);

        size_t FindCallSites(uint64_t function, uint64_t module, uint64_t* out, size_t capacity);

        size_t ScanAll(const uint8_t* base, size_t size, const uint8_t* bytes, size_t length,
                       uint64_t* out, size_t capacity);

        bool FindThisOffsetInGetter(uint64_t function, uint32_t& offset);
        bool AddsOffsetToThis(uint64_t function, uint32_t offset);
        bool LooksLikeCurlSetopt(uint64_t function, uint64_t module = 0);

        bool HasVariadicSpillPrologue(uint64_t function);

        uint32_t RelocatableLength(uint64_t function, uint32_t minBytes);

        size_t FindCurlSetoptCandidates(uint64_t module, uint64_t* out, size_t capacity, bool strict);

        bool CheckBytes(uint64_t base, int offset, const uint8_t* bytes, size_t size, bool upwards = false);
    }
}
