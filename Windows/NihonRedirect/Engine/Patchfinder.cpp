#include "Patchfinder.h"
#include "../ThirdParty/zydis/Zydis.h"

namespace Nihon
{
    namespace PE
    {
        namespace
        {
            uint64_t ResolveModule(uint64_t module)
            {
                return module ? module : ImageBase;
            }

            IMAGE_NT_HEADERS* NtHeaders(uint64_t module)
            {
                auto dos = (IMAGE_DOS_HEADER*)module;
                if (!module || dos->e_magic != IMAGE_DOS_SIGNATURE)
                    return nullptr;

                auto nt = (IMAGE_NT_HEADERS*)(module + dos->e_lfanew);
                return nt->Signature == IMAGE_NT_SIGNATURE ? nt : nullptr;
            }

            // Only plain data in here so it can own the __try block.
            bool FindSection(uint64_t module, const char* name, uint32_t* rva, uint32_t* size)
            {
                __try
                {
                    auto nt = NtHeaders(module);
                    if (!nt)
                        return false;

                    auto section = IMAGE_FIRST_SECTION(nt);
                    for (int i = 0; i < nt->FileHeader.NumberOfSections; i++)
                    {
                        if (strncmp((const char*)section[i].Name, name, 8) == 0)
                        {
                            *rva = section[i].VirtualAddress;
                            *size = section[i].Misc.VirtualSize;
                            return true;
                        }
                    }
                }
                __except (EXCEPTION_EXECUTE_HANDLER)
                {
                }

                return false;
            }

            Range SectionRange(uint64_t module, const char* name)
            {
                module = ResolveModule(module);
                uint32_t rva = 0, size = 0;
                if (!FindSection(module, name, &rva, &size))
                    return {};
                return {(uint8_t*)(module + rva), size};
            }
        }

        IMAGE_SECTION_HEADER* GetSection(const char* name, uint64_t module)
        {
            module = ResolveModule(module);

            __try
            {
                auto nt = NtHeaders(module);
                if (!nt)
                    return nullptr;

                auto section = IMAGE_FIRST_SECTION(nt);
                for (int i = 0; i < nt->FileHeader.NumberOfSections; i++)
                    if (strncmp((const char*)section[i].Name, name, 8) == 0)
                        return section + i;
            }
            __except (EXCEPTION_EXECUTE_HANDLER)
            {
            }

            return nullptr;
        }

        Range Text(uint64_t module)
        {
            return SectionRange(module, ".text");
        }

        Range RData(uint64_t module)
        {
            return SectionRange(module, ".rdata");
        }

        bool IsExecutable(uint64_t address)
        {
            if (!address)
                return false;

            MEMORY_BASIC_INFORMATION info{};
            if (!VirtualQuery((const void*)address, &info, sizeof(info)) || info.State != MEM_COMMIT)
                return false;

            constexpr DWORD executable = PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;
            return (info.Protect & executable) != 0 && (info.Protect & (PAGE_GUARD | PAGE_NOACCESS)) == 0;
        }

        bool IsReadable(const void* address, size_t size)
        {
            if (!address)
                return false;

            auto cursor = (uint64_t)address;
            auto end = cursor + (size ? size : 1);
            while (cursor < end)
            {
                MEMORY_BASIC_INFORMATION info{};
                if (!VirtualQuery((const void*)cursor, &info, sizeof(info)) || info.State != MEM_COMMIT ||
                    (info.Protect & (PAGE_GUARD | PAGE_NOACCESS)) != 0)
                    return false;

                cursor = (uint64_t)info.BaseAddress + info.RegionSize;
            }
            return true;
        }
    }

    namespace Patchfinder
    {
        namespace
        {
            uint8_t ParseNibble(char c)
            {
                if (c >= '0' && c <= '9') return (uint8_t)(c - '0');
                if (c >= 'a' && c <= 'f') return (uint8_t)(c - 'a' + 10);
                if (c >= 'A' && c <= 'F') return (uint8_t)(c - 'A' + 10);
                return 0;
            }

