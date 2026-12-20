#pragma once
#include "pch.h"
#include "Patchfinder.h"

namespace Nihon
{
    namespace Unreal
    {
        inline uint64_t FMemory__Realloc = 0;

        class FMemory
        {
        public:
            static __forceinline void* InternalRealloc(void* ptr, __int64 size, unsigned int alignment)
            {
                return ((void* (*&)(void*, __int64, unsigned int))FMemory__Realloc)(ptr, size, alignment);
            }

            template <typename T = void>
            static inline T* Realloc(void* ptr, uint64_t size, int32_t alignment = 0)
            {
                return (T*)InternalRealloc(ptr, size, alignment);
            }

            template <typename T>
            static inline T* ReallocForType(void* ptr, uint64_t count, int32_t size = sizeof(T))
            {
                return (T*)InternalRealloc(ptr, count * size, alignof(T));
            }

            template <typename T = void>
            static inline T* Malloc(uint64_t size, int32_t alignment = 0)
            {
                return Realloc<T>(nullptr, size, alignment);
            }

            template <typename T>
            static inline T* MallocForType(uint64_t count, int32_t size = sizeof(T))
            {
                return ReallocForType<T>(nullptr, count, size);
            }

            static inline void Free(void* ptr)
            {
                Realloc(ptr, 0, 0);
            }
        };

        class FString
        {
        public:
            wchar_t* String;
            uint32_t Length;
            uint32_t MaxSize;
            inline static const size_t npos = (size_t)-1;

            FString();
            FString(const char* other);
            FString(wchar_t* other);
            FString(uint32_t length);

            constexpr FString(const wchar_t* other)
            {
                if (other)
                {
                    MaxSize = Length = (uint32_t)std::wstring_view(other).size() + 1;
                    String = (wchar_t*)other;
                }
                else
                {
                    String = nullptr;
                    Length = MaxSize = 0;
                }
            }

            FString operator+(FString other);
            void operator+=(FString other);
            FString substr(size_t offset, size_t count = npos);
            size_t find(wchar_t c);
            size_t find(const wchar_t* needle);
            bool starts_with(const wchar_t* needle);
            bool ends_with(const wchar_t* needle);
            size_t find_first_of(wchar_t c);
            wchar_t* c_str();
            operator wchar_t*();
            void Dealloc();

        private:
            void AllocString();
        };

        inline FString backend;

        class FCurlHttpRequest
        {
        public:
            void** VTable;

            // vtable slots that look like SetURL(const FString&), best guess first. [0] game, [1] eos sdk.
            static constexpr int MaxSetURLCandidates = 4;
            static inline int64_t SetURLCandidates[2][MaxSetURLCandidates] = {};
            static inline int SetURLCandidateCount[2] = {};
            static inline int SetURLCandidatePos[2] = {};

            void InitializeURLIndex(bool isEos);
            FString GetURL();

            static inline bool (*ProcessRequestOG)(FCurlHttpRequest* self);
            static inline bool (*ProcessRequestOG__EOS)(FCurlHttpRequest* self);

            // Swaps the request url for the backend one when it matches the redirect rules. Never throws:
            // a fault inside is contained, counted, and after a few of them the vtable redirect for that
            // module turns itself off (the curl fallback, if installed, keeps working).
            bool RedirectRequest(bool isEos);

        private:
            void RedirectRequestImpl(bool isEos);
            bool CallSetURL(FString& url, int64_t index);
        };
    }
}
