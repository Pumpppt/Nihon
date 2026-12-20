#pragma once
#include "../Engine/pch.h"
#include "../Engine/Unreal.h"

namespace Nihon
{
    class URL
    {
    public:
        using StrType = Unreal::FString;
        StrType Protocol, Separator, Domain, Port, Path, Query;

        __forceinline URL(StrType& url)
        {
            memset(this, 0, sizeof(URL));

            auto protoEnd = url.find(':');
            Protocol = url.substr(0, protoEnd);

            auto protoSize = (url[protoEnd + 1] == '/' && url[protoEnd + 2] == '/') ? 3 : 1;
            Separator = url.substr(protoEnd, protoSize);

            auto domainAndPortStart = url.substr(protoEnd + protoSize);
            auto pathEnd = domainAndPortStart.find_first_of('/');
            auto domainAndPort = domainAndPortStart.substr(0, pathEnd);
            auto pathStart = domainAndPortStart.substr(pathEnd);
            domainAndPortStart.Dealloc();

            auto portOffset = domainAndPort.find_first_of(':');
            Domain = domainAndPort.substr(0, portOffset);
            if (portOffset != StrType::npos)
                Port = domainAndPort.substr(portOffset);
            domainAndPort.Dealloc();

            auto queryOffset = pathStart.find_first_of('?');
            Path = pathStart.substr(0, queryOffset);
            if (queryOffset != StrType::npos)
                Query = pathStart.substr(queryOffset);
            pathStart.Dealloc();
        }

        __forceinline URL& SetHost(StrType host)
        {
            auto protoEnd = host.find(':');
            Protocol.Dealloc();
            Protocol = host.substr(0, protoEnd);

            auto protoSize = (host[protoEnd + 1] == '/' && host[protoEnd + 2] == '/') ? 3 : 1;
            Separator.Dealloc();
            Separator = host.substr(protoEnd, protoSize);

            auto domainAndPortStart = host.substr(protoEnd + protoSize);
            auto pathEnd = domainAndPortStart.find_first_of('/');
            auto domainAndPort = domainAndPortStart.substr(0, pathEnd);
            domainAndPortStart.Dealloc();

            auto portOffset = domainAndPort.find_first_of(':');
            Domain.Dealloc();
            Domain = domainAndPort.substr(0, portOffset);

            if (portOffset != StrType::npos)
            {
                Port.Dealloc();
                Port = domainAndPort.substr(portOffset);
            }

            domainAndPort.Dealloc();
            return *this;
        }

        __forceinline StrType GetUrl()
        {
            auto result = StrType((Protocol.Length - 1) + (Separator.Length - 1) + (Domain.Length - 1) +
                                   (Port.String ? Port.Length - 1 : 0) + (Path.Length - 1) +
                                   (Query.String ? Query.Length - 1 : 0));

            result.String[0] = 0;
            wcscat_s(result.String, result.Length, Protocol.String);
            wcscat_s(result.String, result.Length, Separator.String);
            wcscat_s(result.String, result.Length, Domain.String);
            if (Port.String) wcscat_s(result.String, result.Length, Port.String);
            wcscat_s(result.String, result.Length, Path.String);
            if (Query.String) wcscat_s(result.String, result.Length, Query.String);

            return result;
        }

        __forceinline operator StrType()
        {
            return GetUrl();
        }

        void Dealloc()
        {
            Protocol.Dealloc();
            Separator.Dealloc();
            Domain.Dealloc();
            Port.Dealloc();
            Path.Dealloc();
            Query.Dealloc();
        }
    };
}