            // Higher = more common in x64 code / strings = worse memchr anchor.
            const uint8_t* ByteCommonness()
            {
                static uint8_t table[256];
                static bool ready = false;
                if (!ready)
                {
                    for (int i = 0; i < 256; i++) table[i] = 20;
                    for (int c = 'a'; c <= 'z'; c++) table[c] = 60;
                    for (int c = 'A'; c <= 'Z'; c++) table[c] = 40;
                    const struct { uint8_t value, score; } hot[] = {
                        {0x00, 255}, {0xCC, 200}, {0x48, 190}, {0xFF, 150}, {0x8B, 150}, {0x89, 150},
                        {0x24, 140}, {0x0F, 110}, {0x83, 110}, {0x41, 110}, {0x4C, 100}, {0xE8, 100},
                        {0x01, 90}, {0x02, 80}, {0x08, 90}, {0x10, 80}, {0x18, 80}, {0x20, 80},
                        {0x40, 90}, {0xC0, 80}, {0x05, 70}, {0x45, 70}, {0x85, 70}, {0xC7, 70}, {0x90, 70}};
                    for (auto& h : hot) table[h.value] = h.score;
                    ready = true;
                }
                return table;
            }

            // Masked search. Picks the rarest literal byte as anchor, memchr's for it, verifies the rest.
            // Calls `onHit(address)` for every match; onHit returns false to stop.
            template <typename Fn>
            bool ScanMasked(const uint8_t* base, size_t size, const uint8_t* bytes, const bool* literal, size_t length, Fn onHit)
            {
                if (!base || length == 0 || size < length)
                    return true;

                const uint8_t* commonness = ByteCommonness();
                size_t anchor = length;
                for (size_t i = 0; i < length; i++)
                    if (literal[i] && (anchor == length || commonness[bytes[i]] < commonness[bytes[anchor]]))
                        anchor = i;

                // all wildcards: every offset matches
                if (anchor == length)
                {
                    for (size_t i = 0; i + length <= size; i++)
                        if (!onHit(base + i))
                            return false;
                    return true;
                }

                const uint8_t anchorByte = bytes[anchor];
                const uint8_t* cursor = base + anchor;
                const uint8_t* end = base + size - (length - anchor) + 1;

                __try
                {
                    while (cursor < end)
                    {
                        cursor = (const uint8_t*)memchr(cursor, anchorByte, (size_t)(end - cursor));
                        if (!cursor)
                            break;

                        const uint8_t* start = cursor - anchor;
                        bool match = true;
                        for (size_t j = 0; j < length; j++)
                        {
                            if (literal[j] && start[j] != bytes[j])
                            {
                                match = false;
                                break;
                            }
                        }

                        if (match && !onHit(start))
                            return false;
                        cursor++;
                    }
                }
                __except (EXCEPTION_EXECUTE_HANDLER)
                {
                }

                return true;
            }

            // Decoder init is a few stores, so it lives on the stack. thread_local is avoided on purpose.
            bool Decode(uint64_t address, ZydisDecodedInstruction& insn, ZydisDecodedOperand* operands)
            {
                ZydisDecoder decoder;
                if (!ZYAN_SUCCESS(ZydisDecoderInit(&decoder, ZYDIS_MACHINE_MODE_LONG_64, ZYDIS_STACK_WIDTH_64)))
                    return false;

                __try
                {
                    return ZYAN_SUCCESS(ZydisDecoderDecodeFull(&decoder, (const void*)address, 15, &insn, operands));
                }
                __except (EXCEPTION_EXECUTE_HANDLER)
                {
                    return false;
                }
            }

            struct RuntimeFunction
            {
                uint32_t begin;
                uint32_t end;
                uint32_t unwind;
            };

            constexpr uint8_t UnwindFlagChained = 0x4;
            constexpr size_t MaxStringTargets = 32;
        }

