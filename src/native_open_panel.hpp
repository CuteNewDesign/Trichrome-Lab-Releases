#pragma once

#include <filesystem>
#include <vector>

class QWindow;

namespace softloaf::trichrome::desktop {

void SetNativeApplicationIcon();
#ifdef __APPLE__
void InstallStudioTitleBar(QWindow* window);
#endif
std::vector<std::filesystem::path> NativeOpenFilesOrFolders(const char* title);
std::vector<std::filesystem::path> NativeOpenFiles(const char* title);
std::filesystem::path NativeOpenFolder(const char* title);
std::filesystem::path NativeChooseExportTarget(const char* title);

}  // namespace softloaf::trichrome::desktop
