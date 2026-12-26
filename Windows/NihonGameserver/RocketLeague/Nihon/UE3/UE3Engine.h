#pragma once

#include "UE3Types.h"
#include <string>
#include <vector>

namespace NihonGS::UE3 {

using ProcessEventFn = void (*)(UObject* obj, UFunction* func, void* parms, void* result);
using StaticConstructObjectFn = UObject* (*)(
    UClass* cls,
    UObject* outer,
    FName name,
    uint64_t setFlags,
    UObject* templateObj,
    void* error,
    UObject* subobjectRoot,
    void* instanceGraph
);

class Engine {
public:
    static bool Init();
    static bool IsReady();

    static std::string GetNameString(FName name);
    static FName FindFName(const char* name);
    static std::string GetObjectName(const UObject* obj);
    static std::string GetObjectFullName(const UObject* obj);
    static bool IsObjectAlive(const UObject* obj);
    static bool IsActorValid(const UObject* actor);
    static UClass* FindClass(const char* className);
    static UObject* FindLiveInstanceOfClass(const char* className);
    static UObject* FindNewestLiveActorOfClass(const char* className, const UObject* excludeObj = nullptr);
    static std::vector<UObject*> FindAllLiveInstancesOfClass(const char* className);
    static int CountLiveInstancesOfClass(const char* className);
    static UFunction* FindFunction(UClass* cls, const char* funcName);
    static int32_t FindPropertyOffset(UClass* cls, const char* propName);
    static bool IsA(const UObject* obj, const UClass* targetClass);
    static UObject* ConstructObject(UClass* cls, UObject* outer);

    static int32_t GetObjectCount();
    static int32_t GetNameCount();
    static int DumpObjects(const std::string& path);
    static int DumpClasses(const std::string& path);

private:
    static bool ResolveGlobals();
    static bool ResolveStaticConstructObject();
    static void CalibratePropertyOffset();

    static inline TArray<FNameEntry*>* s_GNames = nullptr;
    static inline TArray<UObject*>* s_GObjects = nullptr;
    static inline StaticConstructObjectFn s_StaticConstructObject = nullptr;
    static inline int32_t s_PropertyOffsetField = -1;
};

}
