#pragma once
#include <string>
#include <string_view>
#include "../Engine/Redirection.h"

namespace Nihon
{
    struct URL
    {
        std::string Protocol;
        std::string Separator;
        std::string Domain;
        std::string Port;
        std::string Path;
        std::string Query;

        explicit URL(std::string_view url)
        {
            size_t scheme = url.find("://");
            if (scheme != std::string_view::npos)
            {
                Protocol = std::string(url.substr(0, scheme));
                Separator = "://";
                url.remove_prefix(scheme + 3);
            }

            size_t pathStart = url.find('/');
            std::string_view authority = pathStart == std::string_view::npos ? url : url.substr(0, pathStart);
            std::string_view tail = pathStart == std::string_view::npos ? std::string_view("/") : url.substr(pathStart);

            size_t colon = authority.rfind(':');
            size_t bracket = authority.rfind(']');
            if (colon != std::string_view::npos && (bracket == std::string_view::npos || colon > bracket))
            {
                Domain = std::string(authority.substr(0, colon));
                Port = std::string(authority.substr(colon));
            }
            else
            {
                Domain = std::string(authority);
            }

            size_t queryStart = tail.find('?');
            if (queryStart != std::string_view::npos)
            {
                Path = std::string(tail.substr(0, queryStart));
                Query = std::string(tail.substr(queryStart));
            }
            else
            {
                Path = std::string(tail);
            }
        }

        URL& SetHost(std::string_view hostUrl)
        {
            size_t scheme = hostUrl.find("://");
            if (scheme != std::string_view::npos)
            {
                Protocol = std::string(hostUrl.substr(0, scheme));
                Separator = "://";
                hostUrl.remove_prefix(scheme + 3);
            }

            size_t pathStart = hostUrl.find('/');
            std::string_view authority = pathStart == std::string_view::npos ? hostUrl : hostUrl.substr(0, pathStart);

            size_t colon = authority.rfind(':');
            size_t bracket = authority.rfind(']');
            if (colon != std::string_view::npos && (bracket == std::string_view::npos || colon > bracket))
            {
                Domain = std::string(authority.substr(0, colon));
                Port = std::string(authority.substr(colon));
            }
            else
            {
                Domain = std::string(authority);
                Port.clear();
            }
            return *this;
        }

        std::string GetUrl() const
        {
            std::string out;
            out.reserve(Protocol.size() + Separator.size() + Domain.size() + Port.size() + Path.size() + Query.size());
            out.append(Protocol);
            out.append(Separator);
            out.append(Domain);
            out.append(Port);
            out.append(Path);
            out.append(Query);
            return out;
        }
    };
}
