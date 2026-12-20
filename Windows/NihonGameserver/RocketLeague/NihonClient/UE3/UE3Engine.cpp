#include "UE3Engine.h"
#include "../Core/Logger.h"
#include "../Core/Memory.h"

#include <cstring>

namespace NihonConsole::UE3 {

static std::string WideToAscii(const wchar_t* wstr) {
    if (!wstr) {
        return {};
    }
    std::string out;
    out.reserve(64);
    for (size_t i = 0; i < 512 && wstr[i] != L'\0'; ++i) {
        wchar_t ch = wstr[i];
        out.push_back((ch >= 0 && ch < 128) ? static_cast<char>(ch) : '?');
    }
    return out;
}

bool Engine::Init() {
    if (IsReady()) {
        return true;
    }

    if (!ResolveGlobals()) {
        return false;
    }

    if (!s_GNames->IsValid() || !s_GObjects->IsValid() || s_GNames->Num() < 100 || s_GObjects->Num() < 100) {
        return false;
    }

    ResolveStaticConstructObject();
    ResolveProcessEvent();
    CalibratePropertyOffset();

    return IsReady();
}

bool Engine::IsReady() {
    return s_GNames != nullptr && s_GObjects != nullptr &&
           s_GNames->IsValid() && s_GObjects->IsValid() &&
           s_GNames->Num() > 100 && s_GObjects->Num() > 100;
}

TArray<FNameEntry*>* Engine::GNames() { return s_GNames; }
TArray<UObject*>* Engine::GObjects() { return s_GObjects; }

bool Engine::ResolveGlobals() {
    if (s_GNames && s_GObjects) {
        return true;
    }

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
        Logger::Error("Failed to find GNames signature in .text");
        return false;
    }

    const uintptr_t gnamesAddr = Memory::ResolveRipRelative(hit, 3, 7);
    const uintptr_t gobjectsAddr = gnamesAddr + 0x48;

    s_GNames = reinterpret_cast<TArray<FNameEntry*>*>(gnamesAddr);
    s_GObjects = reinterpret_cast<TArray<UObject*>*>(gobjectsAddr);

    Logger::Info("Resolved GNames=0x%llX (RVA 0x%llX), GObjects=0x%llX (RVA 0x%llX)",
                 static_cast<unsigned long long>(gnamesAddr),
                 static_cast<unsigned long long>(gnamesAddr - base),
                 static_cast<unsigned long long>(gobjectsAddr),
                 static_cast<unsigned long long>(gobjectsAddr - base));
    return true;
}

bool Engine::ResolveStaticConstructObject() {
    if (s_StaticConstructObject) {
        return true;
    }

    const uintptr_t base = Memory::MainModuleBase();
    const auto text = Memory::GetSection(base, ".text");
    const auto rdata = Memory::GetSection(base, ".rdata");
    if (!text.Base || !rdata.Base) {
        return false;
    }

    const uintptr_t strAddr = Memory::FindWideString(rdata, L"StaticConstructObjectSafe - '%s' must be constructed inside '%s'");
    if (!strAddr) {
        Logger::Warn("Could not find StaticConstructObjectSafe anchor string");
        return false;
    }

    const uintptr_t xref = Memory::FindLeaXref(text, strAddr);
    if (!xref) {
        Logger::Warn("Could not find LEA xref to StaticConstructObjectSafe anchor");
        return false;
    }

    const auto* code = reinterpret_cast<const uint8_t*>(xref);
    uintptr_t lastCallTarget = 0;
    for (size_t i = 0; i < 0xC0; ++i) {
        if (code[i] == 0xE8) {
            uintptr_t target = Memory::ResolveRipRelative(xref + i, 1, 5);
            if (target >= reinterpret_cast<uintptr_t>(text.Base) &&
                target < reinterpret_cast<uintptr_t>(text.Base + text.Size)) {
                lastCallTarget = target;
            }
        }

        if (code[i] == 0xC3) {
            break;
        }
    }

    if (lastCallTarget) {
        s_StaticConstructObject = reinterpret_cast<StaticConstructObjectFn>(lastCallTarget);
        Logger::Info("Resolved StaticConstructObject=0x%llX (RVA 0x%llX)",
                     static_cast<unsigned long long>(lastCallTarget),
                     static_cast<unsigned long long>(lastCallTarget - base));
        return true;
    }

    Logger::Warn("Failed to locate StaticConstructObject call");
    return false;
}

