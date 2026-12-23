#pragma once
#include <string>
#include <string_view>

namespace Nihon
{
    namespace Redirection
    {
        struct UrlView
        {
            std::wstring_view host;
            std::wstring_view path;
            std::wstring_view tail;
        };

        bool SplitUrl(std::wstring_view url, UrlView& out);

        void Prepare();

        bool ShouldRedirect(std::wstring_view host, std::wstring_view path);

        const std::wstring& BackendBase();
        const std::string& BackendBaseNarrow();
        bool BackendUsesTls();
    }
}
