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
        // Image base of the main executable. Only used as the default for the `module` parameters below;
        // nothing writes to it after start-up, so helpers can run on any thread while another thread
        // inspects a different module (eos sdk, uefn engine dll).
        inline uint64_t ImageBase = *(uint64_t*)(__readgsqword(0x60) + 0x10);

        struct Range
        {
            uint8_t* begin = nullptr;
            size_t size = 0;
            explicit operator bool() const { return begin && size; }
        };

        // `module == 0` means the main executable. Header reads are SEH guarded, no caching (no thread_local,
        // which is unusable in a manually mapped image).
        IMAGE_SECTION_HEADER* GetSection(const char* name, uint64_t module = 0);
        Range Text(uint64_t module = 0);
        Range RData(uint64_t module = 0);

        // VirtualQuery based. Committed and executable / readable.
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

        // A string to look for in .rdata. `bytes` includes the terminator.
        struct StringNeedle
        {
            const void* data;
            size_t bytes;
        };

        inline StringNeedle Wide(const wchar_t* s) { return {s, (wcslen(s) + 1) * sizeof(wchar_t)}; }
        inline StringNeedle Narrow(const char* s) { return {s, strlen(s) + 1}; }

        // One .rdata pass per needle, then a single .text pass for all of them. Needles are
        // priority ordered: a hit on needle 0 beats a hit on needle 1 even if it sits later.
        // Every candidate is decoded with Zydis and must be a RIP-relative LEA that lands on the string.
        // Returns the address of the LEA instruction, 0 if nothing was found.
        uint64_t FindFirstStringRef(const StringNeedle* needles, size_t count, uint64_t module = 0);

        uint64_t FindStringRef(const wchar_t* text, uint64_t module = 0);
        uint64_t FindStringRef(const char* text, uint64_t module = 0);

        // Exact start of the function containing `address`, from the .pdata unwind table
        // (chained unwind entries resolved to the primary function). 0 if there is no entry.
        uint64_t FindFunctionStart(uint64_t address, uint64_t module = 0);

        // First 8-byte aligned qword in .rdata equal to `value` (vtable slot lookup).
        uint64_t FindPointerInRData(uint64_t value, uint64_t module = 0);

        // Every 8-byte aligned qword in .rdata equal to `value` (all vtables that carry a function).
        size_t FindPointersInRData(uint64_t value, uint64_t module, uint64_t* out, size_t capacity);

        // `call rel32` sites in the module's .text that target `function`.
        size_t FindCallSites(uint64_t function, uint64_t module, uint64_t* out, size_t capacity);

        // Exact (unmasked) byte search that collects every hit, rarest-byte anchored.
        size_t ScanAll(const uint8_t* base, size_t size, const uint8_t* bytes, size_t length,
                       uint64_t* out, size_t capacity);

        // Zydis helpers. Walk instructions instead of sliding a byte window over code.
        bool FindThisOffsetInGetter(uint64_t function, uint32_t& offset);     // lea rdx, [rcx+off]
        bool AddsOffsetToThis(uint64_t function, uint32_t offset);            // add rcx, off / lea rcx,[rcx+off]
        bool LooksLikeCurlSetopt(uint64_t function, uint64_t module = 0);      // null-checks rcx, returns 43 (CURLE_BAD_FUNCTION_ARGUMENT)

        // First instructions spill edx/r8/r9 into the shadow space ([rsp+10h]/[rsp+18h]/[rsp+20h]), which is
        // what any `f(ptr, int, ...)` variadic does on win64. Matches curl_easy_setopt, but also
        // curl_easy_getinfo / curl_multi_setopt, so it is only a pre-filter.
        bool HasVariadicSpillPrologue(uint64_t function);

        // Number of bytes (whole instructions) that cover at least `minBytes` from `function` and can be
        // moved to a trampoline unchanged: no RIP relative operands, no branches, no calls. 0 if impossible.
        uint32_t RelocatableLength(uint64_t function, uint32_t minBytes);

        // Direct `call rel32` targets in the module's .text that look like variadic-spill function starts
        // (checked against .pdata). Dedupes through a bitmap, so cost is linear in the size of .text.
        // `strict` keeps only functions that also satisfy LooksLikeCurlSetopt.
        size_t FindCurlSetoptCandidates(uint64_t module, uint64_t* out, size_t capacity, bool strict);

        bool CheckBytes(uint64_t base, int offset, const uint8_t* bytes, size_t size, bool upwards = false);
    }
}