        Pattern::Pattern(std::string_view text)
        {
            size_t cursor = 0;
            while (cursor < text.size())
            {
                size_t spacePos = text.find(' ', cursor);
                std::string_view token = spacePos == std::string_view::npos
                                              ? text.substr(cursor)
                                              : text.substr(cursor, spacePos - cursor);

                if (token == "?" || token == "??")
                {
                    bytes.push_back(0);
                    enabled.push_back(false);
                }
                else if (token.size() == 2)
                {
                    bytes.push_back((uint8_t)((ParseNibble(token[0]) << 4) | ParseNibble(token[1])));
                    enabled.push_back(true);
                }

                if (spacePos == std::string_view::npos)
                    break;
                cursor = spacePos + 1;
            }
        }

        uint64_t Pattern::Scan(const uint8_t* base, size_t size) const
        {
            if (bytes.empty())
                return 0;

            // vector<bool> is bit packed, expand once for the hot loop
            std::vector<uint8_t> literal(bytes.size());
            for (size_t i = 0; i < bytes.size(); i++)
                literal[i] = enabled[i] ? 1 : 0;

            uint64_t found = 0;
            ScanMasked(base, size, bytes.data(), (const bool*)literal.data(), bytes.size(),
                       [&](const uint8_t* hit) { found = (uint64_t)hit; return false; });
            return found;
        }

        uint64_t Pattern::Scan(uint64_t module, bool inRData) const
        {
            auto range = inRData ? PE::RData(module) : PE::Text(module);
            if (!range)
                return 0;
            return Scan(range.begin, range.size);
        }

        uint64_t Pattern::Scan(bool inRData) const
        {
            return Scan((uint64_t)0, inRData);
        }

        size_t ScanAll(const uint8_t* base, size_t size, const uint8_t* bytes, size_t length, uint64_t* out, size_t capacity)
        {
            std::vector<uint8_t> literal(length, 1);
            size_t count = 0;
            ScanMasked(base, size, bytes, (const bool*)literal.data(), length,
                       [&](const uint8_t* hit)
                       {
                           if (count < capacity)
                               out[count] = (uint64_t)hit;
                           count++;
                           return count < capacity;
                       });
            return count < capacity ? count : capacity;
        }

        namespace
        {
            struct StringTarget
            {
                uint64_t address;
                size_t needle;
            };

            // Kept free of C++ objects with destructors so it can own the __try block.
            void ScanTextForStringRefs(const uint8_t* code, size_t codeSize, uint64_t rdataLow, uint64_t rdataHigh,
                                       const StringTarget* targets, size_t targetCount, uint64_t* bestPerNeedle)
            {
                __try
                {
                    const uint8_t* cursor = code + 1;
                    const uint8_t* end = code + codeSize - 7;

                    while (cursor < end)
                    {
                        cursor = (const uint8_t*)memchr(cursor, 0x8d, (size_t)(end - cursor));
                        if (!cursor)
                            break;

                        // lea r64, [rip+disp32]: REX.W (0x48/0x4c) 8D /r with mod=00 rm=101
                        if ((cursor[-1] & 0xfb) == 0x48 && (cursor[1] & 0xc7) == 0x05)
                        {
                            uint64_t target = (uint64_t)(cursor + 6) + (int64_t) * (const int32_t*)(cursor + 2);
                            if (target >= rdataLow && target < rdataHigh)
                            {
                                for (size_t t = 0; t < targetCount; t++)
                                {
                                    if (targets[t].address != target)
                                        continue;

                                    ZydisDecodedInstruction insn;
                                    ZydisDecodedOperand ops[ZYDIS_MAX_OPERAND_COUNT];
                                    uint64_t at = (uint64_t)(cursor - 1);
                                    uint64_t resolved = 0;

                                    if (Decode(at, insn, ops) && insn.mnemonic == ZYDIS_MNEMONIC_LEA &&
                                        ops[1].type == ZYDIS_OPERAND_TYPE_MEMORY && ops[1].mem.base == ZYDIS_REGISTER_RIP &&
                                        ZYAN_SUCCESS(ZydisCalcAbsoluteAddress(&insn, &ops[1], at, &resolved)) && resolved == target)
                                    {
                                        size_t needle = targets[t].needle;
                                        if (!bestPerNeedle[needle])
                                            bestPerNeedle[needle] = at;
                                        if (needle == 0)
                                            return;
                                    }
                                    break;
                                }
                            }
                        }
                        cursor++;
                    }
                }
                __except (EXCEPTION_EXECUTE_HANDLER)
                {
                }
            }
        }

