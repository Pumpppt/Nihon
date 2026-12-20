#include "Patchfinder.h"
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <link.h>
#include <mutex>

namespace Nihon
{
    namespace Elf
    {
        namespace
        {
            struct MapEntry
            {
                uintptr_t start;
                uintptr_t end;
                bool read;
                bool write;
                bool exec;
            };

            std::mutex g_mapsMutex;
            std::vector<MapEntry> g_maps;

            uintptr_t UntagPtr(uintptr_t ptr)
            {
                // Android 11+ ARM64 MTE/TBI can place tags in bits [63:56]
                return ptr & 0x00FFFFFFFFFFFFFFULL;
            }

            void LoadMapsLocked()
            {
                g_maps.clear();
                FILE* fp = fopen("/proc/self/maps", "r");
                if (!fp)
                    return;

                char line[512];
                while (fgets(line, sizeof(line), fp))
                {
                    uintptr_t start = 0, end = 0;
                    char perms[8]{};
                    if (sscanf(line, "%lx-%lx %7s", &start, &end, perms) == 3)
                    {
                        g_maps.push_back({
                            start,
                            end,
                            perms[0] == 'r',
                            perms[1] == 'w',
                            perms[2] == 'x'
                        });
                    }
                }
                fclose(fp);
            }

            bool CheckRange(uintptr_t addr, size_t size, bool needExec)
            {
                uintptr_t start = UntagPtr(addr);
                if (start < 0x10000)
                    return false;
                if (size == 0)
                    size = 1;
                uintptr_t end = start + size;
                if (end < start)
                    return false;

                std::lock_guard<std::mutex> lock(g_mapsMutex);
                auto query = [&]() -> bool
                {
                    uintptr_t cursor = start;
                    while (cursor < end)
                    {
                        auto it = std::upper_bound(
                            g_maps.begin(), g_maps.end(), cursor,
                            [](uintptr_t val, const MapEntry& e) { return val < e.end; });
                        if (it == g_maps.end() || cursor < it->start)
                            return false;
                        if (needExec ? !it->exec : !it->read)
                            return false;
                        cursor = it->end;
                    }
                    return true;
                };

                if (!g_maps.empty() && query())
                    return true;

                LoadMapsLocked();
                return query();
            }

            struct PhdrSearchCtx
            {
                const char* needle;
                ModuleInfo* out;
                bool found;
            };

            void AddSegment(Range* arr, size_t& count, const uint8_t* begin, size_t size)
            {
                if (!begin || !size || count >= ModuleInfo::MaxSegments)
                    return;
                for (size_t i = 0; i < count; i++)
                {
                    if (arr[i].begin == begin && arr[i].size == size)
                        return;
                }
                arr[count++] = {begin, size};
            }

            int PhdrCallback(struct dl_phdr_info* info, size_t, void* data)
            {
                auto* ctx = static_cast<PhdrSearchCtx*>(data);
                if (!info->dlpi_name || !info->dlpi_name[0])
                    return 0;

                // Match basename or substring
                if (!strstr(info->dlpi_name, ctx->needle))
                    return 0;

                ModuleInfo& m = *ctx->out;
                m = {};
                m.base = (uintptr_t)info->dlpi_addr;
                snprintf(m.name, sizeof(m.name), "%s", info->dlpi_name);

                for (ElfW(Half) i = 0; i < info->dlpi_phnum; i++)
                {
                    const ElfW(Phdr)& ph = info->dlpi_phdr[i];
                    if (ph.p_type == PT_LOAD && ph.p_memsz > 0)
                    {
                        const uint8_t* segStart = (const uint8_t*)(info->dlpi_addr + ph.p_vaddr);
                        size_t segSize = (size_t)ph.p_memsz;

                        if (ph.p_flags & PF_X)
                            AddSegment(m.execSegments, m.execCount, segStart, segSize);

                        if ((ph.p_flags & PF_R) && !(ph.p_flags & PF_W))
                        {
                            if (!(ph.p_flags & PF_X))
                                AddSegment(m.roSegments, m.roCount, segStart, segSize);
                        }

                        if ((ph.p_flags & PF_R) && !(ph.p_flags & PF_X))
                            AddSegment(m.relroSegments, m.relroCount, segStart, segSize);
                    }
                    else if (ph.p_type == PT_GNU_RELRO && ph.p_memsz > 0)
                    {
                        const uint8_t* segStart = (const uint8_t*)(info->dlpi_addr + ph.p_vaddr);
                        // Prefer RELRO first in relroSegments
                        if (m.relroCount < ModuleInfo::MaxSegments)
                        {
                            for (size_t k = m.relroCount; k > 0; k--)
                                m.relroSegments[k] = m.relroSegments[k - 1];
                            m.relroSegments[0] = {segStart, (size_t)ph.p_memsz};
                            m.relroCount++;
                        }
                    }
                    else if (ph.p_type == PT_GNU_EH_FRAME && ph.p_memsz > 0)
                    {
                        m.ehFrameHdr = (const uint8_t*)(info->dlpi_addr + ph.p_vaddr);
                        m.ehFrameHdrSize = (size_t)ph.p_memsz;
                    }
                }

                // Fallback for older gold-linked libs where .rodata shares the PF_R|PF_X PT_LOAD
                if (m.roCount == 0)
                {
                    for (size_t i = 0; i < m.execCount; i++)
                        AddSegment(m.roSegments, m.roCount, m.execSegments[i].begin, m.execSegments[i].size);
                }

                ctx->found = m.execCount > 0;
                return ctx->found ? 1 : 0;
            }
        }

        bool FindModule(const char* nameSubstring, ModuleInfo& out)
        {
            if (!nameSubstring || !*nameSubstring)
                return false;
            PhdrSearchCtx ctx{nameSubstring, &out, false};
            dl_iterate_phdr(PhdrCallback, &ctx);
            return ctx.found;
        }

