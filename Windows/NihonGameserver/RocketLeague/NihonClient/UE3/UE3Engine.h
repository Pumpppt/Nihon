#pragma once

#include "UE3Types.h"
#include <cstdint>
#include <string>

namespace NihonConsole::UE3 {

using StaticConstructObjectFn = UObject* (*)(
    UClass* cls,
    UObject* outer,
    FName name,
    uint64_t flags,
    UObject* templateObj,
    void* errorDevice,
    UObject* subobjectRoot,
    void* instanceGraph
);

using ProcessEventFn = void (*)(
    UObject* obj,
    UFunction* func,
    void* parms,
    void* result
);

class Engine {
public:
    static bool Init();
    static bool IsReady();

    static TArray<FNameEntry*>* GNames();
    static TArray<UObject*>* GObjects();

    static std::string GetNameString(FName name);
    static std::string GetObjectName(const UObject* obj);
    static std::string GetObjectFullName(const UObject* obj);

    static int32_t FindNameIndex(const wchar_t* name);
    static UObject* FindObjectByFullName(const std::string& fullName);
    static UClass* FindClass(const char* className);
    static UObject* FindLiveInstanceOfClass(const char* className);
    static UFunction* FindFunction(UClass* cls, const char* funcName);

    static bool IsA(const UObject* obj, const UClass* targetClass);
    static int32_t FindPropertyOffset(UClass* cls, const char* propName);

    static UObject* ConstructObject(UClass* cls, UObject* outer);
    static bool CallProcessEvent(UObject* obj, UFunction* func, void* parms);

private:
    static bool ResolveGlobals();
    static bool ResolveStaticConstructObject();
    static bool ResolveProcessEvent();
    static bool CalibratePropertyOffset();

    static inline TArray<FNameEntry*>* s_GNames = nullptr;
    static inline TArray<UObject*>* s_GObjects = nullptr;
    static inline StaticConstructObjectFn s_StaticConstructObject = nullptr;
    static inline ProcessEventFn s_ProcessEvent = nullptr;
    static inline int32_t s_PropertyOffsetField = -1;
};

}
