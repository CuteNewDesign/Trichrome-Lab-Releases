#pragma once

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QSettings>
#include <QStandardPaths>

namespace softloaf::trichrome::desktop {

// The pre-release name is only a lookup key for existing local data.
inline const QString previousLabName = QStringLiteral("Trichrome Lab Test");

inline QString labDataDirectory(const QString& current =
        QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)) {
    if (current.isEmpty() || QStandardPaths::isTestModeEnabled()) return current;
    const auto previous = QFileInfo(current).dir().filePath(previousLabName);
    const auto hasLibrary = [](const QDir& dir) {
        return dir.exists("studio05.json") || dir.exists("LightCalibration") ||
               dir.exists("input-profiles") || dir.exists("flat-fields") || dir.exists("ccm");
    };
    // Keep the queue and its profile/flat-field archives together. A log or
    // cache created in the new location does not constitute a new library.
    return !hasLibrary(QDir(current)) && hasLibrary(QDir(previous)) ? previous : current;
}

inline void importLabPreferences() {
    QSettings current;
    current.setFallbacksEnabled(false);
    const auto done = QStringLiteral("upgrade/importedLabPreferences");
    if (current.value(done).toBool()) return;
    QSettings previous(QSettings::defaultFormat(), QSettings::UserScope,
                       QCoreApplication::organizationName(), previousLabName);
    previous.setFallbacksEnabled(false);
    for (const auto& key : {QStringLiteral("appearance/uiTone"),
                            QStringLiteral("rgbLightAir/softwarePresets")}) {
        if (!current.contains(key) && previous.contains(key))
            current.setValue(key, previous.value(key));
    }
    // Never resurrect a preset the user later removes.
    if (previous.status() == QSettings::NoError) current.setValue(done, true);
}

}  // namespace softloaf::trichrome::desktop
