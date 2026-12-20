#include "SDKDumper.h"
#include "UE3Engine.h"
#include "../Core/Logger.h"
#include "../Core/Memory.h"

#include <Windows.h>
#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <unordered_map>
#include <vector>

namespace NihonGS::UE3 {

namespace {

struct ReflectionOffsets {
    int32_t StructPropertySize = -1;
    int32_t PropElementSize = -1;
    int32_t PropOffset = -1;
    int32_t BoolBitMask = -1;
    int32_t ObjPropClass = -1;
    int32_t StructPropStruct = -1;
    int32_t ArrayInner = -1;
};

static std::string SanitizeIdent(const std::string& raw) {
    if (raw.empty()) return "_Unnamed";
    std::string out;
    out.reserve(raw.size());
    for (char c : raw) {
        if (std::isalnum(static_cast<unsigned char>(c)) || c == '_') {
            out.push_back(c);
        } else {
            out.push_back('_');
        }
    }
    if (std::isdigit(static_cast<unsigned char>(out[0]))) {
        out.insert(out.begin(), '_');
    }
    return out;
}

static std::string GetOuterPackageName(const UObject* obj) {
    const UObject* cur = obj;
    const UObject* top = obj;
    for (int depth = 0; depth < 16 && cur && Memory::IsReadable(cur, sizeof(UObject)); ++depth) {
        top = cur;
        cur = cur->Outer;
    }
    std::string name = Engine::GetObjectName(top);
    return name.empty() ? "Unknown" : SanitizeIdent(name);
}

static ReflectionOffsets CalibrateOffsets() {
    ReflectionOffsets ro{};

    UClass* objClass = Engine::FindClass("Object");
    if (!objClass) return ro;

    {
        const auto* bytes = reinterpret_cast<const uint8_t*>(objClass);
        for (int32_t off = 0x80; off <= 0xE0; off += 4) {
            if (!Memory::IsReadable(bytes + off, sizeof(int32_t))) break;
            if (*reinterpret_cast<const int32_t*>(bytes + off) == static_cast<int32_t>(sizeof(UObject))) {
                ro.StructPropertySize = off;
                break;
            }
        }
    }

    for (UField* f = objClass->Children; f && Memory::IsReadable(f, sizeof(UField)); f = f->Next) {
        const std::string name = Engine::GetObjectName(f);
        if (name == "Outer") {
            const auto* bytes = reinterpret_cast<const uint8_t*>(f);
            for (int32_t off = 0x60; off <= 0xB8; off += 4) {
                if (!Memory::IsReadable(bytes + off, sizeof(int32_t))) break;
                const int32_t val = *reinterpret_cast<const int32_t*>(bytes + off);
                if (val == static_cast<int32_t>(offsetof(UObject, Outer)) && ro.PropOffset < 0) {
                    ro.PropOffset = off;
                }
                if (val == static_cast<int32_t>(sizeof(void*)) && off < 0x98 && ro.PropElementSize < 0) {
                    ro.PropElementSize = off;
                }
            }
            for (int32_t off = 0x98; off <= 0x100; off += 8) {
                if (!Memory::IsReadable(bytes + off, sizeof(void*))) break;
                auto* ptr = *reinterpret_cast<UObject* const*>(bytes + off);
                if (ptr == objClass) {
                    ro.ObjPropClass = off;
                    ro.StructPropStruct = off;
                    ro.ArrayInner = off;
                    break;
                }
            }
            break;
        }
    }

    if (UClass* actorClass = Engine::FindClass("Actor")) {
        for (UField* f = actorClass->Children; f && Memory::IsReadable(f, sizeof(UField)); f = f->Next) {
            if (f->Class && Engine::GetObjectName(f->Class) == "BoolProperty") {
                const auto* bytes = reinterpret_cast<const uint8_t*>(f);
                const int32_t startOff = (ro.ObjPropClass > 0) ? ro.ObjPropClass : 0xC8;
                for (int32_t off = startOff; off <= startOff + 0x20; off += 4) {
                    if (!Memory::IsReadable(bytes + off, sizeof(uint32_t))) break;
                    const uint32_t v = *reinterpret_cast<const uint32_t*>(bytes + off);
                    if (v != 0 && (v & (v - 1)) == 0) {
                        ro.BoolBitMask = off;
                        break;
                    }
                }
                if (ro.BoolBitMask >= 0) break;
            }
        }
    }

    if (ro.PropOffset < 0) ro.PropOffset = 0x98;
    if (ro.ObjPropClass < 0) ro.ObjPropClass = 0xC8;
    if (ro.StructPropStruct < 0) ro.StructPropStruct = ro.ObjPropClass;
    if (ro.ArrayInner < 0) ro.ArrayInner = ro.ObjPropClass;
    if (ro.BoolBitMask < 0) ro.BoolBitMask = ro.ObjPropClass;

    Logger::Info("SDKDumper calibrated: StructSize=+0x%X PropOff=+0x%X ElemSize=+0x%X ObjCls=+0x%X BoolMask=+0x%X",
                 ro.StructPropertySize, ro.PropOffset, ro.PropElementSize, ro.ObjPropClass, ro.BoolBitMask);
    return ro;
}

static std::string ResolvePropertyType(const UField* prop, const ReflectionOffsets& ro) {
    if (!prop || !prop->Class) return "uint8_t";
    const std::string pcls = Engine::GetObjectName(prop->Class);
    const auto* bytes = reinterpret_cast<const uint8_t*>(prop);

    if (pcls == "IntProperty") return "int32_t";
    if (pcls == "FloatProperty") return "float";
    if (pcls == "ByteProperty") return "uint8_t";
    if (pcls == "BoolProperty") return "uint32_t";
    if (pcls == "NameProperty") return "FName";
    if (pcls == "StrProperty") return "FString";
    if (pcls == "ObjectProperty" || pcls == "ComponentProperty" || pcls == "ClassProperty") {
        if (ro.ObjPropClass >= 0 && Memory::IsReadable(bytes + ro.ObjPropClass, sizeof(void*))) {
            auto* cls = *reinterpret_cast<UObject* const*>(bytes + ro.ObjPropClass);
            if (cls && Memory::IsReadable(cls, sizeof(UObject))) {
                return "class U" + SanitizeIdent(Engine::GetObjectName(cls)) + "*";
            }
        }
        return "class UObject*";
    }
    if (pcls == "StructProperty") {
        if (ro.StructPropStruct >= 0 && Memory::IsReadable(bytes + ro.StructPropStruct, sizeof(void*))) {
            auto* st = *reinterpret_cast<UObject* const*>(bytes + ro.StructPropStruct);
            if (st && Memory::IsReadable(st, sizeof(UObject))) {
                return "struct F" + SanitizeIdent(Engine::GetObjectName(st));
            }
        }
        return "uint8_t";
    }
    if (pcls == "ArrayProperty") {
        if (ro.ArrayInner >= 0 && Memory::IsReadable(bytes + ro.ArrayInner, sizeof(void*))) {
            auto* inner = *reinterpret_cast<UField* const*>(bytes + ro.ArrayInner);
            if (inner && Memory::IsReadable(inner, sizeof(UField))) {
                return "TArray<" + ResolvePropertyType(inner, ro) + ">";
            }
        }
        return "TArray<void*>";
    }
    if (pcls == "DelegateProperty" || pcls == "ScriptDelegate") return "FScriptDelegate";
    if (pcls == "InterfaceProperty") return "FScriptInterface";
    if (pcls == "QWordProperty") return "uint64_t";
    return "uint8_t /* " + pcls + " */";
}

static bool IsPropertyClass(const std::string& clsName) {
    return clsName.size() >= 8 && clsName.compare(clsName.size() - 8, 8, "Property") == 0;
}

static void WriteBasicHeader(const std::filesystem::path& dir) {
    std::ofstream out(dir / "Basic.hpp", std::ios::trunc);
    out << "#pragma once\n\n"
        << "#include <cstdint>\n"
        << "#include <string>\n\n"
        << "namespace SDK {\n\n"
        << "template <typename T>\n"
        << "struct TArray {\n"
        << "    T* Data;\n"
        << "    int32_t Count;\n"
        << "    int32_t Max;\n"
        << "};\n\n"
        << "struct FString : TArray<wchar_t> {};\n\n"
        << "struct FName {\n"
        << "    int32_t Index;\n"
        << "    int32_t Number;\n"
        << "};\n\n"
        << "struct FScriptDelegate {\n"
        << "    void* Object;\n"
        << "    FName FunctionName;\n"
        << "};\n\n"
        << "struct FScriptInterface {\n"
        << "    void* ObjectPointer;\n"
        << "    void* InterfacePointer;\n"
        << "};\n\n"
        << "} // namespace SDK\n";
}

static void DumpStructBody(std::ostream& out, const UStruct* st, const ReflectionOffsets& ro, int& fnCount) {
    struct PropEntry {
        int32_t Offset;
        std::string Type;
        std::string Name;
        std::string Comment;
    };
    std::vector<PropEntry> props;
    std::vector<const UFunction*> funcs;

    for (const UField* f = st->Children; f && Memory::IsReadable(f, sizeof(UField)); f = f->Next) {
        if (!f->Class || !Memory::IsReadable(f->Class, sizeof(UObject))) continue;
        const std::string fcls = Engine::GetObjectName(f->Class);
        if (fcls == "Function") {
            funcs.push_back(static_cast<const UFunction*>(f));
        } else if (IsPropertyClass(fcls)) {
            const auto* bytes = reinterpret_cast<const uint8_t*>(f);
            int32_t off = -1;
            if (ro.PropOffset >= 0 && Memory::IsReadable(bytes + ro.PropOffset, sizeof(int32_t))) {
                off = *reinterpret_cast<const int32_t*>(bytes + ro.PropOffset);
            }
            std::ostringstream cmt;
            cmt << "0x" << std::hex << off << std::dec << " (" << fcls << ")";
            if (fcls == "BoolProperty" && ro.BoolBitMask >= 0 && Memory::IsReadable(bytes + ro.BoolBitMask, sizeof(uint32_t))) {
                uint32_t mask = *reinterpret_cast<const uint32_t*>(bytes + ro.BoolBitMask);
                cmt << " [BitMask=0x" << std::hex << mask << std::dec << "]";
            }
            props.push_back({ off, ResolvePropertyType(f, ro), SanitizeIdent(Engine::GetObjectName(f)), cmt.str() });
        }
    }

    std::sort(props.begin(), props.end(), [](const PropEntry& a, const PropEntry& b) {
        return a.Offset < b.Offset;
    });

    for (const auto& p : props) {
        out << "    // " << p.Comment << "\n";
        out << "    " << p.Type << " " << p.Name << ";\n";
    }

    if (!funcs.empty()) {
        out << "\n    // Functions (" << funcs.size() << ")\n";
        for (const UFunction* fn : funcs) {
            ++fnCount;
            std::string fnName = SanitizeIdent(Engine::GetObjectName(fn));
            out << "    // Function " << Engine::GetObjectFullName(fn) << "\n";
            out << "    void " << fnName << "(";
            bool firstParam = true;
            for (const UField* pf = fn->Children; pf && Memory::IsReadable(pf, sizeof(UField)); pf = pf->Next) {
                if (!pf->Class || !Memory::IsReadable(pf->Class, sizeof(UObject))) continue;
                const std::string pfcls = Engine::GetObjectName(pf->Class);
                if (!IsPropertyClass(pfcls)) continue;
                if (!firstParam) out << ", ";
                firstParam = false;
                out << ResolvePropertyType(pf, ro) << " " << SanitizeIdent(Engine::GetObjectName(pf));
            }
            out << ");\n";
        }
    }
}

}

DumpResult SDKDumper::DumpCppSDK(const std::string& outputDir) {
    DumpResult res{};
    res.OutputDir = outputDir;
    if (!Engine::IsReady()) {
        Logger::Warn("SDKDumper: UE3 engine not ready");
        return res;
    }

    const ReflectionOffsets ro = CalibrateOffsets();

    std::error_code ec;
    std::filesystem::path dir(outputDir);
    std::filesystem::create_directories(dir, ec);

    WriteBasicHeader(dir);

    std::map<std::string, std::vector<const UClass*>> pkgClasses;
    std::map<std::string, std::vector<const UStruct*>> pkgStructs;

    const int32_t total = Engine::GetObjectCount();

    for (UObject* obj : Engine::FindAllLiveInstancesOfClass("Class")) {
        if (!obj || !Memory::IsReadable(obj, sizeof(UClass))) continue;
        pkgClasses[GetOuterPackageName(obj)].push_back(static_cast<const UClass*>(obj));
    }
    for (UObject* obj : Engine::FindAllLiveInstancesOfClass("ScriptStruct")) {
        if (!obj || !Memory::IsReadable(obj, sizeof(UStruct))) continue;
        pkgStructs[GetOuterPackageName(obj)].push_back(static_cast<const UStruct*>(obj));
    }

    std::set<std::string> allPkgs;
    for (const auto& kv : pkgClasses) allPkgs.insert(kv.first);
    for (const auto& kv : pkgStructs) allPkgs.insert(kv.first);

    std::ofstream master(dir / "SDK.hpp", std::ios::trunc);
    master << "#pragma once\n\n"
           << "// Generated by Nihon UE3 CppSDK Dumper (GObjects=" << total << ")\n"
           << "#include \"Basic.hpp\"\n\n";

    for (const std::string& pkg : allPkgs) {
        ++res.Packages;
        const auto& structs = pkgStructs[pkg];
        const auto& classes = pkgClasses[pkg];

        if (!structs.empty()) {
            const std::string fname = pkg + "_structs.hpp";
            std::ofstream out(dir / fname, std::ios::trunc);
            out << "#pragma once\n#include \"Basic.hpp\"\n\nnamespace SDK {\n\n";
            for (const UStruct* st : structs) {
                ++res.Structs;
                const std::string sname = "F" + SanitizeIdent(Engine::GetObjectName(st));
                int32_t sz = 0;
                if (ro.StructPropertySize >= 0 && Memory::IsReadable(reinterpret_cast<const uint8_t*>(st) + ro.StructPropertySize, sizeof(int32_t))) {
                    sz = *reinterpret_cast<const int32_t*>(reinterpret_cast<const uint8_t*>(st) + ro.StructPropertySize);
                }
                out << "// ScriptStruct " << Engine::GetObjectFullName(st) << " (Size: 0x" << std::hex << sz << std::dec << ")\n";
                out << "struct " << sname;
                if (st->SuperField && Memory::IsReadable(st->SuperField, sizeof(UObject))) {
                    out << " : public F" << SanitizeIdent(Engine::GetObjectName(st->SuperField));
                }
                out << " {\n";
                DumpStructBody(out, st, ro, res.Functions);
                out << "};\n\n";
            }
            out << "} // namespace SDK\n";
            master << "#include \"" << fname << "\"\n";
        }

        if (!classes.empty()) {
            const std::string fname = pkg + "_classes.hpp";
            std::ofstream out(dir / fname, std::ios::trunc);
            out << "#pragma once\n#include \"Basic.hpp\"\n\nnamespace SDK {\n\n";
            for (const UClass* cls : classes) {
                ++res.Classes;
                const std::string cname = "U" + SanitizeIdent(Engine::GetObjectName(cls));
                int32_t sz = 0;
                if (ro.StructPropertySize >= 0 && Memory::IsReadable(reinterpret_cast<const uint8_t*>(cls) + ro.StructPropertySize, sizeof(int32_t))) {
                    sz = *reinterpret_cast<const int32_t*>(reinterpret_cast<const uint8_t*>(cls) + ro.StructPropertySize);
                }
                out << "// Class " << Engine::GetObjectFullName(cls) << " (Size: 0x" << std::hex << sz << std::dec << ")\n";
                out << "class " << cname;
                if (cls->SuperField && Memory::IsReadable(cls->SuperField, sizeof(UObject))) {
                    out << " : public U" << SanitizeIdent(Engine::GetObjectName(cls->SuperField));
                }
                out << " {\npublic:\n";
                DumpStructBody(out, cls, ro, res.Functions);
                out << "};\n\n";
            }
            out << "} // namespace SDK\n";
            master << "#include \"" << fname << "\"\n";
        }
    }

    Logger::Info("CppSDK dumped to %s: %d packages, %d classes, %d structs, %d functions",
                 outputDir.c_str(), res.Packages, res.Classes, res.Structs, res.Functions);
    return res;
}

}