        uint64_t FindFirstStringRef(const StringNeedle* needles, size_t count, uint64_t module)
        {
            constexpr size_t MaxNeedles = 8;
            auto text = PE::Text(module);
            auto rdata = PE::RData(module);
            if (!text || !rdata || !needles || count == 0 || count > MaxNeedles)
                return 0;

            StringTarget targets[MaxStringTargets];
            size_t targetCount = 0;

            for (size_t n = 0; n < count && targetCount < MaxStringTargets; n++)
            {
                std::vector<uint8_t> literal(needles[n].bytes, 1);
                ScanMasked(rdata.begin, rdata.size, (const uint8_t*)needles[n].data, (const bool*)literal.data(), needles[n].bytes,
                           [&](const uint8_t* hit)
                           {
                               targets[targetCount++] = {(uint64_t)hit, n};
                               return targetCount < MaxStringTargets;
                           });
            }

            // string not mapped (yet): skip the expensive .text pass entirely
            if (targetCount == 0)
                return 0;

            uint64_t best[MaxNeedles] = {};
            uint64_t rdataLow = (uint64_t)rdata.begin;
            ScanTextForStringRefs(text.begin, text.size, rdataLow, rdataLow + rdata.size, targets, targetCount, best);

            for (size_t n = 0; n < count; n++)
                if (best[n])
                    return best[n];

            return 0;
        }

        uint64_t FindStringRef(const wchar_t* text, uint64_t module)
        {
            StringNeedle needle = Wide(text);
            return FindFirstStringRef(&needle, 1, module);
        }

        uint64_t FindStringRef(const char* text, uint64_t module)
        {
            StringNeedle needle = Narrow(text);
            return FindFirstStringRef(&needle, 1, module);
        }

        namespace
        {
            // Primary .pdata entry containing `address`, chained entries resolved. Plain data only.
            bool FindFunctionRange(uint64_t address, uint64_t module, uint64_t* begin, uint64_t* end)
            {
                if (!module)
                    module = PE::ImageBase;

                __try
                {
                    auto dos = (IMAGE_DOS_HEADER*)module;
                    if (!module || dos->e_magic != IMAGE_DOS_SIGNATURE)
                        return false;

                    auto nt = (IMAGE_NT_HEADERS*)(module + dos->e_lfanew);
                    if (nt->Signature != IMAGE_NT_SIGNATURE)
                        return false;

                    auto& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXCEPTION];
                    if (!dir.VirtualAddress || dir.Size < sizeof(RuntimeFunction) || address < module)
                        return false;

                    auto table = (const RuntimeFunction*)(module + dir.VirtualAddress);
                    size_t count = dir.Size / sizeof(RuntimeFunction);
                    uint64_t rva64 = address - module;
                    if (rva64 > 0xffffffffull)
                        return false;
                    uint32_t rva = (uint32_t)rva64;

                    size_t low = 0, high = count;
                    const RuntimeFunction* entry = nullptr;
                    while (low < high)
                    {
                        size_t mid = low + (high - low) / 2;
                        if (rva < table[mid].begin)
                            high = mid;
                        else if (rva >= table[mid].end)
                            low = mid + 1;
                        else
                        {
                            entry = table + mid;
                            break;
                        }
                    }

                    if (!entry)
                        return false;

                    // cold/split parts chain to their parent: follow to the primary entry
                    for (int depth = 0; depth < 8; depth++)
                    {
                        auto unwind = (const uint8_t*)(module + (entry->unwind & ~1u));
                        if (!((unwind[0] >> 3) & UnwindFlagChained))
                            break;
                        size_t codeSlots = (size_t)(unwind[2] + 1) & ~(size_t)1;
                        entry = (const RuntimeFunction*)(unwind + 4 + codeSlots * 2);
                    }

                    *begin = module + entry->begin;
                    *end = module + entry->end;
                    return true;
                }
                __except (EXCEPTION_EXECUTE_HANDLER)
                {
                    return false;
                }
            }
        }

