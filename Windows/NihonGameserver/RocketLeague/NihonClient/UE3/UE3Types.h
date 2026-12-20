#pragma once

#include <cstdint>
#include <string>

namespace NihonConsole::UE3 {

template <typename T>
struct TArray {
    T* Data = nullptr;
    int32_t Count = 0;
    int32_t Max = 0;

    bool IsValid() const {
        return Data != nullptr && Count >= 0 && Max >= Count;
    }

    int32_t Num() const { return Count; }

    T& operator[](int32_t index) { return Data[index]; }
    const T& operator[](int32_t index) const { return Data[index]; }
};

struct FString : TArray<wchar_t> {
    FString() = default;
    FString(const wchar_t* str) {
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

    FName() = default;
    explicit FName(int32_t idx, int32_t num = 0) : Index(idx), Number(num) {}

    bool operator==(const FName& other) const {
        return Index == other.Index && Number == other.Number;
    }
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

static_assert(offsetof(UObject, ObjectInternalInteger) == 0x38, "UObject::ObjectInternalInteger must be at +0x38");
static_assert(offsetof(UObject, Outer) == 0x40, "UObject::Outer must be at +0x40");
static_assert(offsetof(UObject, Name) == 0x48, "UObject::Name must be at +0x48");
static_assert(offsetof(UObject, Class) == 0x50, "UObject::Class must be at +0x50");
static_assert(sizeof(UObject) == 0x60, "UObject size must be 0x60");

struct UField : UObject {
    UField* Next;
    uint64_t Pad68;
};

static_assert(sizeof(UField) == 0x70, "UField size must be 0x70");

struct UStruct : UField {
    uint8_t Pad70[0x10];
    UField* SuperField;
    UField* Children;
    int32_t PropertySize;
};

static_assert(offsetof(UStruct, SuperField) == 0x80, "UStruct::SuperField must be at +0x80");
static_assert(offsetof(UStruct, Children) == 0x88, "UStruct::Children must be at +0x88");

struct UClass : UStruct {};
struct UProperty : UField {};
struct UFunction : UStruct {};

}