        bool FindFirstModule(const char* const* candidates, size_t count, ModuleInfo& out)
        {
            for (size_t i = 0; i < count; i++)
            {
                if (FindModule(candidates[i], out))
                    return true;
            }
            return false;
        }

        bool IsExecutable(uintptr_t address)
        {
            return CheckRange(address, 4, true);
        }

        bool IsReadable(const void* address, size_t size)
        {
            if (!address)
                return false;
            return CheckRange((uintptr_t)address, size, false);
        }

        void RefreshMemoryMap()
        {
            std::lock_guard<std::mutex> lock(g_mapsMutex);
            LoadMapsLocked();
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

            const uint8_t* ByteCommonness()
            {
                static uint8_t table[256];
                static bool ready = false;
                if (!ready)
                {
                    for (int i = 0; i < 256; i++) table[i] = 20;
                    for (int c = 'a'; c <= 'z'; c++) table[c] = 60;
                    for (int c = 'A'; c <= 'Z'; c++) table[c] = 40;
                    table[0x00] = 255;
                    table[0xFF] = 180;
                    table[0xAA] = 120;
                    table[0x91] = 120;
                    table[0x94] = 120;
                    table[0xF9] = 120;
                    table[0xD6] = 100;
                    ready = true;
                }
                return table;
            }

            template <typename Fn>
            bool ScanMasked(const uint8_t* base, size_t size, const uint8_t* bytes, const uint8_t* literal, size_t length, Fn onHit)
            {
                if (!base || length == 0 || size < length)
                    return true;

                const uint8_t* commonness = ByteCommonness();
                size_t anchor = length;
                for (size_t i = 0; i < length; i++)
                {
                    if (literal[i] && (anchor == length || commonness[bytes[i]] < commonness[bytes[anchor]]))
                        anchor = i;
                }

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

                return true;
            }

            // ---- ARM64 Instruction Decoding Helpers ---------------------------------------------
            inline int64_t SignExtend(uint64_t val, int bits)
            {
                uint64_t mask = 1ULL << (bits - 1);
                return (int64_t)((val ^ mask) - mask);
            }

            inline bool IsAdrp(uint32_t insn, uint32_t& rd, int64_t& immPage)
            {
                if ((insn & 0x9F000000u) != 0x90000000u)
                    return false;
                rd = insn & 0x1Fu;
                uint64_t immlo = (insn >> 29) & 0x3u;
                uint64_t immhi = (insn >> 5) & 0x7FFFFu;
                immPage = SignExtend((immhi << 2) | immlo, 21) << 12;
                return true;
            }

            inline bool IsAdr(uint32_t insn, uint32_t& rd, int64_t& imm)
            {
                if ((insn & 0x9F000000u) != 0x10000000u)
                    return false;
                rd = insn & 0x1Fu;
                uint64_t immlo = (insn >> 29) & 0x3u;
                uint64_t immhi = (insn >> 5) & 0x7FFFFu;
                imm = SignExtend((immhi << 2) | immlo, 21);
                return true;
            }

            inline bool IsAddImm64(uint32_t insn, uint32_t& rd, uint32_t& rn, uint32_t& imm)
            {
                if ((insn & 0xFF800000u) != 0x91000000u)
                    return false;
                rd = insn & 0x1Fu;
                rn = (insn >> 5) & 0x1Fu;
                uint32_t imm12 = (insn >> 10) & 0xFFFu;
                uint32_t shift = (insn >> 22) & 1u;
                imm = shift ? (imm12 << 12) : imm12;
                return true;
            }

            inline bool IsLdrImm64(uint32_t insn, uint32_t& rt, uint32_t& rn, uint32_t& imm)
            {
                if ((insn & 0xFFC00000u) != 0xF9400000u)
                    return false;
                rt = insn & 0x1Fu;
                rn = (insn >> 5) & 0x1Fu;
                imm = ((insn >> 10) & 0xFFFu) * 8u;
                return true;
            }

            inline bool IsLdrImm32OrSw(uint32_t insn, uint32_t& rt, uint32_t& rn, uint32_t& imm)
            {
                if ((insn & 0xFFC00000u) != 0xB9400000u && (insn & 0xFFC00000u) != 0xB9800000u)
                    return false;
                rt = insn & 0x1Fu;
                rn = (insn >> 5) & 0x1Fu;
                imm = ((insn >> 10) & 0xFFFu) * 4u;
                return true;
            }

            inline bool IsStrToReg(uint32_t insn, uint32_t rnExpected)
            {
                if ((insn & 0xFFC00000u) == 0xF9000000u || (insn & 0xFFC00000u) == 0xB9000000u)
                    return ((insn >> 5) & 0x1Fu) == rnExpected;
                return false;
            }

            inline uint64_t UnwrapBranchThunk(uint64_t target)
            {
                for (int hop = 0; hop < 4; hop++)
                {
                    if (!Elf::IsExecutable(target))
                        break;
                    uint32_t first = *(const uint32_t*)target;
                    if ((first & 0xFC000000u) == 0x14000000u)
                    {
                        int64_t off = SignExtend(first & 0x03FFFFFFu, 26) * 4;
                        uint64_t next = target + (uint64_t)off;
                        if (Elf::IsExecutable(next))
                        {
                            target = next;
                            continue;
                        }
                    }
                    break;
                }
                return target;
            }

            inline bool IsMovzW(uint32_t insn, uint32_t& rd, uint32_t& imm16)
            {
                if ((insn & 0xFFE00000u) != 0x52800000u)
                    return false;
                rd = insn & 0x1Fu;
                imm16 = (insn >> 5) & 0xFFFFu;
                return true;
            }

            inline bool IsMovRegW(uint32_t insn, uint32_t& rd, uint32_t& rm)
            {
                if ((insn & 0xFFE0FFE0u) != 0x2A0003E0u)
                    return false;
                rd = insn & 0x1Fu;
                rm = (insn >> 16) & 0x1Fu;
                return true;
            }

            inline bool IsMovRegX(uint32_t insn, uint32_t& rd, uint32_t& rm)
            {
                if ((insn & 0xFFE0FFE0u) != 0xAA0003E0u)
                    return false;
                rd = insn & 0x1Fu;
                rm = (insn >> 16) & 0x1Fu;
                return true;
            }

            inline bool IsBl(uint32_t insn, uint64_t pc, uint64_t& target)
            {
                if ((insn & 0xFC000000u) != 0x94000000u)
                    return false;
                int64_t off = SignExtend(insn & 0x03FFFFFFu, 26) * 4;
                target = pc + (uint64_t)off;
                return true;
            }

            inline bool IsB(uint32_t insn, uint64_t pc, uint64_t& target)
            {
                if ((insn & 0xFC000000u) != 0x14000000u)
                    return false;
                int64_t off = SignExtend(insn & 0x03FFFFFFu, 26) * 4;
                target = pc + (uint64_t)off;
                return true;
            }

            inline bool IsRet(uint32_t insn)
            {
                return (insn & 0xFFFFFC1Fu) == 0xD65F0000u;
            }

            inline bool IsCbzOrCbnz(uint32_t insn, uint32_t& rt)
            {
                if ((insn & 0x7E000000u) != 0x34000000u)
                    return false;
                rt = insn & 0x1Fu;
                return true;
            }

            inline bool IsCmpZero(uint32_t insn, uint32_t& rn)
            {
                // CMP Xn/Wn, #0 (SUBS XZR/WZR, Xn/Wn, #0)
                if ((insn & 0x7FC0001Fu) == 0x7100001Fu && ((insn >> 10) & 0xFFFu) == 0)
                {
                    rn = (insn >> 5) & 0x1Fu;
                    return true;
                }
                // TST Xn/Wn, Xn/Wn (ANDS XZR/WZR, Xn, Xn)
                if ((insn & 0x7FE0FC1Fu) == 0x6A00001Fu)
                {
                    uint32_t r1 = (insn >> 5) & 0x1Fu;
                    uint32_t r2 = (insn >> 16) & 0x1Fu;
                    if (r1 == r2)
                    {
                        rn = r1;
                        return true;
                    }
                }
                return false;
            }

            inline bool IsStackPrologueInsn(uint32_t insn)
            {
                // PACIASP / BTI c / BTI jc / BTI j
                if (insn == 0xD503233Fu || insn == 0xD503245Fu || insn == 0xD50324DFu || insn == 0xD503249Fu)
                    return true;
                // STP Xt1, Xt2, [SP, #-imm]! (64-bit pre-index negative imm7)
                if ((insn & 0xFFE003E0u) == 0xA9A003E0u)
                    return true;
                // SUB SP, SP, #imm
                if ((insn & 0xFF8003FFu) == 0xD10003FFu)
                    return true;
                return false;
            }

            // ---- DWARF .eh_frame_hdr / .eh_frame Parser ----------------------------------------
            constexpr uint8_t DW_EH_PE_omit = 0xFF;
            constexpr uint8_t DW_EH_PE_absptr = 0x00;
            constexpr uint8_t DW_EH_PE_uleb128 = 0x01;
            constexpr uint8_t DW_EH_PE_udata2 = 0x02;
            constexpr uint8_t DW_EH_PE_udata4 = 0x03;
            constexpr uint8_t DW_EH_PE_udata8 = 0x04;
            constexpr uint8_t DW_EH_PE_sleb128 = 0x09;
            constexpr uint8_t DW_EH_PE_sdata2 = 0x0A;
            constexpr uint8_t DW_EH_PE_sdata4 = 0x0B;
            constexpr uint8_t DW_EH_PE_sdata8 = 0x0C;

            constexpr uint8_t DW_EH_PE_pcrel = 0x10;
            constexpr uint8_t DW_EH_PE_datarel = 0x30;
            constexpr uint8_t DW_EH_PE_indirect = 0x80;

            uint64_t ReadULEB128(const uint8_t*& p)
            {
                uint64_t res = 0;
                int shift = 0;
                while (true)
                {
                    uint8_t b = *p++;
                    res |= (uint64_t)(b & 0x7Fu) << shift;
                    if ((b & 0x80u) == 0)
                        break;
                    shift += 7;
                }
                return res;
            }

            int64_t ReadSLEB128(const uint8_t*& p)
            {
                int64_t res = 0;
                int shift = 0;
                uint8_t b = 0;
                while (true)
                {
                    b = *p++;
                    res |= (int64_t)(b & 0x7Fu) << shift;
                    shift += 7;
                    if ((b & 0x80u) == 0)
                        break;
                }
                if (shift < 64 && (b & 0x40u))
                    res |= -(1LL << shift);
                return res;
            }

            size_t FixedEncSize(uint8_t enc)
            {
                switch (enc & 0x0Fu)
                {
                case DW_EH_PE_absptr: return sizeof(uintptr_t);
                case DW_EH_PE_udata2:
                case DW_EH_PE_sdata2: return 2;
                case DW_EH_PE_udata4:
                case DW_EH_PE_sdata4: return 4;
                case DW_EH_PE_udata8:
                case DW_EH_PE_sdata8: return 8;
                default: return 0;
                }
            }

            uint64_t ReadEhEncoded(const uint8_t*& p, uint8_t enc, uint64_t dataRelBase)
            {
                if (enc == DW_EH_PE_omit)
                    return 0;

                const uint64_t fieldAddr = (uint64_t)p;
                uint64_t val = 0;
                bool isSigned = false;

                switch (enc & 0x0Fu)
                {
                case DW_EH_PE_absptr:
                    memcpy(&val, p, sizeof(uint64_t));
                    p += sizeof(uint64_t);
                    break;
                case DW_EH_PE_uleb128:
                    val = ReadULEB128(p);
                    break;
                case DW_EH_PE_udata2:
                {
                    uint16_t v = 0;
                    memcpy(&v, p, 2);
                    val = v;
                    p += 2;
                    break;
                }
                case DW_EH_PE_udata4:
                {
                    uint32_t v = 0;
                    memcpy(&v, p, 4);
                    val = v;
                    p += 4;
                    break;
                }
                case DW_EH_PE_udata8:
                    memcpy(&val, p, 8);
                    p += 8;
                    break;
                case DW_EH_PE_sleb128:
                    val = (uint64_t)ReadSLEB128(p);
                    isSigned = true;
                    break;
                case DW_EH_PE_sdata2:
                {
                    int16_t v = 0;
                    memcpy(&v, p, 2);
                    val = (uint64_t)(int64_t)v;
                    p += 2;
                    isSigned = true;
                    break;
                }
                case DW_EH_PE_sdata4:
                {
                    int32_t v = 0;
                    memcpy(&v, p, 4);
                    val = (uint64_t)(int64_t)v;
                    p += 4;
                    isSigned = true;
                    break;
                }
                case DW_EH_PE_sdata8:
                {
                    int64_t v = 0;
                    memcpy(&v, p, 8);
                    val = (uint64_t)v;
                    p += 8;
                    isSigned = true;
                    break;
                }
                default:
                    return 0;
                }

                (void)isSigned;

                uint64_t result = val;
                switch (enc & 0x70u)
                {
                case DW_EH_PE_absptr:
                    break;
                case DW_EH_PE_pcrel:
                    result = fieldAddr + val;
                    break;
                case DW_EH_PE_datarel:
                    result = dataRelBase + val;
                    break;
                default:
                    break;
                }

                if ((enc & DW_EH_PE_indirect) && Elf::IsReadable((const void*)result, sizeof(uint64_t)))
                {
                    uint64_t deref = 0;
                    memcpy(&deref, (const void*)result, sizeof(uint64_t));
                    result = deref;
                }

                return result;
            }

            bool ParseFdeRange(const uint8_t* fde, uint64_t dataRelBase, uint64_t& begin, uint64_t& end)
            {
                if (!Elf::IsReadable(fde, 16))
                    return false;

                uint32_t len32 = 0;
                memcpy(&len32, fde, 4);
                if (len32 == 0)
                    return false;

                const uint8_t* body = fde + 4;
                if (len32 == 0xFFFFFFFFu)
                    body += 8;

                uint32_t cieBack = 0;
                memcpy(&cieBack, body, 4);
                if (cieBack == 0)
                    return false;

                const uint8_t* cie = body - cieBack;
                if (!Elf::IsReadable(cie, 16))
                    return false;

                uint32_t cieLen32 = 0;
                memcpy(&cieLen32, cie, 4);
                const uint8_t* cieCursor = cie + 4 + (cieLen32 == 0xFFFFFFFFu ? 8 : 0);
                cieCursor += 4; // CIE id (0)
                uint8_t cieVer = *cieCursor++;
                const char* aug = (const char*)cieCursor;
                cieCursor += strlen(aug) + 1;
                if (cieVer >= 4)
                    cieCursor += 2; // address_size, segment_size
                (void)ReadULEB128(cieCursor); // code_alignment_factor
                (void)ReadSLEB128(cieCursor); // data_alignment_factor
                if (cieVer == 1)
                    cieCursor++;
                else
                    (void)ReadULEB128(cieCursor);

                uint8_t fdeEnc = DW_EH_PE_absptr;
                if (aug[0] == 'z')
                {
                    (void)ReadULEB128(cieCursor); // aug_len
                    for (const char* a = aug + 1; *a; a++)
                    {
                        if (*a == 'R')
                        {
                            fdeEnc = *cieCursor++;
                            break;
                        }
                        else if (*a == 'L')
                        {
                            cieCursor++;
                        }
                        else if (*a == 'P')
                        {
                            uint8_t pEnc = *cieCursor++;
                            (void)ReadEhEncoded(cieCursor, pEnc, dataRelBase);
                        }
                    }
                }

                const uint8_t* fdeCursor = body + 4;
                uint64_t pcBegin = ReadEhEncoded(fdeCursor, fdeEnc, dataRelBase);
                uint64_t pcRange = ReadEhEncoded(fdeCursor, (uint8_t)(fdeEnc & 0x0Fu), dataRelBase);
                if (!pcBegin || !pcRange)
                    return false;

                begin = pcBegin;
                end = pcBegin + pcRange;
                return true;
            }

            bool FindFunctionRangeEhFrame(uint64_t address, const Elf::ModuleInfo& mod, uint64_t& begin, uint64_t& end)
            {
                if (!mod.ehFrameHdr || mod.ehFrameHdrSize < 12)
                    return false;

                const uint8_t* hdr = mod.ehFrameHdr;
                if (hdr[0] != 1) // version 1
                    return false;

                uint8_t ehFramePtrEnc = hdr[1];
                uint8_t fdeCountEnc = hdr[2];
                uint8_t tableEnc = hdr[3];
                if (tableEnc == DW_EH_PE_omit)
                    return false;

                size_t fieldSize = FixedEncSize(tableEnc);
                if (fieldSize == 0)
                    return false;

                const uint64_t hdrAddr = (uint64_t)hdr;
                const uint8_t* p = hdr + 4;
                (void)ReadEhEncoded(p, ehFramePtrEnc, hdrAddr);
                uint64_t fdeCount = (fdeCountEnc == DW_EH_PE_omit) ? 0 : ReadEhEncoded(p, fdeCountEnc, hdrAddr);
                if (fdeCount == 0)
                    return false;

                const size_t entrySize = fieldSize * 2;
                const uint8_t* table = p;

                size_t low = 0;
                size_t high = (size_t)fdeCount;
                size_t bestIdx = (size_t)-1;

                while (low < high)
                {
                    size_t mid = low + (high - low) / 2;
                    const uint8_t* ep = table + mid * entrySize;
                    uint64_t loc = ReadEhEncoded(ep, tableEnc, hdrAddr);
                    if (loc <= address)
                    {
                        bestIdx = mid;
                        low = mid + 1;
                    }
                    else
                    {
                        high = mid;
                    }
                }

                if (bestIdx == (size_t)-1)
                    return false;

                const uint8_t* ep = table + bestIdx * entrySize + fieldSize;
                uint64_t fdeAddr = ReadEhEncoded(ep, tableEnc, hdrAddr);
                if (!fdeAddr)
                    return false;

                if (!ParseFdeRange((const uint8_t*)fdeAddr, hdrAddr, begin, end))
                    return false;

                return address >= begin && address < end;
            }

            uint64_t FindFunctionStartHeuristic(uint64_t address, const Elf::ModuleInfo& mod)
            {
                const uint8_t* segBegin = nullptr;
                for (size_t i = 0; i < mod.execCount; i++)
                {
                    uint64_t b = (uint64_t)mod.execSegments[i].begin;
                    uint64_t e = b + mod.execSegments[i].size;
                    if (address >= b && address < e)
                    {
                        segBegin = mod.execSegments[i].begin;
                        break;
                    }
                }
                if (!segBegin)
                    return 0;

                uint64_t aligned = address & ~3ULL;
                uint64_t limit = (aligned > (uint64_t)segBegin + 8192) ? (aligned - 8192) : (uint64_t)segBegin;

                for (uint64_t pc = aligned; pc >= limit + 4; pc -= 4)
                {
                    uint32_t prev = *(const uint32_t*)(pc - 4);
                    // Previous function ended with RET / BRK / UDF / padding zeros
                    if (IsRet(prev) || prev == 0xD4200000u || prev == 0u)
                    {
                        // Skip any NOPs / BTI padding after RET
                        uint64_t cand = pc;
                        while (cand <= aligned && (*(const uint32_t*)cand == 0xD503201Fu || *(const uint32_t*)cand == 0u))
                            cand += 4;
                        if (cand <= aligned && IsStackPrologueInsn(*(const uint32_t*)cand))
                            return cand;
                    }
                }
                return 0;
            }

            constexpr size_t MaxStringTargets = 32;
            struct StringTarget
            {
                uint64_t address;
                size_t needle;
            };

            void ScanTextForStringRefs(const uint8_t* code, size_t codeSize,
                                       const StringTarget* targets, size_t targetCount,
                                       uint64_t* bestPerNeedle)
            {
                if (!code || codeSize < 8)
                    return;

                const uint64_t codeStart = (uint64_t)code;
                const uint32_t* insns = (const uint32_t*)(((uintptr_t)code + 3) & ~3ULL);
                size_t count = ((codeStart + codeSize) - (uint64_t)insns) / 4;

                for (size_t i = 0; i < count; i++)
                {
                    uint32_t insn = insns[i];
                    uint64_t pc = (uint64_t)&insns[i];
                    uint32_t rd = 0;
                    int64_t imm = 0;

                    if (IsAdr(insn, rd, imm))
                    {
                        uint64_t target = pc + (uint64_t)imm;
                        for (size_t t = 0; t < targetCount; t++)
                        {
                            if (targets[t].address == target)
                            {
                                size_t n = targets[t].needle;
                                if (!bestPerNeedle[n])
                                    bestPerNeedle[n] = pc;
                                if (n == 0)
                                    return;
                            }
                        }
                        continue;
                    }

                    if (!IsAdrp(insn, rd, imm))
                        continue;

                    uint64_t page = (pc & ~0xFFFULL) + (uint64_t)imm;

                    // Look ahead up to 8 instructions for ADD Xn, Xrd, #imm12 or LDR Xn, [Xrd, #imm]
                    size_t lookLimit = std::min(count, i + 9);
                    for (size_t j = i + 1; j < lookLimit; j++)
                    {
                        uint32_t next = insns[j];
                        uint32_t nRd = 0, nRn = 0, off = 0;
                        uint64_t resolved = 0;

                        if (IsAddImm64(next, nRd, nRn, off) && nRn == rd)
                        {
                            resolved = page + off;
                        }
                        else if (IsLdrImm64(next, nRd, nRn, off) && nRn == rd)
                        {
                            uint64_t slot = page + off;
                            if (Elf::IsReadable((const void*)slot, 8))
                            {
                                uint64_t ptr = *(const uint64_t*)slot;
                                resolved = ptr & 0x00FFFFFFFFFFFFFFULL;
                            }
                        }
                        else if (IsRet(next) || (next & 0xFC000000u) == 0x94000000u || (next & 0xFC000000u) == 0x14000000u)
                        {
                            break;
                        }

                        if (resolved)
                        {
                            for (size_t t = 0; t < targetCount; t++)
                            {
                                if (targets[t].address == resolved)
                                {
                                    size_t n = targets[t].needle;
                                    if (!bestPerNeedle[n])
                                        bestPerNeedle[n] = pc;
                                    if (n == 0)
                                        return;
                                }
                            }
                            if (nRd == rd)
                                break; // register rd was overwritten
                        }
                    }
                }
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

            bool ContainsReturnCode43(uint64_t function, uint64_t end)
            {
                for (uint64_t pc = function; pc + 4 <= end; pc += 4)
                {
                    uint32_t insn = *(const uint32_t*)pc;
                    uint32_t rd = 0, imm16 = 0;
                    if (IsMovzW(insn, rd, imm16) && imm16 == 43)
                        return true;
                }
                return false;
            }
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

            std::vector<uint8_t> literal(bytes.size());
            for (size_t i = 0; i < bytes.size(); i++)
                literal[i] = enabled[i] ? 1 : 0;

            uint64_t found = 0;
            ScanMasked(base, size, bytes.data(), literal.data(), bytes.size(),
                       [&](const uint8_t* hit) { found = (uint64_t)hit; return false; });
            return found;
        }

        uint64_t Pattern::Scan(const Elf::ModuleInfo& mod, bool inRoData) const
        {
            const Elf::Range* segs = inRoData ? mod.roSegments : mod.execSegments;
            size_t count = inRoData ? mod.roCount : mod.execCount;
            for (size_t i = 0; i < count; i++)
            {
                uint64_t hit = Scan(segs[i].begin, segs[i].size);
                if (hit)
                    return hit;
            }
            return 0;
        }

        size_t ScanAll(const uint8_t* base, size_t size, const uint8_t* bytes, size_t length,
                       uint64_t* out, size_t capacity)
        {
            std::vector<uint8_t> literal(length, 1);
            size_t count = 0;
            ScanMasked(base, size, bytes, literal.data(), length,
                       [&](const uint8_t* hit)
                       {
                           if (count < capacity)
                               out[count] = (uint64_t)hit;
                           count++;
                           return count < capacity;
                       });
            return count < capacity ? count : capacity;
        }

        uint64_t FindFirstStringRef(const StringNeedle* needles, size_t count, const Elf::ModuleInfo& mod)
        {
            constexpr size_t MaxNeedles = 12;
            if (!mod || !needles || count == 0 || count > MaxNeedles)
                return 0;

            StringTarget targets[MaxStringTargets]{};
            size_t targetCount = 0;

            for (size_t n = 0; n < count && targetCount < MaxStringTargets; n++)
            {
                std::vector<uint8_t> literal(needles[n].bytes, 1);
                for (size_t r = 0; r < mod.roCount && targetCount < MaxStringTargets; r++)
                {
                    ScanMasked(mod.roSegments[r].begin, mod.roSegments[r].size,
                               (const uint8_t*)needles[n].data, literal.data(), needles[n].bytes,
                               [&](const uint8_t* hit)
                               {
                                   targets[targetCount++] = {(uint64_t)hit, n};
                                   return targetCount < MaxStringTargets;
                               });
                }
            }

            if (targetCount == 0)
                return 0;

            uint64_t best[MaxNeedles]{};
            for (size_t s = 0; s < mod.execCount; s++)
            {
                ScanTextForStringRefs(mod.execSegments[s].begin, mod.execSegments[s].size,
                                      targets, targetCount, best);
                if (best[0])
                    return best[0];
            }

            for (size_t n = 0; n < count; n++)
                if (best[n])
                    return best[n];

            return 0;
        }

        uint64_t FindStringRef(const char16_t* text, const Elf::ModuleInfo& mod)
        {
            StringNeedle needle = Wide16(text);
            return FindFirstStringRef(&needle, 1, mod);
        }

        uint64_t FindStringRef(const char* text, const Elf::ModuleInfo& mod)
        {
            StringNeedle needle = Narrow(text);
            return FindFirstStringRef(&needle, 1, mod);
        }

        bool FindFunctionRange(uint64_t address, const Elf::ModuleInfo& mod, uint64_t& begin, uint64_t& end)
        {
            if (FindFunctionRangeEhFrame(address, mod, begin, end))
                return true;

            uint64_t start = FindFunctionStartHeuristic(address, mod);
            if (!start)
                return false;

            begin = start;
            end = start + 512;
            return true;
        }

        uint64_t FindFunctionStart(uint64_t address, const Elf::ModuleInfo& mod)
        {
            uint64_t begin = 0, end = 0;
            if (FindFunctionRangeEhFrame(address, mod, begin, end))
                return begin;
            return FindFunctionStartHeuristic(address, mod);
        }

        uint64_t FindPointerInRelro(uint64_t value, const Elf::ModuleInfo& mod)
        {
            uint64_t hit = 0;
            if (FindPointersInRelro(value, mod, &hit, 1) > 0)
                return hit;
            return 0;
        }

        size_t FindPointersInRelro(uint64_t value, const Elf::ModuleInfo& mod, uint64_t* out, size_t capacity)
        {
            if (!out || capacity == 0)
                return 0;

            size_t count = 0;
            for (size_t r = 0; r < mod.relroCount && count < capacity; r++)
            {
                const uint8_t* begin = mod.relroSegments[r].begin;
                size_t size = mod.relroSegments[r].size;
                const uint64_t* qwords = (const uint64_t*)(((uintptr_t)begin + 7) & ~7ULL);
                size_t total = (size_t)((begin + size) - (const uint8_t*)qwords) / 8;

                for (size_t i = 0; i < total && count < capacity; i++)
                {
                    if ((qwords[i] & 0x00FFFFFFFFFFFFFFULL) == (value & 0x00FFFFFFFFFFFFFFULL))
                        out[count++] = (uint64_t)(qwords + i);
                }
            }
            return count;
        }

        void** FindVTableStart(uint64_t slotAddress, const Elf::ModuleInfo& mod)
        {
            if (!slotAddress || (slotAddress & 7))
                return nullptr;

            uintptr_t cursor = (uintptr_t)slotAddress;
            // Walk backward up to 64 slots while each slot holds an executable pointer inside the module
            for (int step = 0; step < 64; step++)
            {
                uintptr_t prev = cursor - sizeof(void*);
                if (!Elf::IsReadable((const void*)prev, sizeof(void*)))
                    break;
                uint64_t val = *(const uint64_t*)prev;
                if (!val || !Elf::IsExecutable(val))
                    break;
                // Check val belongs to mod's exec segments
                bool inMod = false;
                for (size_t i = 0; i < mod.execCount; i++)
                {
                    uint64_t b = (uint64_t)mod.execSegments[i].begin;
                    if (val >= b && val < b + mod.execSegments[i].size)
                    {
                        inMod = true;
                        break;
                    }
                }
                if (!inMod)
                    break;
                cursor = prev;
            }
            return (void**)cursor;
        }

        size_t FindCallSites(uint64_t function, const Elf::ModuleInfo& mod, uint64_t* out, size_t capacity)
        {
            if (!mod || !function || !out || capacity == 0)
                return 0;

            size_t count = 0;
            for (size_t s = 0; s < mod.execCount && count < capacity; s++)
            {
                const uint8_t* code = mod.execSegments[s].begin;
                size_t size = mod.execSegments[s].size;
                const uint32_t* insns = (const uint32_t*)(((uintptr_t)code + 3) & ~3ULL);
                size_t insnCount = ((uint64_t)(code + size) - (uint64_t)insns) / 4;

                for (size_t i = 0; i < insnCount && count < capacity; i++)
                {
                    uint64_t target = 0;
                    uint64_t pc = (uint64_t)&insns[i];
                    if (!IsBl(insns[i], pc, target))
                        continue;

                    if (target == function || UnwrapBranchThunk(target) == function)
                        out[count++] = pc;
                }
            }
            return count;
        }

        bool FindThisOffsetInGetter(uint64_t function, uint32_t& offset)
        {
            if (!Elf::IsExecutable(function))
                return false;

            const uint32_t* insns = (const uint32_t*)function;
            uint32_t thisReg = 0; // x0 holds `this`
            bool writesX8 = false;
            uint32_t loadedPtrOff[16]{};
            int ptrLoadCount = 0;
            uint32_t loadedLenOff[16]{};
            int lenLoadCount = 0;

            for (int i = 0; i < 20; i++)
            {
                uint32_t insn = insns[i];
                uint32_t rd = 0, rn = 0, imm = 0;

                if (IsMovRegX(insn, rd, rn) && rn == 0)
                {
                    thisReg = rd;
                }
                else if (IsAddImm64(insn, rd, rn, imm) && (rn == 0 || rn == thisReg) && imm >= 0x10 && imm < 0x1000)
                {
                    // `const FString& GetURL() const` -> `add x0, x0, #off; ret`
                    if (rd == 0)
                    {
                        for (int j = i + 1; j < std::min(20, i + 4); j++)
                        {
                            if (IsRet(insns[j]))
                            {
                                offset = imm;
                                return true;
                            }
                        }
                    }
                    if (rd == 1)
                    {
                        offset = imm;
                        return true;
                    }
                }
                else if (IsStrToReg(insn, 8))
                {
                    writesX8 = true;
                }
                else if (IsLdrImm64(insn, rd, rn, imm) && (rn == 0 || rn == thisReg) && imm >= 0x10 && imm < 0x1000)
                {
                    if (ptrLoadCount < 16)
                        loadedPtrOff[ptrLoadCount++] = imm;
                }
                else if (IsLdrImm32OrSw(insn, rd, rn, imm) && (rn == 0 || rn == thisReg) && imm >= 0x18 && imm < 0x1008)
                {
                    if (lenLoadCount < 16)
                        loadedLenOff[lenLoadCount++] = imm;
                }

                if (IsRet(insn))
                    break;
            }

            // `FString GetURL() const` (indirect return via x8): reads FString.Data at [x0, #off] and Length at [x0, #off+8]
            if (writesX8)
            {
                for (int p = 0; p < ptrLoadCount; p++)
                {
                    for (int l = 0; l < lenLoadCount; l++)
                    {
                        if (loadedLenOff[l] == loadedPtrOff[p] + 8)
                        {
                            offset = loadedPtrOff[p];
                            return true;
                        }
                    }
                }
            }
            return false;
        }

        bool AddsOffsetToThis(uint64_t function, uint32_t offset)
        {
            if (!Elf::IsExecutable(function))
                return false;

            const uint32_t* insns = (const uint32_t*)function;
            uint32_t thisRegs = 1u << 0; // x0 initially holds `this`
            bool x8Live = true;         // AAPCS64 indirect result (sret) pointer arrives in x8

            for (int i = 0; i < 48; i++)
            {
                uint32_t insn = insns[i];
                uint32_t rd = 0, rn = 0, imm = 0;
                int64_t sImm = 0;
                uint64_t blTarget = 0;

                // Reject sret getters (e.g. FString GetURLParameter) that consume incoming x8 before x8 is written
                if (x8Live)
                {
                    if ((IsMovRegX(insn, rd, rn) && rn == 8) ||
                        IsStrToReg(insn, 8) ||
                        ((insn & 0xFFC00000u) == 0xF9000000u && (insn & 0x1Fu) == 8))
                    {
                        return false;
                    }
                }

                if (IsMovRegX(insn, rd, rn))
                {
                    if (rn < 31 && (thisRegs & (1u << rn)))
                        thisRegs |= (1u << rd);
                    else if (rd < 31)
                        thisRegs &= ~(1u << rd);
                    if (rd == 8)
                        x8Live = false;
                }
                else if (IsAddImm64(insn, rd, rn, imm))
                {
                    if (rn < 31 && (thisRegs & (1u << rn)) && imm == offset)
                    {
                        // Exclude the trivial getter `add x0, x0, #off; ret`
                        if (rd == 0 && i + 1 < 48 && IsRet(insns[i + 1]))
                            return false;
                        return true;
                    }
                    if (rd == 8)
                        x8Live = false;
                }
                else if (IsRet(insn) && i < 6)
                {
                    return false;
                }
                else if (x8Live)
                {
                    // Any write to x8/w8 or call clobbers incoming x8
                    if ((IsAdrp(insn, rd, sImm) && rd == 8) ||
                        (IsAdr(insn, rd, sImm) && rd == 8) ||
                        (IsLdrImm64(insn, rd, rn, imm) && rd == 8) ||
                        (IsLdrImm32OrSw(insn, rd, rn, imm) && rd == 8) ||
                        (IsMovzW(insn, rd, imm) && rd == 8) ||
                        ((insn & 0xFFE00000u) == 0xD2800000u && (insn & 0x1Fu) == 8) ||
                        (IsMovRegW(insn, rd, rn) && rd == 8) ||
                        IsBl(insn, (uint64_t)&insns[i], blTarget))
                    {
                        x8Live = false;
                    }
                }
            }
            return false;
        }

        bool LooksLikeCurlSetopt(uint64_t function, const Elf::ModuleInfo& mod)
        {
            uint64_t begin = 0, end = 0;
            if (!FindFunctionRange(function, mod, begin, end) || end <= begin)
                end = function + 96 * 4;
            else if (end - function > 128 * 4)
                end = function + 128 * 4;

            bool nullChecksHandle = false;
            bool returnsBadArg = false;

            for (uint64_t pc = function; pc + 4 <= end; pc += 4)
            {
                uint32_t insn = *(const uint32_t*)pc;
                uint32_t rt = 0, rd = 0, imm16 = 0;

                if ((IsCbzOrCbnz(insn, rt) || IsCmpZero(insn, rt)) && rt == 0)
                    nullChecksHandle = true;

                // Sometimes x0 is moved to x8/x19 first, then checked
                if (!nullChecksHandle && pc <= function + 24 && IsMovRegX(insn, rd, rt) && rt == 0)
                {
                    for (uint64_t k = pc + 4; k < std::min(end, pc + 24); k += 4)
                    {
                        uint32_t rt2 = 0;
                        if ((IsCbzOrCbnz(*(const uint32_t*)k, rt2) || IsCmpZero(*(const uint32_t*)k, rt2)) && rt2 == rd)
                        {
                            nullChecksHandle = true;
                            break;
                        }
                    }
                }

                if (IsMovzW(insn, rd, imm16) && imm16 == 43) // CURLE_BAD_FUNCTION_ARGUMENT
                    returnsBadArg = true;

                // Also follow a direct tail call (`B target`) or `BL` if curl_easy_setopt delegates to Curl_vsetopt
                uint64_t subTarget = 0;
                if (!returnsBadArg && (IsB(insn, pc, subTarget) || IsBl(insn, pc, subTarget)))
                {
                    if (Elf::IsExecutable(subTarget))
                    {
                        uint64_t sBeg = 0, sEnd = 0;
                        if (!FindFunctionRange(subTarget, mod, sBeg, sEnd) || sEnd - subTarget > 64 * 4)
                            sEnd = subTarget + 64 * 4;
                        if (ContainsReturnCode43(subTarget, sEnd))
                            returnsBadArg = true;
                    }
                }

                if (nullChecksHandle && returnsBadArg)
                    return true;
            }

            return nullChecksHandle && returnsBadArg;
        }

        size_t FindCurlSetoptCandidates(const Elf::ModuleInfo& mod, uint64_t* out, size_t capacity, bool strict)
        {
            if (!mod || !out || capacity == 0)
                return 0;

            constexpr uint32_t CURLOPT_URL_IMM = 10002; // 0x2712
            size_t count = 0;

            // Pass 1: Scan for call sites passing CURLOPT_URL (mov w1, #0x2712 -> bl target)
            for (size_t s = 0; s < mod.execCount && count < capacity; s++)
            {
                const uint8_t* code = mod.execSegments[s].begin;
                size_t size = mod.execSegments[s].size;
                const uint32_t* insns = (const uint32_t*)(((uintptr_t)code + 3) & ~3ULL);
                size_t insnCount = ((uint64_t)(code + size) - (uint64_t)insns) / 4;

                for (size_t i = 0; i < insnCount && count < capacity; i++)
                {
                    uint32_t rd = 0, imm16 = 0;
                    if (!IsMovzW(insns[i], rd, imm16) || imm16 != CURLOPT_URL_IMM)
                        continue;

                    uint32_t urlReg = rd;
                    size_t lookEnd = std::min(insnCount, i + 16);
                    for (size_t j = i + 1; j < lookEnd; j++)
                    {
                        uint32_t insn = insns[j];
                        uint32_t mRd = 0, mRm = 0;
                        if (IsMovRegW(insn, mRd, mRm) && mRm == urlReg)
                            urlReg = mRd;

                        uint64_t target = 0;
                        uint64_t callPc = (uint64_t)&insns[j];
                        if ((IsBl(insn, callPc, target) || IsB(insn, callPc, target)) && urlReg == 1)
                        {
                            target = UnwrapBranchThunk(target);
                            if (Elf::IsExecutable(target))
                            {
                                if (!strict || LooksLikeCurlSetopt(target, mod))
                                    AddUnique(out, count, capacity, target);
                            }
                            break;
                        }

                        if (IsRet(insn) || (insn & 0xFC000000u) == 0x14000000u)
                            break;
                    }
                }
            }

            if (count > 0 || !strict)
                return count;

            // Pass 2 (fallback if w1 was hoisted): scan unique BL targets that match LooksLikeCurlSetopt
            // and have a variadic-style stack save of x2..x7
            for (size_t s = 0; s < mod.execCount && count < capacity; s++)
            {
                const uint8_t* code = mod.execSegments[s].begin;
                size_t size = mod.execSegments[s].size;
                const uint32_t* insns = (const uint32_t*)(((uintptr_t)code + 3) & ~3ULL);
                size_t insnCount = ((uint64_t)(code + size) - (uint64_t)insns) / 4;

                for (size_t i = 0; i < insnCount && count < capacity; i++)
                {
                    uint64_t target = 0;
                    if (!IsBl(insns[i], (uint64_t)&insns[i], target))
                        continue;

                    target = UnwrapBranchThunk(target);
                    if (!Elf::IsExecutable(target))
                        continue;

                    // Quick check: first 16 insns save multiple arg regs x2..x7 onto stack and check x0
                    const uint32_t* fn = (const uint32_t*)target;
                    bool hasX0Check = false;
                    bool savesArgRegs = false;
                    for (int k = 0; k < 16; k++)
                    {
                        uint32_t rt = 0;
                        if ((IsCbzOrCbnz(fn[k], rt) || IsCmpZero(fn[k], rt)) && rt == 0)
                            hasX0Check = true;
                        // STP/STR involving x2..x7 (Rt in 2..7)
                        if ((fn[k] & 0x3E000000u) == 0x28000000u || (fn[k] & 0xFFC00000u) == 0xF9000000u)
                        {
                            uint32_t r = fn[k] & 0x1Fu;
                            if (r >= 2 && r <= 7)
                                savesArgRegs = true;
                        }
                    }

                    if (hasX0Check && savesArgRegs && LooksLikeCurlSetopt(target, mod))
                        AddUnique(out, count, capacity, target);
                }
            }

            return count;
        }
    }
}