        uint64_t FindFunctionStart(uint64_t address, uint64_t module)
        {
            uint64_t begin = 0, end = 0;
            return FindFunctionRange(address, module, &begin, &end) ? begin : 0;
        }

        uint64_t FindPointerInRData(uint64_t value, uint64_t module)
        {
            auto rdata = PE::RData(module);
            if (!rdata)
                return 0;

            auto qwords = (const uint64_t*)(((uint64_t)rdata.begin + 7) & ~7ull);
            size_t count = (size_t)((rdata.begin + rdata.size) - (const uint8_t*)qwords) / 8;

            __try
            {
                for (size_t i = 0; i < count; i++)
                    if (qwords[i] == value)
                        return (uint64_t)(qwords + i);
            }
            __except (EXCEPTION_EXECUTE_HANDLER)
            {
            }

            return 0;
        }

        size_t FindPointersInRData(uint64_t value, uint64_t module, uint64_t* out, size_t capacity)
        {
            auto rdata = PE::RData(module);
            if (!rdata || !out)
                return 0;

            auto qwords = (const uint64_t*)(((uint64_t)rdata.begin + 7) & ~7ull);
            size_t total = (size_t)((rdata.begin + rdata.size) - (const uint8_t*)qwords) / 8;
            size_t count = 0;

            __try
            {
                for (size_t i = 0; i < total && count < capacity; i++)
                    if (qwords[i] == value)
                        out[count++] = (uint64_t)(qwords + i);
            }
            __except (EXCEPTION_EXECUTE_HANDLER)
            {
            }

            return count;
        }

        size_t FindCallSites(uint64_t function, uint64_t module, uint64_t* out, size_t capacity)
        {
            auto text = PE::Text(module);
            if (!text || !out || text.size < 8)
                return 0;

            size_t count = 0;
            __try
            {
                const uint8_t* cursor = text.begin;
                const uint8_t* end = text.begin + text.size - 5;
                while (cursor < end && count < capacity)
                {
                    cursor = (const uint8_t*)memchr(cursor, 0xe8, (size_t)(end - cursor));
                    if (!cursor)
                        break;

                    if ((uint64_t)(cursor + 5 + *(const int32_t*)(cursor + 1)) == function)
                        out[count++] = (uint64_t)cursor;
                    cursor++;
                }
            }
            __except (EXCEPTION_EXECUTE_HANDLER)
            {
            }

            return count;
        }

        bool FindThisOffsetInGetter(uint64_t function, uint32_t& offset)
        {
            uint64_t cursor = function;
            for (int i = 0; i < 16; i++)
            {
                ZydisDecodedInstruction insn;
                ZydisDecodedOperand ops[ZYDIS_MAX_OPERAND_COUNT];
                if (!Decode(cursor, insn, ops))
                    return false;

                if (insn.mnemonic == ZYDIS_MNEMONIC_LEA && ops[0].type == ZYDIS_OPERAND_TYPE_REGISTER &&
                    ops[0].reg.value == ZYDIS_REGISTER_RDX && ops[1].type == ZYDIS_OPERAND_TYPE_MEMORY &&
                    ops[1].mem.base == ZYDIS_REGISTER_RCX && ops[1].mem.index == ZYDIS_REGISTER_NONE &&
                    ops[1].mem.disp.value > 0)
                {
                    offset = (uint32_t)ops[1].mem.disp.value;
                    return true;
                }

                if (insn.mnemonic == ZYDIS_MNEMONIC_RET || insn.mnemonic == ZYDIS_MNEMONIC_JMP)
                    return false;
                cursor += insn.length;
            }
            return false;
        }