bool Engine::ResolveProcessEvent() {
    if (s_ProcessEvent) {
        return true;
    }
    if (!s_GObjects || !s_GObjects->IsValid()) {
        return false;
    }

    UObject* sample = nullptr;
    for (int32_t i = 0; i < s_GObjects->Num(); ++i) {
        UObject* obj = (*s_GObjects)[i];
        if (obj && Memory::IsReadable(obj, sizeof(UObject)) && Memory::IsReadable(obj->VfTable, 75 * sizeof(void*))) {
            sample = obj;
            break;
        }
    }
    if (!sample) {
        return false;
    }

    static const uint8_t kPrologue[] = { 0x40, 0x55, 0x41, 0x56, 0x41, 0x57, 0x48, 0x81, 0xEC };
    const uintptr_t base = Memory::MainModuleBase();

    for (int idx : { 67, 68, 69, 66, 70 }) {
        void* fn = sample->VfTable[idx];
        if (Memory::IsReadable(fn, sizeof(kPrologue)) && std::memcmp(fn, kPrologue, sizeof(kPrologue)) == 0) {
            s_ProcessEvent = reinterpret_cast<ProcessEventFn>(fn);
            Logger::Info("Resolved ProcessEvent via vtable[%d] = 0x%llX (RVA 0x%llX)",
                         idx,
                         static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(fn)),
                         static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(fn) - base));
            return true;
        }
    }

    s_ProcessEvent = reinterpret_cast<ProcessEventFn>(sample->VfTable[67]);
    Logger::Warn("Using fallback ProcessEvent vtable[67] = 0x%llX",
                 static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(s_ProcessEvent)));
    return s_ProcessEvent != nullptr;
}

bool Engine::CalibratePropertyOffset() {
    if (s_PropertyOffsetField >= 0) {
        return true;
    }

    UClass* objClass = FindClass("Object");
    if (!objClass) {
        s_PropertyOffsetField = 0x94;
        return false;
    }

    UField* outerProp = nullptr;
    UField* nameProp = nullptr;
    UField* classProp = nullptr;

    for (UField* f = objClass->Children; f && Memory::IsReadable(f, sizeof(UField)); f = f->Next) {
        const std::string n = GetObjectName(f);
        if (n == "Outer") outerProp = f;
        else if (n == "Name") nameProp = f;
        else if (n == "Class") classProp = f;
    }

    if (outerProp && nameProp && classProp &&
        Memory::IsReadable(outerProp, 0xC0) &&
        Memory::IsReadable(nameProp, 0xC0) &&
        Memory::IsReadable(classProp, 0xC0)) {
        for (int32_t off = 0x70; off <= 0xB8; off += 4) {
            const int32_t vOuter = *reinterpret_cast<const int32_t*>(reinterpret_cast<const uint8_t*>(outerProp) + off);
            const int32_t vName = *reinterpret_cast<const int32_t*>(reinterpret_cast<const uint8_t*>(nameProp) + off);
            const int32_t vClass = *reinterpret_cast<const int32_t*>(reinterpret_cast<const uint8_t*>(classProp) + off);
            if (vOuter == 0x40 && vName == 0x48 && vClass == 0x50) {
                s_PropertyOffsetField = off;
                Logger::Info("Calibrated UProperty::Offset field at +0x%X", off);
                return true;
            }
        }
    }

    s_PropertyOffsetField = 0x94;
    Logger::Warn("Could not auto-calibrate UProperty::Offset, defaulting to +0x%X", s_PropertyOffsetField);
    return false;
}

std::string Engine::GetNameString(FName name) {
    if (!s_GNames || !s_GNames->IsValid()) {
        return {};
    }
    if (name.Index < 0 || name.Index >= s_GNames->Num()) {
        return {};
    }
    FNameEntry* entry = (*s_GNames)[name.Index];
    if (!entry || !Memory::IsReadable(entry, 0x20)) {
        return {};
    }
    std::string str = WideToAscii(entry->Name);
    if (name.Number > 0) {
        str += "_" + std::to_string(name.Number - 1);
    }
    return str;
}

std::string Engine::GetObjectName(const UObject* obj) {
    if (!obj || !Memory::IsReadable(obj, sizeof(UObject))) {
        return {};
    }
    return GetNameString(obj->Name);
}

std::string Engine::GetObjectFullName(const UObject* obj) {
    if (!obj || !Memory::IsReadable(obj, sizeof(UObject)) || !obj->Class) {
        return {};
    }
    std::string name = GetObjectName(obj);
    for (UObject* outer = obj->Outer; outer && Memory::IsReadable(outer, sizeof(UObject)); outer = outer->Outer) {
        name = GetObjectName(outer) + "." + name;
    }
    return GetObjectName(obj->Class) + " " + name;
}

