#pragma once
#include <cstdlib>
#include <filesystem>
#include <sys/stat.h>
#include <string>

namespace cues::bundle {
struct File {
    const char *name;
    size_t size;
    const char *sha256;
};
inline constexpr File archive{"ort.tgz", 13425244,
                              "bb169b7e374731730d2ae406fb39de7be4b315f413a9132efe896261c31bb503"};
inline constexpr File files[] = {
    {"int8.onnx", 2555715, "48753ced5776e8655c21a73b8cc4e7eb3b475ba676f973dae0a62d9962262c35"},
    {"fp16.onnx", 3712890, "03023368cf405ff149f236489cea83a5c258ba4d3c9778bf28594d80fa44950c"},
    {"lib/libonnxruntime.so.1.32.0", 34824680,
     "4213d6d8c42ac4754865849cb139d31fc39127db6a326babf90bbc81a6eb52fc"},
    {"lib/libonnxruntime_providers_shared.so", 14632,
     "8ef51f6bf2c621fc129f625b22241fa6f9a5870bc08eaf2fdd279169ec40d09a"},
    {"LICENSE", 1073, "2f07c72751aed99790b8a4869cf2311df85a860b22ded05fa22803587a48922c"},
    {"ThirdPartyNotices.txt", 334795, "d8696258afcf9df7827a5e01d6b6d55ee9b461b4e82020f5f48242deb9cc2270"}};
inline std::filesystem::path directory() {
    std::filesystem::path base;
    auto data = std::getenv("XDG_DATA_HOME"), home = std::getenv("HOME");
    if (data && *data == '/')
        base = data;
    else if (home && *home == '/')
        base = std::filesystem::path(home) / ".local/share";
    else
        return {};
    return base / "audio-matrix/vocal-cues/ort-1.32.0-v02";
}
inline ino_t revision() {
    struct stat info{};
    return !stat(directory().c_str(), &info) && S_ISDIR(info.st_mode) ? info.st_ino : 0;
}
} // namespace cues::bundle
