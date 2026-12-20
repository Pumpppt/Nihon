#include "Redirection.h"
#include "Options.h"
#include <vector>

namespace Nihon
{
    namespace Redirection
    {
        namespace
        {
            std::string g_base;
            std::string g_backendHost;
            std::vector<std::string> g_hosts;
            std::vector<std::string> g_paths;
            std::vector<std::string> g_pathsDev;
            bool g_prepared = false;

            char Lower(char c)
            {
                return (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c;
            }

            bool EqualsCaseless(std::string_view a, std::string_view b)
            {
                if (a.size() != b.size())
                    return false;
                for (size_t i = 0; i < a.size(); i++)
                    if (Lower(a[i]) != Lower(b[i]))
                        return false;
                return true;
            }

            // `domain` already lower case without a leading dot.
            bool HostMatches(std::string_view host, const std::string& domain)
            {
                if (domain.empty() || domain.size() > host.size())
                    return false;

                std::string_view tailOfHost = host.substr(host.size() - domain.size());
                if (!EqualsCaseless(tailOfHost, domain))
                    return false;

                return host.size() == domain.size() || host[host.size() - domain.size() - 1] == '.';
            }

            bool PathMatches(std::string_view path, const std::string& prefix)
            {
                if (prefix.empty() || prefix.size() > path.size())
                    return false;
                return EqualsCaseless(path.substr(0, prefix.size()), prefix);
            }

            std::string NormalizeDomain(std::string value)
            {
                while (!value.empty() && (value.front() == '*' || value.front() == '.'))
                    value.erase(value.begin());
                while (!value.empty() && (value.back() == '.' || value.back() == ' '))
                    value.pop_back();
                for (char& c : value)
                    c = Lower(c);
                return value;
            }

            std::string Authority(const std::string& url, std::string* baseOut)
            {
                size_t scheme = url.find("://");
                size_t authorityStart = scheme == std::string::npos ? 0 : scheme + 3;
                size_t authorityEnd = url.find_first_of("/?#", authorityStart);
                std::string base = authorityEnd == std::string::npos ? url : url.substr(0, authorityEnd);
                if (baseOut)
                    *baseOut = base;
                return base.substr(authorityStart);
            }
        }

        bool SplitUrl(std::string_view url, UrlView& out)
        {
            size_t scheme = url.find("://");
            size_t authorityStart = (scheme == std::string_view::npos) ? 0 : scheme + 3;

            size_t authorityEnd = url.find_first_of("/?#", authorityStart);
            if (authorityEnd == std::string_view::npos)
                authorityEnd = url.size();

            std::string_view authority = url.substr(authorityStart, authorityEnd - authorityStart);

            size_t at = authority.rfind('@');
            if (at != std::string_view::npos)
                authority.remove_prefix(at + 1);

            // [v6]:port keeps brackets, host:port strips port
            size_t colon = authority.rfind(':');
            size_t bracket = authority.rfind(']');
            if (colon != std::string_view::npos && (bracket == std::string_view::npos || colon > bracket))
                out.host = authority.substr(0, colon);
            else
                out.host = authority;

            out.tail = url.substr(authorityEnd);
            size_t queryStart = out.tail.find_first_of("?#");
            out.path = queryStart == std::string_view::npos ? out.tail : out.tail.substr(0, queryStart);
            if (out.path.empty())
                out.path = std::string_view("/", 1);
            return !out.host.empty();
        }

        void Prepare()
        {
            g_hosts.clear();
            g_paths.clear();
            g_pathsDev.clear();

            for (const auto& host : Options::RedirectHosts)
            {
                std::string normalized = NormalizeDomain(host);
                if (!normalized.empty())
                    g_hosts.push_back(std::move(normalized));
            }

            for (const auto& path : Options::RedirectPaths)
                if (!path.empty())
                    g_paths.push_back(path);

            for (const auto& path : Options::RedirectPathsDev)
                if (!path.empty())
                    g_pathsDev.push_back(path);

            std::string host = Authority(Options::BackendUrl, &g_base);
            size_t colon = host.rfind(':');
            if (colon != std::string::npos && host.find(']', colon) == std::string::npos)
                host.erase(colon);
            g_backendHost = NormalizeDomain(host);
            g_prepared = true;
        }

        bool ShouldRedirect(std::string_view host, std::string_view path)
        {
            if (!g_prepared)
                return false;

            // Never redirect requests already aimed at our backend
            if (!g_backendHost.empty() && EqualsCaseless(host, g_backendHost))
                return false;

            switch (Options::Mode)
            {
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

        const std::string& BackendBase()
        {
            return g_base;
        }
    }
}
