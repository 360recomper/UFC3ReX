#pragma once
#include <filesystem>
namespace pt6 {
inline std::filesystem::path input(std::filesystem::path p){return p;}
inline bool exists(const std::filesystem::path& p){return std::filesystem::exists(p);}
}
