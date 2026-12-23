#include "native_open_panel.hpp"
#include <QGuiApplication>
#include <QVariant>
#include <QWindow>
#include <utility>

#import <AppKit/AppKit.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>

#include "softloaf_trichrome/model.hpp"

namespace softloaf::trichrome::desktop {

// Keep AppKit's titled, resizable window and its native traffic lights. The
// Studio strip paints underneath them; the Dock still gets the normal title.
void InstallStudioTitleBar(QWindow* window) {
    if (!window || !window->handle() || QGuiApplication::platformName() != "cocoa") return;
    NSView* view = (__bridge NSView*)reinterpret_cast<void*>(window->winId());
    NSWindow* native = view.window;
    if (!native || !(native.styleMask & NSWindowStyleMaskTitled)) return;
    const auto initialGeometry = window->geometry();
    if (@available(macOS 11.0, *)) {
        // AppKit positions the native traffic lights for a unified toolbar.
        // Install it before making the frame transparent so QML owns the rest.
        native.toolbarStyle = NSWindowToolbarStyleUnified;
        native.toolbar = [[NSToolbar alloc] initWithIdentifier:@"TrichromeStudioToolbar"];
        native.titlebarSeparatorStyle = NSTitlebarSeparatorStyleNone;
    }
#if QT_VERSION >= QT_VERSION_CHECK(6, 9, 0)
    window->setFlags(window->flags() | Qt::ExpandedClientAreaHint | Qt::NoTitleBarBackgroundHint);
#else
    native.styleMask |= NSWindowStyleMaskFullSizeContentView;
#endif
    native.titlebarAppearsTransparent = YES;
    native.titleVisibility = NSWindowTitleHidden;
    window->setGeometry(initialGeometry);

    // In full screen AppKit would otherwise draw a second strip over QML.
    QObject::connect(window, &QWindow::windowStateChanged, window,
                     [toolbar = native.toolbar](Qt::WindowState state) {
        toolbar.visible = state != Qt::WindowFullScreen;
    });

    // NSView coordinates and Qt Quick geometry are both in logical points.
    NSButton* zoom = [native standardWindowButton:NSWindowZoomButton];
    if (zoom && zoom.window == native) {
        const NSRect button = [view convertRect:zoom.bounds fromView:zoom];
        const CGFloat center = view.isFlipped ? NSMidY(button) - NSMinY(view.bounds)
                                             : NSMaxY(view.bounds) - NSMidY(button);
        if (!NSIsEmptyRect(button) && center >= 20 && center <= 32) {
            window->setProperty("nativeTitleInset", NSMaxX(button));
            window->setProperty("nativeTitleHeight", 2 * center);
        }
    }
}

namespace {

std::filesystem::path LocalFile(NSURL* url) {
    const char* bytes = url.isFileURL ? url.fileSystemRepresentation : nullptr;
    return bytes ? std::filesystem::path(bytes) : std::filesystem::path{};
}

void ConfigureImageTypes(NSOpenPanel* panel) {
    if (@available(macOS 11.0, *)) {
        NSMutableArray<UTType*>* types = [NSMutableArray array];
        for (const std::string& ext : SupportedStillImageExtensions()) {
            const std::string bare_ext = ext.size() > 0 && ext[0] == '.'
                ? ext.substr(1) : ext;
            NSString* ns_ext = [NSString stringWithUTF8String:bare_ext.c_str()];
            UTType* type = [UTType typeWithFilenameExtension:ns_ext];
            if (!type) {
                type = [UTType typeWithFilenameExtension:ns_ext
                                        conformingToType:UTTypeData];
            }
            if (type) [types addObject:type];
        }
        if (types.count > 0) panel.allowedContentTypes = types;
    }
}

}  // namespace

void SetNativeApplicationIcon() {
    @autoreleasepool {
        NSString* icon_path = [[NSBundle mainBundle] pathForResource:@"AppIconRounded"
                                                               ofType:@"icns"];
        if (!icon_path) return;
        NSImage* icon = [[NSImage alloc] initWithContentsOfFile:icon_path];
        if (icon) [NSApp setApplicationIconImage:icon];
    }
}

std::vector<std::filesystem::path> NativeOpenFiles(const char* title) {
    std::vector<std::filesystem::path> out;
    @autoreleasepool {
        NSOpenPanel* panel = [NSOpenPanel openPanel];
        panel.canChooseFiles = YES;
        panel.canChooseDirectories = NO;
        panel.allowsMultipleSelection = YES;
        panel.resolvesAliases = YES;
        if (title) panel.message = [NSString stringWithUTF8String:title];
        ConfigureImageTypes(panel);
        if ([panel runModal] == NSModalResponseOK) {
            for (NSURL* url in panel.URLs) {
                if (auto path = LocalFile(url); !path.empty()) out.emplace_back(std::move(path));
            }
        }
    }
    return out;
}

std::filesystem::path NativeOpenFolder(const char* title) {
    @autoreleasepool {
        NSOpenPanel* panel = [NSOpenPanel openPanel];
        panel.canChooseFiles = NO;
        panel.canChooseDirectories = YES;
        panel.allowsMultipleSelection = NO;
        panel.canCreateDirectories = YES;
        panel.resolvesAliases = YES;
        if (title) panel.message = [NSString stringWithUTF8String:title];
        if ([panel runModal] == NSModalResponseOK) {
            return LocalFile(panel.URL);
        }
    }
    return {};
}

std::vector<std::filesystem::path> NativeOpenFilesOrFolders(const char* title) {
    std::vector<std::filesystem::path> out;
    @autoreleasepool {
        NSOpenPanel* panel = [NSOpenPanel openPanel];
        panel.canChooseFiles = YES;
        panel.canChooseDirectories = YES;
        panel.allowsMultipleSelection = YES;
        panel.resolvesAliases = YES;
        panel.treatsFilePackagesAsDirectories = NO;
        if (title) panel.message = [NSString stringWithUTF8String:title];

        ConfigureImageTypes(panel);

        if ([panel runModal] == NSModalResponseOK) {
            for (NSURL* url in panel.URLs) {
                if (auto path = LocalFile(url); !path.empty()) out.emplace_back(std::move(path));
            }
        }
    }
    return out;
}

std::filesystem::path NativeChooseExportTarget(const char* title) {
    @autoreleasepool {
        NSOpenPanel* panel = [NSOpenPanel openPanel];
        panel.canChooseFiles = NO;
        panel.canChooseDirectories = YES;
        panel.allowsMultipleSelection = NO;
        panel.canCreateDirectories = YES;
        panel.resolvesAliases = YES;
        panel.treatsFilePackagesAsDirectories = NO;
        if (title) panel.message = [NSString stringWithUTF8String:title];

        if ([panel runModal] == NSModalResponseOK) {
            return LocalFile(panel.URL);
        }
    }
    return {};
}

}  // namespace softloaf::trichrome::desktop
