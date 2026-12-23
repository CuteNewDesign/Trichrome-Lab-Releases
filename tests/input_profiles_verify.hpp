#pragma once

#include "../src/studio.hpp"
#include "../src/studio_profiles.hpp"
#include "softloaf_trichrome/color_management.hpp"
#include "dcp_fixture.hpp"
#include <QColor>
#include <QMouseEvent>
#include <QQuickItem>
#include <QQuickWindow>
#include <QSettings>
#include <QTemporaryDir>
#include <QTimer>
#include <cstdio>
#include <memory>
#include <stdexcept>
#include <vector>
#ifndef TIFF_DISABLE_DEPRECATED
#define TIFF_DISABLE_DEPRECATED
#endif
#include <tiffio.h>

namespace profile_test {

inline void require(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

// Check the exported samples, not just a preview or an output filename.
inline int greenMidpoint(const QString& path) {
#ifdef _WIN32
    TIFF* file = TIFFOpenW(softloaf::trichrome::desktop::TiffWidePath(path).c_str(), "r");
#else
    TIFF* file = TIFFOpen(QFile::encodeName(path).constData(), "r");
#endif
    std::unique_ptr<TIFF, decltype(&TIFFClose)> tif(file, TIFFClose);
    uint16_t bits = 0, channels = 0;
    uint32_t w = 0, h = 0, size = 0;
    void* icc = nullptr;
    require(file && TIFFGetField(file, TIFFTAG_IMAGEWIDTH, &w) && w == 384 &&
            TIFFGetField(file, TIFFTAG_IMAGELENGTH, &h) && h == 256 &&
            TIFFGetField(file, TIFFTAG_BITSPERSAMPLE, &bits) && bits == 16 &&
            TIFFGetField(file, TIFFTAG_SAMPLESPERPIXEL, &channels) && channels == 3 &&
            TIFFGetField(file, TIFFTAG_ICCPROFILE, &size, &icc) && size > 128 &&
            TIFFScanlineSize(file) == 3 * w * sizeof(uint16_t), "TIFF geometry, depth or output ICC");
    std::vector<uint16_t> row(w * 3);
    require(TIFFReadScanline(file, row.data(), h / 2, 0) >= 0, "read profile TIFF");
    return row[3 * (w / 2) + 1];
}

inline void checkEmbedding(const QString& path) {
    using namespace softloaf::trichrome::desktop;
    QString error;
    const auto embedded = RenderExistingDcpDng(path, {}, &error);
    require(!embedded.isNull(), qPrintable("read embedded DCP: " + error));
    const auto fallback = RenderExistingDcpDng(path, {}, &error, true);
    require(!fallback.isNull() && embedded.size() == fallback.size() && embedded != fallback,
            "DNG does not render differently with the embedded DCP");
}

inline QRectF visibleBounds(QQuickItem* item) {
    const auto rect = item->mapRectToScene(item->boundingRect());
    auto* win = item->window();
    require(win && !rect.isEmpty() && QRectF(0, 0, win->width(), win->height()).contains(rect),
            qPrintable(item->objectName() + " outside window"));
    for (auto* parent = item->parentItem(); parent; parent = parent->parentItem())
        if (parent->clip())
            require(parent->mapRectToScene(parent->boundingRect()).adjusted(-1, -1, 1, 1).contains(rect),
                    qPrintable(item->objectName() + " clipped by sidebar"));
    return rect;
}

// Send pointer events through the window to detect overlapping hit areas.
inline void press(QQuickItem* button) {
    const auto p = visibleBounds(button).center();
    auto* win = button->window();
    for (auto type : {QEvent::MouseButtonPress, QEvent::MouseButtonRelease}) {
        QMouseEvent e(type, p, win->mapToGlobal(p), Qt::LeftButton,
                      type == QEvent::MouseButtonPress ? Qt::LeftButton : Qt::NoButton, Qt::NoModifier);
        QCoreApplication::sendEvent(win, &e);
    }
}

} // namespace profile_test

inline void verifyInputProfiles(softloaf::trichrome::desktop::Studio& s, QQuickWindow* win,
                                const QString& out, const QString& folder) {
    using namespace softloaf::trichrome;
    using namespace softloaf::trichrome::desktop;
    using profile_test::require;
    const QStringList files{folder + "/Synthetic_10_3_R.dng", folder + "/Synthetic_10_4_G.dng",
                            folder + "/Synthetic_10_5_B.dng"};
    // Source profiles live only in a private temporary directory. Removing a
    // fixture here never touches a caller's RAW file or real profile.
    const auto temp = std::make_shared<QTemporaryDir>(out + "/profiles-XXXXXX");
    win->resize(1490, 940);
    s.set("zh", true);
    s.set("format", "tiff");
    s.set("space", "rec_2020_linear");
    s.set("curve", "1.0");
    s.set("output", out);
    s.set("suffix", "_icc");
    s.add(files);

    enum Step { Start, Icc, IccShot, LensPage, RecipePage, DarkTone, GrayTone, StoneTone, WideWatch,
                Disabled, Corrupt, Mismatch, Ccm, Reenabled, Restored,
                Native, Queue, Swapped, DcpShot, CheckIcc, CheckDcp, Embedded, White, Compact,
                CompactShot, RecipePopup, CompactStart, CompactWatch, CheckWhite,
                Mix, MixIcc, CheckMixIcc, MixDcp, Finish };
    auto* timer = new QTimer(win);
    QObject::connect(timer, &QTimer::timeout, win, [=, &s, step=Start, iccId=QString(),
            iccBins=QVariantList(), iccGreen=0, iccRevision=0, beforeBins=QVariantList(),
            darkLevel=0]() mutable {
        const auto row = s.rows().value(0).toMap();
        const auto cfg = s.cfg(), profile = cfg.value("inputProfile").toMap(), info = s.details();
        const auto id = profile.value("id").toString();
        const bool enabled = cfg.value("profileEnabled").toBool();
        const auto after = info.value("after").toList();
        const auto icm = temp->filePath("三拍 sRGB.ICM");
        const auto dcp = temp->filePath("Trichrome D65.dcp");
        const auto single = temp->filePath("White D65.DCP");
        auto item = [&](const char* name) {
            auto* i = win->findChild<QQuickItem*>(name);
            require(i && i->isVisible() && i->isEnabled(), name);
            return i;
        };
        auto click = [&](const char* name) { require(QMetaObject::invokeMethod(item(name), "click"), name); };
        auto checkTone = [&](const QString& tone) {
            require(win->property("uiTone").toString() == tone, "incorrect UI tone");
            if (step != IccShot) {
                QSettings saved;
                saved.sync();
                require(saved.status() == QSettings::NoError &&
                        saved.value("appearance/uiTone").toString() == tone, "UI tone was not saved");
                TrichromeImageProvider images;
                Studio reopened(&images, temp->filePath("tone-reopen"));
                require(reopened.uiTone() == tone, "saved UI tone not restored in a fresh workspace");
            }
            const QRectF footer(0, win->height()-50, win->width(), 50);
            std::vector<QRectF> occupied;
            auto checkButton = [&](const char* name) {
                auto* button = item(name);
                const auto rect = profile_test::visibleBounds(button);
                require(footer.contains(rect), "control outside footer");
                for (const auto& other : occupied)
                    require(!other.intersects(rect), qPrintable(button->objectName() + " overlaps footer controls"));
                occupied.push_back(rect);
                return button;
            };
            require(!win->findChild<QObject*>("toneLight"), "retired light tone still present");
            for (auto name : {"toneDark", "toneGray", "toneStone"}) {
                auto* button = checkButton(name);
                require(occupied.back().right() < win->width() / 4., "swatches not at bottom left");
                require(button->property("checked").toBool() == (button->objectName().mid(4).toLower() == tone),
                        "incorrect swatch selection");
            }
            if (win->property("compactRecipes").toBool()) checkButton("recipeShortcut");
            for (auto name : {"pauseQueue", "languageChinese", "languageEnglish", "aboutButton"})
                checkButton(name);
        };
        auto checkUnchangedPreview = [&] {
            require(s.revision() == iccRevision && id == iccId && info.value("inputProfile") == iccId &&
                    after == iccBins && info.value("before").toList() == beforeBins &&
                    win->property("compare").toInt() == 1, "UI tone changed the ICC preview");
        };
        auto toggleAuto = [&](bool enabled) {
            auto* button = item("autoExportToggle");
            profile_test::press(button);
            require(s.cfg().value("auto").toBool() == enabled && button->property("checked").toBool() == enabled,
                    "auto-export switch not synchronized");
        };
        auto openWatch = [&](bool zh) {
            auto* automatic = item("autoExportToggle");
            auto* choose = item("watchChoose");
            auto* automation = item("captureAutomation");
            auto* status = win->findChild<QQuickItem*>("tetherStatus");
            require(status && !status->isVisible() && !s.watching() &&
                    !cfg.value("auto").toBool() && !automatic->property("checked").toBool(),
                    "unexpected initial import settings");
            require(automatic->property("text").toString() == (zh ? "导入后自动导出" : "Auto-export on import"),
                    "auto-export caption");
            require(choose->property("text").toString() == (zh ? "联机目录" : "Tether folder") &&
                    automation->property("folderHint").toString().contains(zh ? "自动导入" : "imported automatically"),
                    "direct tether folder caption and tooltip");
            const auto a = profile_test::visibleBounds(automatic), b = profile_test::visibleBounds(choose);
            require(a.bottom() <= b.top() + 1 && b.left() < a.right() && b.right() < win->width() / 2.,
                    "tether folder must follow auto-export in the left column");
            const auto empty = temp->filePath("Watch");
            require(QDir().mkpath(empty), "empty test watch directory");
            // Exercise the folder dialog's acceptance handler without opening a native chooser.
            const QVariant url = QUrl::fromLocalFile(empty).toString(QUrl::FullyEncoded);
            require(QMetaObject::invokeMethod(automation, "acceptFolder", Q_ARG(QVariant, url)) &&
                    s.watching() && QDir(s.cfg().value("hot").toString()) == QDir(empty) &&
                    !s.cfg().value("include").toBool(), "choosing a folder must start tethering for new files");
            require(QMetaObject::invokeMethod(automation, "acceptFolder", Q_ARG(QVariant, QVariant(QString()))) &&
                    s.watching() && QDir(s.cfg().value("hot").toString()) == QDir(empty),
                    "empty selection changed the active folder");
        };
        auto checkWatch = [&] {
            // macOS may defer layout for an occluded window. Check the same
            // rendered frame that we archive, including at compact width.
            const auto frame = win->grabWindow();
            require(!frame.isNull(), "render tether status");
            const auto panel = profile_test::visibleBounds(item("tetherStatus"));
            const auto choose = profile_test::visibleBounds(item("watchChoose"));
            const auto path = profile_test::visibleBounds(item("tetherPath"));
            const auto interval = profile_test::visibleBounds(item("tetherInterval"));
            const auto stop = profile_test::visibleBounds(item("watchStart"));
            require(panel.top() >= choose.bottom() - 1 && panel.contains(path) && panel.contains(stop) &&
                    panel.contains(interval) && panel.right() < win->width() / 2. && !interval.intersects(stop),
                    "tether controls overlap or leave the panel");
            if (step == WideWatch)
                require(frame.save(out + "/studio-watch-panel.png"), "tether screenshot");
            profile_test::press(item("watchStart"));
            require(!s.watching() && !s.remaining(), "watch did not stop cleanly");
            item("tetherInclude");
            click("watchStart");
            require(s.watching(), "restart tethering");
            click("watchStart");
            require(!s.watching(), "stop tethering");
            toggleAuto(true);
            toggleAuto(false);
            s.set("hot", "");
        };
        auto compare = [&](const QString& type) {
            auto* panel = item("inputProfilePanel");
            require(enabled && !id.isEmpty() && profile.value("type") == type &&
                    info.value("inputProfile") == id && panel->property("applied").toBool(),
                    "profile not applied");
            require(after.size() == 1024 && info.value("before").toList().size() == 1024 &&
                    after != info.value("before").toList(), "missing profile comparison");
            const auto status = item("outputInputProfile")->property("text").toString();
            require(status.contains(type.toUpper()) && status.contains(panel->property("status").toString()),
                    "output panel does not reflect the active input profile");
            auto* formats = win->findChild<QQuickItem*>("outputFormat");
            const bool tri = cfg.value("kind") == "tri";
            require(formats && formats->isVisible() == tri, "format picker visibility");
            if (tri) {
                require(formats->property("count").toInt() == (profiles::canEmbed(cfg) ? 5 : 4) &&
                        formats->property("currentText").toString().contains("TIFF"),
                        "missing three-shot output options");
            } else {
                const auto description = item("singleOutputFormat")->property("text").toString();
                require(cfg.value("format") == "tiff" && description.contains("TIFF") &&
                        description.contains("ICC") && description.contains("DNG"), "single RAW format notice");
            }
            // Reveal the control block in a short, scrollable sidebar.
            for (auto* p = panel->parentItem(); p; p = p->parentItem()) {
                if (!p->property("contentY").isValid()) continue;
                const auto bounds = panel->mapRectToItem(p, panel->boundingRect());
                if (bounds.bottom() > p->height())
                    p->setProperty("contentY", p->property("contentY").toReal() + bounds.bottom() - p->height() + 8);
                break;
            }
            require(win->setProperty("compare", 1), "split preview");
        };
        auto shot = [&](const QString& name) {
            for (auto control : {"loadIcc", "loadDcp", "profileToggle", "profileRemove"}) {
                auto* label = item(control)->property("contentItem").value<QQuickItem*>();
                require(label && !label->property("truncated").toBool(), control);
            }
            require(win->property("compare").toInt() == 1 &&
                    win->grabWindow().save(out + "/studio-" + name + ".png"), "profile screenshot");
        };
        auto exported = [&](const QString& name) {
            const QFileInfo dest(row.value("output").toString());
            require(row.value("status") == "done" && dest.size() > 0 &&
                    dest.absoluteFilePath() == QDir(out).absoluteFilePath(name), "unexpected export");
            return dest.absoluteFilePath();
        };
        try {
            if (s.profileBusy() || s.busy() || (s.remaining() && !s.paused())) return;
            require(s.rows().size() == 1 && row.value("status") != "error" &&
                    row.value("warning").toString().isEmpty(), "frame failed");
            if (step != Corrupt && step != Mismatch && step != Ccm)
                require(s.profileError().isEmpty(), "profile rejected");
            if (!s.revision()) return;
            switch (step) {
            case Start: {
                require(temp->isValid(), "temporary profile folder");
                for(auto name:{"lightShortcut","deviceShortcut","appendFiles","appendFolder","pauseQueue"})
                    item(name);
                const auto bytes = color::CreateIccProfile(color::kSrgb);
                require(WriteFileBytes(PathFromQString(icm), QByteArray(
                        reinterpret_cast<const char*>(bytes.data()), qsizetype(bytes.size()))), "write ICM");
                require(WriteFileBytes(PathFromQString(dcp),
                        MakeTestDcp(DcpCameraModel(profiles::capture(files, "bayer"), {}))) &&
                        WriteFileBytes(PathFromQString(single), MakeTestDcp("Trichrome Test Synthetic LinearRaw")),
                        "write test DCPs");
                s.loadInputProfile(QUrl::fromLocalFile(icm).toString(QUrl::FullyEncoded));
                step = Icc; break;
            }
            case Icc:
                compare("icc");
                iccId = id;
                iccBins = after;
                s.recipe("ICC", "save");
                require(QFile::remove(icm), "remove test ICM");
                step = IccShot; break;
            case IccShot:
                iccRevision = s.revision();
                beforeBins = info.value("before").toList();
                checkTone("stone");
                require(win->color() == QColor("#252523"), "expected Stone on first launch");
                shot("icc");
                {
                    QSettings saved;
                    saved.setValue("appearance/uiTone", "light");
                    saved.sync();
                    TrichromeImageProvider images;
                    Studio legacy(&images, temp->filePath("tone-legacy"));
                    require(legacy.uiTone() == "stone", "retired light tone should use Stone");
                    saved.remove("appearance/uiTone");
                }
                require(item("calibrationTab")->property("glyph") == "profile" &&
                        item("calibrationTab")->property("text") == QStringLiteral("校准") &&
                        item("lensTab")->property("glyph") == "lens", "workspace tab icons");
                click("lensTab");
                require(!win->findChild<QObject*>("namingTab"), "naming should be inside Output");
                step = LensPage; break;
            case LensPage:
                checkUnchangedPreview();
                item("inputPanel1"); item("outputPanel0"); item("outputDirectory");
                require(item("vigCorrection")->property("glyph") == "vignette" &&
                        item("caCorrection")->property("glyph") == "prism" &&
                        item("distCorrection")->property("glyph") == "warp", "lens controls need distinct icons");
                require(item("outputSuffix")->property("text") == "_icc" &&
                        !win->findChild<QQuickItem*>("inputProfilePanel")->isVisible() &&
                        win->grabWindow().save(out + "/studio-lens-naming.png"), "lens and output settings");
                click("calibrationTab");
                click("recipeTab");
                step = RecipePage; break;
            case RecipePage:
                checkUnchangedPreview();
                item("inputProfilePanel"); item("recipePanel");
                require(!win->findChild<QQuickItem*>("inputPanel1")->isVisible() &&
                        !win->findChild<QQuickItem*>("namingHeading")->isVisible(), "tab panels overlap");
                click("outputTab");
                profile_test::press(item("toneDark"));
                step = DarkTone; break;
            case DarkTone:
                checkTone("dark");
                checkUnchangedPreview();
                darkLevel = win->color().lightness();
                require(!item("appendFiles")->property("primary").toBool(), "dark action style not applied");
                shot("tone-dark");
                profile_test::press(item("toneGray"));
                step = GrayTone; break;
            case GrayTone:
                checkTone("gray");
                checkUnchangedPreview();
                require(win->color().lightness() > darkLevel, "gray should be lighter than dark");
                shot("tone-gray");
                profile_test::press(item("toneStone"));
                step = StoneTone; break;
            case StoneTone:
                checkTone("stone");
                checkUnchangedPreview();
                require(win->color() == QColor("#252523") && item("appendFiles")->property("primary").toBool(),
                        "Stone background or action style not applied");
                shot("tone-stone");
                openWatch(true);
                step = WideWatch; break;
            case WideWatch:
                checkWatch();
                click("profileToggle");
                step = Disabled; break;
            case Disabled: {
                require(!enabled && id == iccId && after != iccBins, "disable profile");
                click("profileToggle");
                const auto broken = temp->filePath("Broken.icc");
                require(WriteFileBytes(PathFromQString(broken), "broken"), "write invalid ICC");
                s.loadInputProfile(broken);
                step = Corrupt; break;
            }
            case Corrupt:
                require(!s.profileError().isEmpty() && enabled && id == iccId && after == iccBins,
                        "invalid ICC replaced active profile");
                s.loadInputProfile(single);
                step = Mismatch; break;
            case Mismatch: {
                require(s.profileError().contains("mismatch") && enabled && id == iccId && after == iccBins,
                        "single-camera DCP accepted for a trichrome image");
                const auto ccm = temp->filePath("tri.ccm.json");
                require(WriteFileBytes(PathFromQString(ccm), R"({
                    "version":2,"input_kind":"tri","sensor_mode":"bayer","capture_count":3,
                    "pipeline":"sensor-linear-extract-v1","matrix_input":"trichrome_native_linear",
                    "target_color_space":"linear_srgb_d65","matrix_3x3_row_major":[0.8,0,0,0,1,0,0,0,0.9],
                    "fixed_channel_gains":[0.8,1,0.9],"normalized_matrix":[1,0,0,0,1,0,0,0,1],
                    "sources":[{"role":"red","available":true},{"role":"green","available":true},
                               {"role":"blue","available":true}]})"), "write synthetic CCM");
                s.set("ccm", ccm);
                step = Ccm; break;
            }
            case Ccm:
                require(!enabled && id == iccId && !cfg.value("ccm").toString().isEmpty() &&
                        !info.contains("inputProfile") && after != iccBins, "CCM did not suppress ICC");
                click("profileToggle");
                step = Reenabled; break;
            case Reenabled:
                require(enabled && !cfg.contains("ccm") && after == iccBins, "ICC did not suppress CCM");
                click("profileRemove");
                require(!s.cfg().contains("inputProfile"), "remove profile");
                s.recipe("ICC", "load");
                step = Restored; break;
            case Restored:
                require(enabled && id == iccId && after == iccBins, "recipe lost archived ICC");
                s.set("format", "tiff_native_linear");
                step = Native; break;
            case Native:
                require(enabled && !info.contains("inputProfile") && after != iccBins &&
                        item("inputProfilePanel")->property("skipped").toBool(), "native bypass");
                s.set("format", "tiff");
                step = Queue; break;
            case Queue:
                require(after == iccBins, "ICC not restored after bypass");
                s.hold(true);
                s.enqueue("current");
                require(s.paused() && s.remaining() == 1, "pause ICC job");
                s.loadInputProfile(dcp);
                step = Swapped; break;
            case Swapped:
                compare("dcp");
                require(id != iccId && after != iccBins && profiles::canEmbed(cfg), "DCP selection");
                require(QFile::remove(dcp), "remove test DCP");
                s.set("suffix", "_dcp");
                step = DcpShot; break;
            case DcpShot:
                shot("dcp");
                s.hold(false);
                step = CheckIcc; break;
            case CheckIcc:
                iccGreen = profile_test::greenMidpoint(exported("Synthetic_10_3_R_icc.tif"));
                // G=28480 at the center of the test ramp. The assigned sRGB
                // input transfer curve takes this below 0.2 in linear Rec.2020.
                require(iccGreen > 8000 && iccGreen < 13000, "queued ICC transform changed");
                s.enqueue("current");
                step = CheckDcp; break;
            case CheckDcp:
                require(std::abs(profile_test::greenMidpoint(exported("Synthetic_10_3_R_dcp.tif")) -
                                 iccGreen) > 500, "DCP and ICC rendered the same midpoint");
                require(QMetaObject::invokeMethod(item("outputFormat"), "activated", Q_ARG(int, 4)),
                        "select embedded DCP from the format menu");
                require(s.cfg().value("format") == "dng_profile", "DCP embedding disabled");
                s.set("suffix", "_embedded");
                s.enqueue("current");
                step = Embedded; break;
            case Embedded:
                profile_test::checkEmbedding(exported("Synthetic_10_3_R_embedded.dng"));
                s.clear(-1);
                s.set("kind", "white");
                s.set("zh", false);
                s.set("suffix", "_single");
                win->resize(1030, 705);
                s.add({folder + "/Synthetic_10_1_W.dng"});
                step = White; break;
            case White:
                require(!enabled && id.isEmpty() && cfg.value("format") == "tiff", "input mode reset");
                s.loadInputProfile(single);
                step = Compact; break;
            case Compact:
                compare("dcp");
                require(!profiles::canEmbed(cfg), "single RAW cannot embed DCP");
                step = CompactShot; break;
            case CompactShot:
                checkTone("stone");
                shot("profile-compact");
                click("recipeShortcut");
                step = RecipePopup; break;
            case RecipePopup: {
                auto* popup=win->findChild<QObject*>("recipePopup");
                require(popup&&popup->property("visible").toBool(),"footer popup closed");
                auto* content=popup->property("contentItem").value<QQuickItem*>();
                require(content&&content->height()>60&&QRectF(0,0,win->width(),win->height()).contains(
                    content->mapRectToItem(nullptr,content->boundingRect())),"footer popup outside window");
                require(QMetaObject::invokeMethod(popup,"close"),"close footer popup");
                step = CompactStart; break;
            }
            case CompactStart:
                openWatch(false);
                step = CompactWatch; break;
            case CompactWatch:
                checkWatch();
                s.enqueue("current");
                step = CheckWhite; break;
            case CheckWhite:
                require(profile_test::greenMidpoint(exported("Synthetic_10_1_W_single.tif")) > 0,
                        "empty single-camera DCP image");
                s.clear(-1);
                s.set("kind", "mix");
                s.set("output", temp->path());
                s.add({folder + "/Synthetic_10_2_RGB.dng"});
                step = Mix; break;
            case Mix: {
                require(!enabled && id.isEmpty() && cfg.value("format") == "tiff", "mixed RAW mode reset");
                const auto bytes = color::CreateIccProfile(color::kSrgb);
                require(WriteFileBytes(PathFromQString(icm), QByteArray(
                        reinterpret_cast<const char*>(bytes.data()), qsizetype(bytes.size()))), "rewrite ICM");
                s.loadInputProfile(icm);
                step = MixIcc; break;
            }
            case MixIcc:
                compare("icc");
                s.set("suffix", "_mixicc");
                s.enqueue("current");
                step = CheckMixIcc; break;
            case CheckMixIcc:
                iccGreen = profile_test::greenMidpoint(temp->filePath("Synthetic_10_2_RGB_mixicc.tif"));
                s.loadInputProfile(single);
                step = MixDcp; break;
            case MixDcp:
                compare("dcp");
                s.set("suffix", "_mixdcp");
                s.enqueue("current");
                step = Finish; break;
            case Finish: {
                const auto dcpGreen = profile_test::greenMidpoint(temp->filePath("Synthetic_10_2_RGB_mixdcp.tif"));
                require(iccGreen > 0 && dcpGreen > 0 && std::abs(dcpGreen - iccGreen) > 500,
                        "mixed RAW ICC and DCP rendered the same midpoint");
                std::fprintf(stderr, "PASS mixed RAW TIFF: 16-bit center G with ICC %d, DCP %d\n", iccGreen, dcpGreen);
                timer->stop();
                std::fprintf(stderr, "PASS profiles: ICC archive, rejection, CCM, bypass, queue, "
                             "three-shot and single DCP, embedded DNG, UI tones, auto-export and direct tether folder\n");
                QCoreApplication::exit(0);
                return;
            }
            }
        } catch (const std::exception& e) {
            timer->stop();
            std::fprintf(stderr, "FAIL profiles step %d: %s | %s | %s | %s | %s\n", int(step), e.what(),
                         qPrintable(s.profileError()), qPrintable(s.info()), qPrintable(s.status()),
                         qPrintable(row.value("error").toString()));
            QCoreApplication::exit(101);
        } catch (...) {
            timer->stop();
            std::fprintf(stderr, "FAIL profiles step %d: fixture or SDK failure\n", int(step));
            QCoreApplication::exit(101);
        }
    });
    QTimer::singleShot(90000, timer, [&s] {
        std::fprintf(stderr, "FAIL profiles timeout: %s | %s | %s\n",
                     qPrintable(s.profileError()), qPrintable(s.info()), qPrintable(s.status()));
        QCoreApplication::exit(102);
    });
    timer->start(325);
}
