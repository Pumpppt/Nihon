#pragma once
#include <string>
#include <string_view>

namespace Nihon
{
    namespace Redirection
    {
        struct UrlView
        {
            std::wstring_view host;  // no userinfo, no port
            std::wstring_view path;  // up to '?' or '#'
            std::wstring_view tail;  // path + query + fragment, exactly as in the source url
        };

        // Zero allocation. Views point into `url`.
        bool SplitUrl(std::wstring_view url, UrlView& out);

        // Normalises the configured lists and computes the backend base. Call once after Options::Load(),
        // before any hook is installed. Everything on the hot path reads plain globals afterwards: no
        // function-local statics (their init guard needs TLS, which a manually mapped image doesn't have).
        void Prepare();

        // Mode aware. Host lists match whole domain labels (`ol.epicgames.com` matches `a.ol.epicgames.com`
        // and `ol.epicgames.com`, never `xol.epicgames.com`). A request that already targets the backend is
        // never redirected again.
        bool ShouldRedirect(std::wstring_view host, std::wstring_view path);

        // scheme://authority of Options::BackendUrl, without a trailing slash.
        const std::wstring& BackendBase();
        const std::string& BackendBaseNarrow();
    }
}