        bool AddsOffsetToThis(uint64_t function, uint32_t offset)
        {
            uint64_t cursor = function;
            for (int i = 0; i < 12; i++)
            {
                ZydisDecodedInstruction insn;
                ZydisDecodedOperand ops[ZYDIS_MAX_OPERAND_COUNT];
                if (!Decode(cursor, insn, ops))
                    return false;

                if (insn.mnemonic == ZYDIS_MNEMONIC_ADD && ops[0].type == ZYDIS_OPERAND_TYPE_REGISTER &&
                    ops[0].reg.value == ZYDIS_REGISTER_RCX && ops[1].type == ZYDIS_OPERAND_TYPE_IMMEDIATE &&
                    (uint32_t)ops[1].imm.value.u == offset)
                    return true;

                if (insn.mnemonic == ZYDIS_MNEMONIC_LEA && ops[0].type == ZYDIS_OPERAND_TYPE_REGISTER &&
                    ops[0].reg.value == ZYDIS_REGISTER_RCX && ops[1].type == ZYDIS_OPERAND_TYPE_MEMORY &&
                    ops[1].mem.base == ZYDIS_REGISTER_RCX && ops[1].mem.index == ZYDIS_REGISTER_NONE &&
                    (uint32_t)ops[1].mem.disp.value == offset)
                    return true;

                if (insn.mnemonic == ZYDIS_MNEMONIC_RET || insn.mnemonic == ZYDIS_MNEMONIC_JMP)
                    return false;
                cursor += insn.length;
            }
            return false;
        }

        bool LooksLikeCurlSetopt(uint64_t function, uint64_t module)
        {
            bool nullChecksHandle = false;
            bool returnsBadArgument = false;

            // The CURLE_BAD_FUNCTION_ARGUMENT block is usually laid out after the first ret, so the sweep covers the
            // whole function (bounded by .pdata) instead of stopping there.
            uint64_t begin = 0, end = 0;
            if (!FindFunctionRange(function, module, &begin, &end) || begin != function || end <= begin)
                return false;

            uint64_t cursor = function;
            for (int i = 0; i < 96 && cursor < end; i++)
            {
                ZydisDecodedInstruction insn;
                ZydisDecodedOperand ops[ZYDIS_MAX_OPERAND_COUNT];
                if (!Decode(cursor, insn, ops))
                    break;

                if ((insn.mnemonic == ZYDIS_MNEMONIC_TEST && ops[0].type == ZYDIS_OPERAND_TYPE_REGISTER &&
                     ops[1].type == ZYDIS_OPERAND_TYPE_REGISTER && ops[0].reg.value == ZYDIS_REGISTER_RCX &&
                     ops[1].reg.value == ZYDIS_REGISTER_RCX) ||
                    (insn.mnemonic == ZYDIS_MNEMONIC_CMP && ops[0].type == ZYDIS_OPERAND_TYPE_REGISTER &&
                     ops[0].reg.value == ZYDIS_REGISTER_RCX && ops[1].type == ZYDIS_OPERAND_TYPE_IMMEDIATE &&
                     ops[1].imm.value.u == 0))
                    nullChecksHandle = true;

                // CURLE_BAD_FUNCTION_ARGUMENT (MSVC also emits `lea eax, [rcx+2Bh]` after `test rcx, rcx`)
                if ((insn.mnemonic == ZYDIS_MNEMONIC_MOV && ops[0].type == ZYDIS_OPERAND_TYPE_REGISTER &&
                     ops[1].type == ZYDIS_OPERAND_TYPE_IMMEDIATE && ops[1].imm.value.u == 43) ||
                    (insn.mnemonic == ZYDIS_MNEMONIC_LEA && ops[0].type == ZYDIS_OPERAND_TYPE_REGISTER &&
                     ops[1].type == ZYDIS_OPERAND_TYPE_MEMORY && ops[1].mem.base == ZYDIS_REGISTER_RCX &&
                     ops[1].mem.index == ZYDIS_REGISTER_NONE && ops[1].mem.disp.value == 43))
                    returnsBadArgument = true;

                if (nullChecksHandle && returnsBadArgument)
                    return true;

                // padding between functions
                if (insn.mnemonic == ZYDIS_MNEMONIC_INT3)
                    break;
                cursor += insn.length;
            }

            return nullChecksHandle && returnsBadArgument;
        }

