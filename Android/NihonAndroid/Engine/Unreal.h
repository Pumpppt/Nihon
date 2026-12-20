#pragma once
#include <cstdint>
#include <string>
#include "Patchfinder.h"

namespace Nihon
{
    namespace Unreal
    {
        // On Android UE4/UE5 and EOS SDK, TCHAR is UTF-16 (char16_t), NOT wchar_t (4 bytes on Android).
        struct FString
        {
            char16_t* Data = nullptr;
            int32_t Length = 0;
            int32_t MaxSize = 0;

            static std::string ToUtf8(const FString* str);
            static FString FromUtf8Heap(const char* utf8);
            static void FreeHeap(FString* str);
        };

        class FCurlHttpRequest
        {
        public:
            void** VTable;

            static constexpr int MaxSetURLCandidates = 6;
            static inline uint32_t UrlOffset[2] = {};
            static inline int64_t GetUrlSlot[2] = {-1, -1};
            static inline int64_t SetURLCandidates[2][MaxSetURLCandidates] = {};
            static inline int SetURLCandidateCount[2] = {};
            static inline int SetURLCandidatePos[2] = {};

            static void PreInitializeFromVTable(bool isEos, void** vtable);

            static inline bool (*ProcessRequestOG)(FCurlHttpRequest* self) = nullptr;
            static inline bool (*ProcessRequestOG__EOS)(FCurlHttpRequest* self) = nullptr;

            // Swaps the request URL for the backend URL when it matches redirect rules.
            bool RedirectRequest(bool isEos);

        private:
            void InitializeURLIndex(bool isEos);
            bool ReadCurrentUrl(bool isEos, std::string& outUtf8);
            bool CallSetURL(const FString& url, int64_t index);
        };
    }
}
