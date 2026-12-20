#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string_view>
#include <vector>

namespace Nihon
{
    namespace Elf
    {
        struct Range
        {
            const uint8_t* begin = nullptr;
            size_t size = 0;
            explicit operator bool() const { return begin && size; }
        };

        struct ModuleInfo
        {
            static constexpr size_t MaxSegments = 16;

            uintptr_t base = 0;
            char name[512] = {};

            Range execSegments[MaxSegments]{};
            size_t execCount = 0;

            Range roSegments[MaxSegments]{};
            size_t roCount = 0;

            Range relroSegments[MaxSegments]{};
            size_t relroCount = 0;

            const uint8_t* ehFrameHdr = nullptr;
            size_t ehFrameHdrSize = 0;

            explicit operator bool() const { return base != 0 && execCount > 0; }
        };

        // Finds a loaded ELF shared library matching any candidate substring (e.g. "libUnreal.so", "libUE4.so").
        bool FindModule(const char* nameSubstring, ModuleInfo& out);
        bool FindFirstModule(const char* const* candidates, size_t count, ModuleInfo& out);

        // Safe /proc/self/maps-backed memory probing (handles ARM64 MTE/TBI tagged pointers).
        bool IsExecutable(uintptr_t address);
        bool IsReadable(const void* address, size_t size);
        void RefreshMemoryMap();
    }

    namespace Patchfinder
    {
        struct Pattern
        {
            std::vector<uint8_t> bytes;
            std::vector<bool> enabled;

            explicit Pattern(std::string_view text);
            uint64_t Scan(const uint8_t* base, size_t size) const;
            uint64_t Scan(const Elf::ModuleInfo& mod, bool inRoData = false) const;
        };

        struct StringNeedle
        {
            const void* data;
            size_t bytes;
        };

        inline StringNeedle Wide16(const char16_t* s)
        {
            size_t len = 0;
            while (s[len])
                len++;
            return {s, (len + 1) * sizeof(char16_t)};
        }

        inline StringNeedle Narrow(const char* s)
        {
            return {s, std::strlen(s) + 1};
        }

        // Priority-ordered string reference search across the module's read-only segments,
        // decoded via ARM64 ADRP+ADD / ADRP+LDR / ADR instructions in executable segments.
        uint64_t FindFirstStringRef(const StringNeedle* needles, size_t count, const Elf::ModuleInfo& mod);
        uint64_t FindStringRef(const char16_t* text, const Elf::ModuleInfo& mod);
        uint64_t FindStringRef(const char* text, const Elf::ModuleInfo& mod);

        // Exact function start and range via PT_GNU_EH_FRAME (.eh_frame_hdr/.eh_frame), with
        // ARM64 prologue scan fallback.
        bool FindFunctionRange(uint64_t address, const Elf::ModuleInfo& mod, uint64_t& begin, uint64_t& end);
        uint64_t FindFunctionStart(uint64_t address, const Elf::ModuleInfo& mod);

        // Searches .data.rel.ro / .rodata / .data for 64-bit pointer slots equal to `value`.
        uint64_t FindPointerInRelro(uint64_t value, const Elf::ModuleInfo& mod);
        size_t FindPointersInRelro(uint64_t value, const Elf::ModuleInfo& mod, uint64_t* out, size_t capacity);

        // Given a pointer to a vtable slot inside a vtable, walks backward to slot 0 (base of vtable).
        void** FindVTableStart(uint64_t slotAddress, const Elf::ModuleInfo& mod);

        // Finds direct `BL function` (and `BL thunk -> B function`) call sites across the module's text.
        size_t FindCallSites(uint64_t function, const Elf::ModuleInfo& mod, uint64_t* out, size_t capacity);

        // ARM64 instruction analysis helpers (analogous to NihonRedirect's Zydis helpers).
        // Getter: `add x0, x0, #off; ret` or `add x1, x0, #off` / `ldr ..., [x0, #off]`.
        bool FindThisOffsetInGetter(uint64_t function, uint32_t& offset);
        // Setter: adds `offset` to `x0` (`this`) and is not a trivial getter.
        bool AddsOffsetToThis(uint64_t function, uint32_t offset);
        // Checks whether `function` null-checks x0 and returns CURLE_BAD_FUNCTION_ARGUMENT (43).
        bool LooksLikeCurlSetopt(uint64_t function, const Elf::ModuleInfo& mod);

        // Finds curl_easy_setopt candidates in stripped ARM64 ELF binaries via CURLOPT_URL (10002)
        // call sites + CURLE_BAD_FUNCTION_ARGUMENT (43) / variadic spill verification.
        size_t FindCurlSetoptCandidates(const Elf::ModuleInfo& mod, uint64_t* out, size_t capacity, bool strict);

        size_t ScanAll(const uint8_t* base, size_t size, const uint8_t* bytes, size_t length,
                       uint64_t* out, size_t capacity);
    }
}