        bool HasVariadicSpillPrologue(uint64_t function)
        {
            bool spilledEdx = false, spilledR8 = false, spilledR9 = false;
            uint64_t cursor = function;

            for (int i = 0; i < 6; i++)
            {
                ZydisDecodedInstruction insn;
                ZydisDecodedOperand ops[ZYDIS_MAX_OPERAND_COUNT];
                if (!Decode(cursor, insn, ops))
                    return false;

                // mov [rsp+disp], reg
                if (insn.mnemonic != ZYDIS_MNEMONIC_MOV || ops[0].type != ZYDIS_OPERAND_TYPE_MEMORY ||
                    ops[0].mem.base != ZYDIS_REGISTER_RSP || ops[0].mem.index != ZYDIS_REGISTER_NONE ||
                    ops[1].type != ZYDIS_OPERAND_TYPE_REGISTER)
                    break;

                auto reg = ops[1].reg.value;
                auto disp = ops[0].mem.disp.value;

                if (disp == 0x10 && reg == ZYDIS_REGISTER_EDX)
                    spilledEdx = true;
                else if (disp == 0x18 && reg == ZYDIS_REGISTER_R8)
                    spilledR8 = true;
                else if (disp == 0x20 && reg == ZYDIS_REGISTER_R9)
                    spilledR9 = true;
                else
                    break;

                cursor += insn.length;
            }

            return spilledEdx && spilledR8 && spilledR9;
        }

        uint32_t RelocatableLength(uint64_t function, uint32_t minBytes)
        {
            uint32_t total = 0;

            while (total < minBytes)
            {
                ZydisDecodedInstruction insn;
                ZydisDecodedOperand ops[ZYDIS_MAX_OPERAND_COUNT];
                if (!Decode(function + total, insn, ops))
                    return 0;

                // RIP relative operands and relative branches change meaning once moved
                if (insn.attributes & ZYDIS_ATTRIB_IS_RELATIVE)
                    return 0;

                // control flow inside the stolen bytes would also make the split point unsafe
                if (insn.meta.category == ZYDIS_CATEGORY_CALL || insn.meta.category == ZYDIS_CATEGORY_RET ||
                    insn.meta.category == ZYDIS_CATEGORY_COND_BR || insn.meta.category == ZYDIS_CATEGORY_UNCOND_BR ||
                    insn.mnemonic == ZYDIS_MNEMONIC_INT3)
                    return 0;

                total += insn.length;
            }

            return total;
        }

        namespace
        {
            // 89 54 24 10 (mov [rsp+10h], edx) and 4C 89 44 24 18 (mov [rsp+18h], r8) near the start. Cheap enough
            // to run on every distinct call target before Zydis gets involved.
            bool QuickSpillCheck(const uint8_t* p)
            {
                bool edx = false, r8 = false;
                for (int i = 0; i <= 12; i++)
                {
                    if (p[i] == 0x89 && p[i + 1] == 0x54 && p[i + 2] == 0x24 && p[i + 3] == 0x10)
                        edx = true;
                    if (p[i] == 0x4c && p[i + 1] == 0x89 && p[i + 2] == 0x44 && p[i + 3] == 0x24 && p[i + 4] == 0x18)
                        r8 = true;
                }
                return edx && r8;
            }

