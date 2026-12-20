#pragma once
#include <string>
#include <string_view>

namespace Nihon
{
    namespace Redirection
    {
        struct UrlView
        {
            std::string_view host; // no userinfo, no port
            std::string_view path; // up to '?' or '#'
            std::string_view tail; // path + query + fragment, exactly as in source url
        };

        // Zero allocation. Views point into `url`.
        bool SplitUrl(std::string_view url, UrlView& out);

        // Normalizes the configured lists and computes the backend base. Call once after Options::Load(),
        // before any hook is installed.
        void Prepare();

        // Mode-aware. Host lists match whole domain labels (`ol.epicgames.com` matches `a.ol.epicgames.com`
        // and `ol.epicgames.com`, never `xol.epicgames.com`). Requests already targeting the backend are
        // never redirected again.
        bool ShouldRedirect(std::string_view host, std::string_view path);

        // scheme://authority of Options::BackendUrl, without a trailing slash.
        const std::string& BackendBase();
    }
}
