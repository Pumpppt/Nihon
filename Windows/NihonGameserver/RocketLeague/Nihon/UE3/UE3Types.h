#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace NihonGS::UE3 {

template <typename T>
struct TArray {
    T* Data = nullptr;
    int32_t Count = 0;
    int32_t Max = 0;

    bool IsValid() const { return Data != nullptr && Count >= 0 && Max >= Count; }
    int32_t Num() const { return Count; }
    T& operator[](int32_t index) { return Data[index]; }
    const T& operator[](int32_t index) const { return Data[index]; }
};

struct FString : TArray<wchar_t> {
    FString() = default;
    explicit FString(const wchar_t* str) {
        if (str) {
            Data = const_cast<wchar_t*>(str);
            Count = static_cast<int32_t>(wcslen(str)) + 1;
            Max = Count;
        }
    }
};

struct FNameEntry {
    uint64_t Flags;
    int32_t Index;
    int32_t Pad;
    FNameEntry* HashNext;
    wchar_t Name[1024];
};

static_assert(offsetof(FNameEntry, Name) == 0x18, "FNameEntry::Name must be at +0x18");

struct FName {
    int32_t Index = 0;
    int32_t Number = 0;
};

struct UClass;
struct UFunction;

struct UObject {
    void** VfTable;
    void* HashNext;
    uint64_t ObjectFlags;
    void* HashOuterNext;
    void* StateFrame;
    void* Linker;
    int64_t LinkerIndex;
    int32_t ObjectInternalInteger;
    int32_t NetIndex;
    UObject* Outer;
    FName Name;
    UClass* Class;
    UObject* ObjectArchetype;
};

static_assert(offsetof(UObject, Class) == 0x50, "UObject::Class must be at +0x50");
static_assert(sizeof(UObject) == 0x60, "UObject size must be 0x60");

struct UField : UObject {
    UField* Next;
    uint64_t Pad68;
};

struct UStruct : UField {
    uint8_t Pad70[0x10];
    UField* SuperField;
    UField* Children;
    int32_t PropertySize;
};

static_assert(offsetof(UStruct, SuperField) == 0x80, "UStruct::SuperField must be at +0x80");

struct UClass : UStruct {};
struct UFunction : UStruct {};

}
