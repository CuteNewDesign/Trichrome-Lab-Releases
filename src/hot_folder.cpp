#include "hot_folder.hpp"

#include <algorithm>
#include <cctype>
#include <iomanip>
#include <sstream>

#include "softloaf_trichrome/model.hpp"

namespace softloaf::trichrome::desktop {
namespace {

std::string Lower(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return value;
}

std::string PathKey(const std::filesystem::path& path) {
    return Lower(PathGenericUtf8String(path.lexically_normal()));
}

bool IsGeneratedRgbName(const std::filesystem::path& path) {
    const std::string stem = Lower(PathUtf8String(path.stem()));
    if (stem.size() <= 4 || stem.rfind("rgb_", 0) != 0) return false;
    return std::all_of(stem.begin() + 4, stem.end(), [](unsigned char c) {
        return std::isdigit(c) != 0;
    });
}

}  // namespace

bool IsHotFolderInputPath(const std::filesystem::path& path) {
    const std::string name = PathUtf8String(path.filename());
    if (name.rfind("._", 0) == 0 || IsGeneratedRgbName(path)) return false;
    return IsRawLikeExtension(LowerExtension(path));
}

std::vector<HotFolderCandidate> ScanHotFolderCandidates(
    const std::filesystem::path& folder) {
    std::vector<HotFolderCandidate> result;
    std::error_code ec;
    if (!std::filesystem::is_directory(folder, ec)) return result;

    std::filesystem::directory_iterator it(
        folder, std::filesystem::directory_options::skip_permission_denied, ec);
    const std::filesystem::directory_iterator end;
    while (!ec && it != end) {
        const std::filesystem::directory_entry entry = *it;
        it.increment(ec);
        std::error_code file_ec;
        if (!entry.is_regular_file(file_ec) || file_ec ||
            !IsHotFolderInputPath(entry.path())) {
            continue;
        }
        const std::uintmax_t size = entry.file_size(file_ec);
        if (file_ec) continue;
        const std::filesystem::file_time_type modified = entry.last_write_time(file_ec);
        if (file_ec) continue;
        const auto ticks = modified.time_since_epoch().count();
        HotFolderCandidate candidate;
        candidate.path = entry.path();
        candidate.size = size;
        candidate.modified = modified;
        candidate.identity = PathKey(candidate.path) + "|" + std::to_string(size) +
                             "|" + std::to_string(static_cast<long long>(ticks));
        result.push_back(std::move(candidate));
    }
    std::sort(result.begin(), result.end(), [](const auto& a, const auto& b) {
        return PathKey(a.path.filename()) < PathKey(b.path.filename());
    });
    return result;
}

std::filesystem::path NextHotFolderOutputPath(
    const std::filesystem::path& folder,
    const std::set<std::string>& reserved_paths,
    const std::string& extension) {
    // 输出扩展名跟随成片格式设置; 仅接受 .tif / .dng, 其余回退 .tif
    const std::string ext = extension == ".dng" ? ".dng" : ".tif";
    std::set<std::string> normalized_reserved_paths;
    for (const std::string& reserved : reserved_paths)
        normalized_reserved_paths.insert(Lower(reserved));
    for (int index = 1; index < 100000; ++index) {
        std::ostringstream stem;
        stem << "RGB_" << std::setfill('0') << std::setw(4) << index;
        const std::filesystem::path path = folder / (stem.str() + ext);
        // 跨格式判定: 同序号的另一种格式已存在也跳过该序号,
        // 避免 RGB_0001.tif 与 RGB_0001.dng 并存造成混淆
        const std::filesystem::path sibling =
            folder / (stem.str() + (ext == ".tif" ? ".dng" : ".tif"));
        std::error_code ec;
        if (!std::filesystem::exists(path, ec) &&
            !std::filesystem::exists(sibling, ec) &&
            normalized_reserved_paths.find(PathKey(path)) ==
                normalized_reserved_paths.end() &&
            normalized_reserved_paths.find(PathKey(sibling)) ==
                normalized_reserved_paths.end()) {
            return path;
        }
    }
    return {};
}

}  // namespace softloaf::trichrome::desktop