            bool AddUnique(uint64_t* out, size_t& count, size_t capacity, uint64_t value)
            {
                for (size_t i = 0; i < count; i++)
                    if (out[i] == value)
                        return true;
                if (count >= capacity)
                    return false;
                out[count++] = value;
                return true;
            }

            // Plain data only, owns the __try. `seen` is a bitmap over .text, one bit per byte.
            void CollectCallTargets(const uint8_t* text, size_t size, uint8_t* seen, uint64_t* candidates, size_t& candidateCount,
                                    size_t candidateCapacity)
            {
                __try
                {
                    if (size < 32)
                        return;

                    const uint8_t* cursor = text;
                    const uint8_t* end = text + size - 5;

                    while (cursor < end)
                    {
                        cursor = (const uint8_t*)memchr(cursor, 0xe8, (size_t)(end - cursor));
                        if (!cursor)
                            break;

                        const uint8_t* target = cursor + 5 + *(const int32_t*)(cursor + 1);
                        cursor++;

                        if (target < text || target + 24 > text + size)
                            continue;

                        size_t index = (size_t)(target - text);
                        if (seen[index >> 3] & (1u << (index & 7)))
                            continue;
                        seen[index >> 3] |= (uint8_t)(1u << (index & 7));

                        if (QuickSpillCheck(target) && candidateCount < candidateCapacity)
                            candidates[candidateCount++] = (uint64_t)target;
                    }
                }
                __except (EXCEPTION_EXECUTE_HANDLER)
                {
                }
            }
        }

        size_t FindCurlSetoptCandidates(uint64_t module, uint64_t* out, size_t capacity, bool strict)
        {
            auto text = PE::Text(module);
            if (!text || !out || capacity == 0)
                return 0;

            constexpr size_t RawCapacity = 512;
            uint64_t raw[RawCapacity];
            size_t rawCount = 0;

            size_t bitmapBytes = (text.size + 7) / 8;
            uint8_t* seen = (uint8_t*)VirtualAlloc(nullptr, bitmapBytes, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
            if (seen)
            {
                CollectCallTargets(text.begin, text.size, seen, raw, rawCount, RawCapacity);
                VirtualFree(seen, 0, MEM_RELEASE);
            }

            size_t count = 0;
            for (size_t i = 0; i < rawCount; i++)
            {
                uint64_t function = raw[i];
                if (FindFunctionStart(function, module) != function || !HasVariadicSpillPrologue(function))
                    continue;
                if (strict && !LooksLikeCurlSetopt(function, module))
                    continue;
                AddUnique(out, count, capacity, function);
            }

            // Nothing is calling it directly (thunked or LTCG'd call sites): look for the spill sequence itself,
            // but only accept hits that resolve to an exact function start through .pdata.
            if (count == 0)
            {
                static const uint8_t spill[] = {0x89, 0x54, 0x24, 0x10, 0x4c, 0x89, 0x44, 0x24, 0x18};
                uint64_t hits[RawCapacity];
                size_t hitCount = ScanAll(text.begin, text.size, spill, sizeof(spill), hits, RawCapacity);

                for (size_t i = 0; i < hitCount; i++)
                {
                    uint64_t function = FindFunctionStart(hits[i], module);
                    if (!function || hits[i] - function > 8 || !HasVariadicSpillPrologue(function))
                        continue;
                    if (strict && !LooksLikeCurlSetopt(function, module))
                        continue;
                    AddUnique(out, count, capacity, function);
                }
            }

            return count;
        }

        bool CheckBytes(uint64_t base, int offset, const uint8_t* bytes, size_t size, bool upwards)
        {
            auto p = (uint8_t*)(upwards ? base - offset : base + offset);
            for (size_t i = 0; i < size; i++)
                if (p[i] != bytes[i])
                    return false;
            return true;
        }
    }
}
