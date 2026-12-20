#pragma once

#include <string>

namespace NihonGS::UE3 {

struct DumpResult {
    int Packages = 0;
    int Classes = 0;
    int Structs = 0;
    int Functions = 0;
    std::string OutputDir;
};

class SDKDumper {
public:
    static DumpResult DumpCppSDK(const std::string& outputDir);
};

}
