#include "UE3Engine.h"
#include "../Core/Logger.h"
#include "../Core/Memory.h"

#include <fstream>
#include <vector>

namespace NihonGS::UE3 {

static inline bool IsValidPtr(const void* ptr) {
    const uintptr_t addr = reinterpret_cast<uintptr_t>(ptr);
    return addr >= 0x10000ULL && addr < 0x7FFFFFFFFFFFULL;
}

static std::string WideToAscii(const wchar_t* wstr) {
    if (!wstr) return {};
    std::string out;
    out.reserve(64);
    for (size_t i = 0; i < 512 && wstr[i] != L'\0'; ++i) {
        wchar_t ch = wstr[i];
        out.push_back((ch >= 0 && ch < 128) ? static_cast<char>(ch) : '?');
    }
    return out;
}

bool Engine::Init() {
    if (IsReady()) return true;
    if (!ResolveGlobals()) return false;
    if (IsReady()) {
        ResolveStaticConstructObject();
        CalibratePropertyOffset();
    }
    return IsReady();
}

bool Engine::IsReady() {
    return s_GNames != nullptr && s_GObjects != nullptr &&
           s_GNames->IsValid() && s_GObjects->IsValid() &&
           s_GNames->Num() > 100 && s_GObjects->Num() > 100;
}

bool Engine::ResolveGlobals() {
    if (s_GNames && s_GObjects) return true;

    const uintptr_t base = Memory::MainModuleBase();
    const auto text = Memory::GetSection(base, ".text");
    if (!text.Base) {
        Logger::Error("Failed to locate .text section");
        return false;
    }

    uintptr_t hit = Memory::ScanPattern(text, "48 8B 0D ? ? ? ? 48 8B 04 C1 48 83 C0 18");
    if (!hit) {
        hit = Memory::ScanPattern(text, "48 8B 05 ? ? ? ? 48 8B 04 C8 48 83 C0 18");
    }
    if (!hit) {
        Logger::Error("Failed to find GNames signature");
        return false;
    }

    const uintptr_t gnamesAddr = Memory::ResolveRipRelative(hit, 3, 7);
    const uintptr_t gobjectsAddr = gnamesAddr + 0x48;

    s_GNames = reinterpret_cast<TArray<FNameEntry*>*>(gnamesAddr);
    s_GObjects = reinterpret_cast<TArray<UObject*>*>(gobjectsAddr);

    Logger::Info("Resolved GNames=0x%llX, GObjects=0x%llX",
                 static_cast<unsigned long long>(gnamesAddr),
                 static_cast<unsigned long long>(gobjectsAddr));
    return true;
}

bool Engine::ResolveStaticConstructObject() {
    if (s_StaticConstructObject) return true;

    const uintptr_t base = Memory::MainModuleBase();
    const auto text = Memory::GetSection(base, ".text");
    const auto rdata = Memory::GetSection(base, ".rdata");
    if (!text.Base || !rdata.Base) return false;

    const wchar_t* needle = L"StaticConstructObjectSafe - '%s' must be constructed inside '%s'";
    const size_t needleBytes = wcslen(needle) * sizeof(wchar_t);
    const uintptr_t rdataBase = reinterpret_cast<uintptr_t>(rdata.Base);
    const uintptr_t textBase = reinterpret_cast<uintptr_t>(text.Base);

    uintptr_t strAddr = 0;
    for (size_t i = 0; i + needleBytes < rdata.Size; i += 2) {
        if (memcmp(rdata.Base + i, needle, needleBytes) == 0) {
            strAddr = rdataBase + i;
            break;
        }
    }
    if (!strAddr) {
        Logger::Warn("Could not find StaticConstructObjectSafe string");
        return false;
    }

    uintptr_t xrefAddr = 0;
    for (size_t i = 0; i + 7 < text.Size; ++i) {
        if ((text.Base[i] == 0x48 || text.Base[i] == 0x4C) &&
            text.Base[i + 1] == 0x8D && (text.Base[i + 2] & 0xC7) == 0x05) {
            const int32_t disp = *reinterpret_cast<const int32_t*>(text.Base + i + 3);
            if (textBase + i + 7 + disp == strAddr) {
                xrefAddr = textBase + i;
                break;
            }
        }
    }
    if (!xrefAddr) {
        Logger::Warn("Could not find xref to StaticConstructObjectSafe string (strAddr=0x%llX)",
                     static_cast<unsigned long long>(strAddr));
        return false;
    }

    const auto* p = reinterpret_cast<const uint8_t*>(xrefAddr);
    uintptr_t lastCallTarget = 0;
    for (size_t i = 0; i < 0x180; ++i) {
        if (p[i] == 0xE8 || p[i] == 0xE9) {
            const int32_t disp = *reinterpret_cast<const int32_t*>(p + i + 1);
            const uintptr_t target = (xrefAddr + i + 5) + disp;
            if (target >= textBase && target < textBase + text.Size) {
                lastCallTarget = target;
                if (p[i] == 0xE9) break; // tail-call to StaticConstructObject
            }
        }
        if (p[i] == 0xC3 && lastCallTarget != 0) break;
    }
    if (!lastCallTarget) {
        Logger::Warn("Could not find StaticConstructObject call near xref RVA 0x%llX",
                     static_cast<unsigned long long>(xrefAddr - base));
        return false;
    }

    s_StaticConstructObject = reinterpret_cast<StaticConstructObjectFn>(lastCallTarget);
    Logger::Info("Resolved StaticConstructObject=0x%llX (RVA 0x%llX)",
                 static_cast<unsigned long long>(lastCallTarget),
                 static_cast<unsigned long long>(lastCallTarget - base));
    return true;
}

UObject* Engine::ConstructObject(UClass* cls, UObject* outer) {
    if (!cls || !s_StaticConstructObject) return nullptr;
    return s_StaticConstructObject(cls, outer, FName{ 0, 0 }, 0, nullptr, nullptr, nullptr, nullptr);
}

std::string Engine::GetNameString(FName name) {
    if (!s_GNames || !s_GNames->IsValid()) return {};
    if (name.Index < 0 || name.Index >= s_GNames->Num()) return {};
    FNameEntry* entry = (*s_GNames)[name.Index];
    if (!IsValidPtr(entry)) return {};
    std::string str = WideToAscii(entry->Name);
    if (name.Number > 0) {
        str += "_" + std::to_string(name.Number - 1);
    }
    return str;
}

FName Engine::FindFName(const char* name) {
    if (!name || !s_GNames || !s_GNames->IsValid()) return FName{ 0, 0 };
    for (int32_t i = 0; i < s_GNames->Num(); ++i) {
        FNameEntry* entry = (*s_GNames)[i];
        if (!IsValidPtr(entry)) continue;
        if (WideToAscii(entry->Name) == name) {
            return FName{ i, 0 };
        }
    }
    return FName{ 0, 0 };
}

std::string Engine::GetObjectName(const UObject* obj) {
    if (!IsValidPtr(obj)) return {};
    return GetNameString(obj->Name);
}

std::string Engine::GetObjectFullName(const UObject* obj) {
    if (!IsValidPtr(obj) || !IsValidPtr(obj->Class)) return {};
    std::string clsName = GetObjectName(obj->Class);
    std::vector<std::string> chain;
    const UObject* cur = obj;
    for (int depth = 0; depth < 16 && IsValidPtr(cur); ++depth) {
        chain.push_back(GetObjectName(cur));
        cur = cur->Outer;
    }
    std::string out = clsName + " ";
    for (auto it = chain.rbegin(); it != chain.rend(); ++it) {
        if (it != chain.rbegin()) out += ".";
        out += *it;
    }
    return out;
}

UClass* Engine::FindClass(const char* className) {
    if (!className || !s_GObjects || !s_GObjects->IsValid()) return nullptr;
    for (int32_t i = 0; i < s_GObjects->Num(); ++i) {
        UObject* obj = (*s_GObjects)[i];
        if (!IsValidPtr(obj) || !IsValidPtr(obj->Class)) continue;
        if (GetObjectName(obj->Class) == "Class" && GetObjectName(obj) == className) {
            return static_cast<UClass*>(obj);
        }
    }
    return nullptr;
}

bool Engine::IsA(const UObject* obj, const UClass* targetClass) {
    if (!IsValidPtr(obj) || !IsValidPtr(targetClass)) return false;
    for (const UStruct* s = obj->Class; IsValidPtr(s);
         s = static_cast<const UStruct*>(s->SuperField)) {
        if (s == targetClass) return true;
    }
    return false;
}

bool Engine::IsObjectAlive(const UObject* obj) {
    if (!IsValidPtr(obj) || !s_GObjects || !s_GObjects->IsValid()) return false;
    if (!Memory::IsReadable(obj, sizeof(UObject))) return false;
    const int32_t idx = obj->ObjectInternalInteger;
    if (idx < 0 || idx >= s_GObjects->Num()) return false;
    if ((*s_GObjects)[idx] != obj) return false;
    if (!IsValidPtr(obj->Class) || !Memory::IsReadable(obj->Class, sizeof(UClass))) return false;
    return true;
}

bool Engine::IsActorValid(const UObject* actor) {
    if (!IsObjectAlive(actor)) return false;
    // UActor::bDeleteMe is at +0xF8, BitMask=0x10 (verified from Engine_classes.hpp).
    const auto* bytes = reinterpret_cast<const uint8_t*>(actor);
    if (!Memory::IsReadable(bytes + 0xF8, sizeof(uint32_t))) return false;
    const uint32_t actorFlags = *reinterpret_cast<const uint32_t*>(bytes + 0xF8);
    if ((actorFlags & 0x10u) != 0) return false; // bDeleteMe
    const std::string name = GetObjectName(actor);
    if (name.empty() || name.rfind("Default__", 0) == 0) return false;
    if (name.find("Archetype") != std::string::npos) return false;
    return true;
}

UObject* Engine::FindLiveInstanceOfClass(const char* className) {
    UClass* targetCls = FindClass(className);
    if (!targetCls || !s_GObjects || !s_GObjects->IsValid()) return nullptr;
    for (int32_t i = s_GObjects->Num() - 1; i >= 0; --i) {
        UObject* obj = (*s_GObjects)[i];
        if (!IsValidPtr(obj)) continue;
        if (!IsA(obj, targetCls)) continue;
        const std::string name = GetObjectName(obj);
        if (name.empty() || name.rfind("Default__", 0) == 0) continue;
        if (name.find("Archetype") != std::string::npos) continue;
        return obj;
    }
    return nullptr;
}

UObject* Engine::FindNewestLiveActorOfClass(const char* className, const UObject* excludeObj) {
    UClass* targetCls = FindClass(className);
    if (!targetCls || !s_GObjects || !s_GObjects->IsValid()) return nullptr;
    for (int32_t i = s_GObjects->Num() - 1; i >= 0; --i) {
        UObject* obj = (*s_GObjects)[i];
        if (!obj || obj == excludeObj) continue;
        if (!IsValidPtr(obj)) continue;
        if (!IsA(obj, targetCls)) continue;
        if (!IsActorValid(obj)) continue;
        return obj;
    }
    return nullptr;
}

std::vector<UObject*> Engine::FindAllLiveInstancesOfClass(const char* className) {
    std::vector<UObject*> out;
    UClass* targetCls = FindClass(className);
    if (!targetCls || !s_GObjects || !s_GObjects->IsValid()) return out;
    for (int32_t i = 0; i < s_GObjects->Num(); ++i) {
        UObject* obj = (*s_GObjects)[i];
        if (!IsValidPtr(obj)) continue;
        if (!IsA(obj, targetCls)) continue;
        const std::string name = GetObjectName(obj);
        if (name.rfind("Default__", 0) == 0) continue;
        out.push_back(obj);
    }
    return out;
}

UFunction* Engine::FindFunction(UClass* cls, const char* funcName) {
    if (!IsValidPtr(cls) || !funcName) return nullptr;
    for (UStruct* s = cls; IsValidPtr(s);
         s = static_cast<UStruct*>(s->SuperField)) {
        for (UField* f = s->Children; IsValidPtr(f); f = f->Next) {
            if (GetObjectName(f) == funcName && IsValidPtr(f->Class) && GetObjectName(f->Class) == "Function") {
                return static_cast<UFunction*>(f);
            }
        }
    }
    return nullptr;
}

void Engine::CalibratePropertyOffset() {
    if (s_PropertyOffsetField >= 0) return;
    UClass* objClass = FindClass("Object");
    if (!objClass) return;
    for (UField* f = objClass->Children; f && Memory::IsReadable(f, sizeof(UField)); f = f->Next) {
        if (GetObjectName(f) == "Outer") {
            const auto* bytes = reinterpret_cast<const uint8_t*>(f);
            for (int32_t off = 0x60; off <= 0xB8; off += 4) {
                if (!Memory::IsReadable(bytes + off, sizeof(int32_t))) break;
                const int32_t val = *reinterpret_cast<const int32_t*>(bytes + off);
                if (val == static_cast<int32_t>(offsetof(UObject, Outer))) {
                    s_PropertyOffsetField = off;
                    Logger::Info("Calibrated UProperty::Offset field at +0x%X", off);
                    return;
                }
            }
        }
    }
    s_PropertyOffsetField = 0x98;
    Logger::Warn("Using fallback UProperty::Offset field at +0x98");
}

int32_t Engine::FindPropertyOffset(UClass* cls, const char* propName) {
    if (!IsValidPtr(cls) || !propName) return -1;
    if (s_PropertyOffsetField < 0) CalibratePropertyOffset();
    for (UStruct* s = cls; IsValidPtr(s);
         s = static_cast<UStruct*>(s->SuperField)) {
        for (UField* f = s->Children; IsValidPtr(f); f = f->Next) {
            if (GetObjectName(f) == propName) {
                const auto* bytes = reinterpret_cast<const uint8_t*>(f);
                return *reinterpret_cast<const int32_t*>(bytes + s_PropertyOffsetField);
            }
        }
    }
    return -1;
}

int Engine::CountLiveInstancesOfClass(const char* className) {
    UClass* targetCls = FindClass(className);
    if (!targetCls || !s_GObjects || !s_GObjects->IsValid()) return 0;
    int count = 0;
    for (int32_t i = 0; i < s_GObjects->Num(); ++i) {
        UObject* obj = (*s_GObjects)[i];
        if (!obj || !Memory::IsReadable(obj, sizeof(UObject))) continue;
        if (!IsA(obj, targetCls)) continue;
        const std::string name = GetObjectName(obj);
        if (name.rfind("Default__", 0) == 0) continue;
        ++count;
    }
    return count;
}

int32_t Engine::GetObjectCount() {
    if (!s_GObjects || !s_GObjects->IsValid()) return 0;
    return s_GObjects->Num();
}

int32_t Engine::GetNameCount() {
    if (!s_GNames || !s_GNames->IsValid()) return 0;
    return s_GNames->Num();
}

int Engine::DumpObjects(const std::string& path) {
    if (!s_GObjects || !s_GObjects->IsValid()) return 0;
    std::ofstream out(path, std::ios::trunc);
    if (!out.is_open()) return 0;
    int count = 0;
    for (int32_t i = 0; i < s_GObjects->Num(); ++i) {
        UObject* obj = (*s_GObjects)[i];
        if (!obj || !Memory::IsReadable(obj, sizeof(UObject))) continue;
        out << "[" << i << "] 0x" << std::hex << reinterpret_cast<uintptr_t>(obj) << std::dec
            << " " << GetObjectFullName(obj) << "\n";
        ++count;
    }
    Logger::Info("Dumped %d UE3 objects to %s", count, path.c_str());
    return count;
}

int Engine::DumpClasses(const std::string& path) {
    if (!s_GObjects || !s_GObjects->IsValid()) return 0;
    std::ofstream out(path, std::ios::trunc);
    if (!out.is_open()) return 0;
    int count = 0;
    for (int32_t i = 0; i < s_GObjects->Num(); ++i) {
        UObject* obj = (*s_GObjects)[i];
        if (!obj || !Memory::IsReadable(obj, sizeof(UObject)) || !obj->Class) continue;
        if (GetObjectName(obj->Class) != "Class") continue;
        out << "[" << i << "] " << GetObjectFullName(obj) << "\n";
        ++count;
    }
    Logger::Info("Dumped %d UE3 classes to %s", count, path.c_str());
    return count;
}

}
