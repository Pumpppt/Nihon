#include "Redirection.h"
#include "Options.h"
#include <cwctype>
#include <vector>

namespace Nihon
{
    namespace Redirection
    {
        namespace
        {

            std::wstring g_base;
            std::string g_baseNarrow;
            std::wstring g_backendHost;
            std::vector<std::wstring> g_hosts;
            std::vector<std::wstring> g_paths;
            std::vector<std::wstring> g_pathsDev;
            bool g_prepared = false;

            wchar_t Lower(wchar_t c)
            {
                return (c >= L'A' && c <= L'Z') ? (wchar_t)(c + 32) : c;
            }

            bool EqualsCaseless(std::wstring_view a, std::wstring_view b)
            {
                if (a.size() != b.size())
                    return false;
                for (size_t i = 0; i < a.size(); i++)
                    if (Lower(a[i]) != Lower(b[i]))
                        return false;
                return true;
            }

            bool HostMatches(std::wstring_view host, const std::wstring& domain)
            {
                if (domain.empty() || domain.size() > host.size())
                    return false;

                std::wstring_view tailOfHost = host.substr(host.size() - domain.size());
                if (!EqualsCaseless(tailOfHost, domain))
                    return false;

                return host.size() == domain.size() || host[host.size() - domain.size() - 1] == L'.';
            }

            bool PathMatches(std::wstring_view path, const std::wstring& prefix)
            {
                if (prefix.empty() || prefix.size() > path.size())
                    return false;
                return EqualsCaseless(path.substr(0, prefix.size()), prefix);
            }

            std::wstring NormalizeDomain(std::wstring value)
            {
                while (!value.empty() && (value.front() == L'*' || value.front() == L'.'))
                    value.erase(value.begin());
                while (!value.empty() && (value.back() == L'.' || value.back() == L' '))
                    value.pop_back();
                for (wchar_t& c : value)
                    c = Lower(c);
                return value;
            }

            std::wstring Authority(const std::wstring& url, std::wstring* baseOut)
            {
                size_t scheme = url.find(L"://");
                size_t authorityStart = scheme == std::wstring::npos ? 0 : scheme + 3;
                size_t authorityEnd = url.find_first_of(L"/?#", authorityStart);
                std::wstring base = authorityEnd == std::wstring::npos ? url : url.substr(0, authorityEnd);
                if (baseOut)
                    *baseOut = base;
                return base.substr(authorityStart);
            }

            std::string ToUtf8(const std::wstring& text)
            {
                if (text.empty())
                    return std::string();
                int length = WideCharToMultiByte(CP_UTF8, 0, text.c_str(), (int)text.size(), nullptr, 0, nullptr, nullptr);
                if (length <= 0)
                    return std::string();
                std::string result((size_t)length, '\0');
                WideCharToMultiByte(CP_UTF8, 0, text.c_str(), (int)text.size(), result.data(), length, nullptr, nullptr);
                return result;
            }
        }

        bool SplitUrl(std::wstring_view url, UrlView& out)
        {
            size_t scheme = url.find(L"://");
            if (scheme == std::wstring_view::npos)
                return false;

            size_t authorityStart = scheme + 3;
            size_t authorityEnd = url.find_first_of(L"/?#", authorityStart);
            if (authorityEnd == std::wstring_view::npos)
                authorityEnd = url.size();

            std::wstring_view authority = url.substr(authorityStart, authorityEnd - authorityStart);

            size_t at = authority.rfind(L'@');
            if (at != std::wstring_view::npos)
                authority.remove_prefix(at + 1);

            size_t colon = authority.rfind(L':');
            size_t bracket = authority.rfind(L']');
            if (colon != std::wstring_view::npos && (bracket == std::wstring_view::npos || colon > bracket))
                out.host = authority.substr(0, colon);
            else
                out.host = authority;

            out.tail = url.substr(authorityEnd);
            size_t queryStart = out.tail.find_first_of(L"?#");
            out.path = queryStart == std::wstring_view::npos ? out.tail : out.tail.substr(0, queryStart);
            if (out.path.empty())
                out.path = std::wstring_view(L"/", 1);
            return !out.host.empty();
        }

        void Prepare()
        {
            g_hosts.clear();
            g_paths.clear();
            g_pathsDev.clear();

            for (const auto& host : Options::RedirectHosts)
            {
                std::wstring normalized = NormalizeDomain(host);
                if (!normalized.empty())
                    g_hosts.push_back(std::move(normalized));
            }

            for (const auto& path : Options::RedirectPaths)
                if (!path.empty())
                    g_paths.push_back(path);

            for (const auto& path : Options::RedirectPathsDev)
                if (!path.empty())
                    g_pathsDev.push_back(path);

            std::wstring host = Authority(Options::BackendUrl, &g_base);
            size_t colon = host.rfind(L':');
            if (colon != std::wstring::npos && host.find(L']', colon) == std::wstring::npos)
                host.erase(colon);
            g_backendHost = NormalizeDomain(host);
            g_baseNarrow = ToUtf8(g_base);
            g_prepared = true;
        }

        bool ShouldRedirect(std::wstring_view host, std::wstring_view path)
        {
            if (!g_prepared)
                return false;

            if (!g_backendHost.empty() && EqualsCaseless(host, g_backendHost))
                return false;

            switch (Options::Mode)
            {
            case RedirectMode::Dumper:
                return false;

            case RedirectMode::All:
                return true;

            case RedirectMode::Hybrid:
                for (const auto& prefix : g_paths)
                    if (PathMatches(path, prefix))
                        return true;
                return false;

            case RedirectMode::Dev:
                for (const auto& prefix : g_pathsDev)
                    if (PathMatches(path, prefix))
                        return true;
                return false;

            default:
                for (const auto& domain : g_hosts)
                    if (HostMatches(host, domain))
                        return true;
                return false;
            }
        }

        const std::wstring& BackendBase()
        {
            return g_base;
        }

        const std::string& BackendBaseNarrow()
        {
            return g_baseNarrow;
        }

        bool BackendUsesTls()
        {
            if (g_base.size() >= 8 && EqualsCaseless(std::wstring_view(g_base.data(), 8), L"https://"))
                return true;
            if (g_base.size() >= 6 && EqualsCaseless(std::wstring_view(g_base.data(), 6), L"wss://"))
                return true;
            return false;
        }
    }
}
