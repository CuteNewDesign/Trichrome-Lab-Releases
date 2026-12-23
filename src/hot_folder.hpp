#pragma once

#include <cstdint>
#include <filesystem>
#include <set>
#include <string>
#include <vector>

namespace softloaf::trichrome::desktop {

struct HotFolderCandidate {
    std::filesystem::path path;
    std::uintmax_t size = 0;
    std::filesystem::file_time_type modified{};
    std::string identity;
};

bool IsHotFolderInputPath(const std::filesystem::path& path);
std::vector<HotFolderCandidate> ScanHotFolderCandidates(
    const std::filesystem::path& folder);
// 分配下一个热文件夹输出路径 RGB_XXXX.<ext>。
// extension: ".tif" 或 ".dng" (跟随用户的成片格式设置)。
// 序号判定跨格式: 同序号的 .tif / .dng 任一存在即跳过,
// 保证两种格式混用时序号仍连续唯一。
std::filesystem::path NextHotFolderOutputPath(
    const std::filesystem::path& folder,
    const std::set<std::string>& reserved_paths = {},
    const std::string& extension = ".tif");

}  // namespace softloaf::trichrome::desktop