int32_t Engine::FindNameIndex(const wchar_t* name) {
    if (!name || !s_GNames || !s_GNames->IsValid()) {
        return -1;
    }
    for (int32_t i = 0; i < s_GNames->Num(); ++i) {
        FNameEntry* entry = (*s_GNames)[i];
        if (!entry || !Memory::IsReadable(entry, 0x20)) {
            continue;
        }
        if (_wcsicmp(entry->Name, name) == 0) {
            return i;
        }
    }
    return -1;
}

UObject* Engine::FindObjectByFullName(const std::string& fullName) {
    if (!s_GObjects || !s_GObjects->IsValid()) {
        return nullptr;
    }
    for (int32_t i = 0; i < s_GObjects->Num(); ++i) {
        UObject* obj = (*s_GObjects)[i];
        if (!obj || !Memory::IsReadable(obj, sizeof(UObject))) {
            continue;
        }
        if (GetObjectFullName(obj) == fullName) {
            return obj;
        }
    }
    return nullptr;
}

UClass* Engine::FindClass(const char* className) {
    if (!className || !s_GObjects || !s_GObjects->IsValid()) {
        return nullptr;
    }
    for (int32_t i = 0; i < s_GObjects->Num(); ++i) {
        UObject* obj = (*s_GObjects)[i];
        if (!obj || !Memory::IsReadable(obj, sizeof(UObject)) || !obj->Class) {
            continue;
        }
        if (GetObjectName(obj->Class) == "Class" && GetObjectName(obj) == className) {
            return static_cast<UClass*>(obj);
        }
    }
    return nullptr;
}

bool Engine::IsA(const UObject* obj, const UClass* targetClass) {
    if (!obj || !targetClass || !Memory::IsReadable(obj, sizeof(UObject))) {
        return false;
    }
    for (const UStruct* s = obj->Class; s && Memory::IsReadable(s, sizeof(UStruct));
         s = static_cast<const UStruct*>(s->SuperField)) {
        if (s == targetClass) {
            return true;
        }
    }
    return false;
}

UObject* Engine::FindLiveInstanceOfClass(const char* className) {
    UClass* targetCls = FindClass(className);
    if (!targetCls || !s_GObjects || !s_GObjects->IsValid()) {
        return nullptr;
    }
    for (int32_t i = 0; i < s_GObjects->Num(); ++i) {
        UObject* obj = (*s_GObjects)[i];
        if (!obj || !Memory::IsReadable(obj, sizeof(UObject))) {
            continue;
        }
        if (!IsA(obj, targetCls)) {
            continue;
        }
        const std::string name = GetObjectName(obj);
        if (name.rfind("Default__", 0) == 0) {
            continue;
        }
        return obj;
    }
    return nullptr;
}

UFunction* Engine::FindFunction(UClass* cls, const char* funcName) {
    if (!cls || !funcName) {
        return nullptr;
    }
    for (UStruct* s = cls; s && Memory::IsReadable(s, sizeof(UStruct));
         s = static_cast<UStruct*>(s->SuperField)) {
        for (UField* f = s->Children; f && Memory::IsReadable(f, sizeof(UField)); f = f->Next) {
            if (GetObjectName(f) == funcName && f->Class && GetObjectName(f->Class) == "Function") {
                return static_cast<UFunction*>(f);
            }
        }
    }
    return nullptr;
}

int32_t Engine::FindPropertyOffset(UClass* cls, const char* propName) {
    if (!cls || !propName || s_PropertyOffsetField < 0) {
        return -1;
    }
    for (UStruct* s = cls; s && Memory::IsReadable(s, sizeof(UStruct));
         s = static_cast<UStruct*>(s->SuperField)) {
        for (UField* f = s->Children; f && Memory::IsReadable(f, sizeof(UField)); f = f->Next) {
            if (GetObjectName(f) == propName && Memory::IsReadable(f, static_cast<size_t>(s_PropertyOffsetField + 4))) {
                return *reinterpret_cast<const int32_t*>(reinterpret_cast<const uint8_t*>(f) + s_PropertyOffsetField);
            }
        }
    }
    return -1;
}

UObject* Engine::ConstructObject(UClass* cls, UObject* outer) {
    if (!s_StaticConstructObject || !cls || !outer) {
        return nullptr;
    }
    return s_StaticConstructObject(cls, outer, FName(0, 0), 0, nullptr, nullptr, nullptr, nullptr);
}

bool Engine::CallProcessEvent(UObject* obj, UFunction* func, void* parms) {
    if (!s_ProcessEvent || !obj || !func) {
        return false;
    }
    s_ProcessEvent(obj, func, parms, nullptr);
    return true;
}

}
