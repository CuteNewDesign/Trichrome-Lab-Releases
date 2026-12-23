#include "lab_upgrade.hpp"

#include <QTemporaryDir>
#include <QFile>

using namespace softloaf::trichrome::desktop;

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    QTemporaryDir temp;
    if (!temp.isValid()) return 1;
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, temp.path());
    QSettings::setPath(QSettings::IniFormat, QSettings::SystemScope, temp.path());
    app.setOrganizationName("LabUpgradeFixture");
    app.setApplicationName(previousLabName);
    const QString tone = "appearance/uiTone";
    const QString presets = "rgbLightAir/softwarePresets";
    const QByteArray fixture = R"([{"name":"AIR","r":41}])";
    {
        QSettings old;
        old.setValue(tone, "gray");
        old.setValue(presets, fixture);
    }
    app.setApplicationName("Trichrome Lab");
    importLabPreferences();
    QSettings settings;
    if (settings.value(tone).toString() != "gray" ||
        settings.value(presets).toByteArray() != fixture) return 2;
    settings.setValue(tone, "stone");
    settings.remove(presets);
    importLabPreferences();
    if (settings.contains(presets) || settings.value(tone).toString() != "stone") return 3;

    const QString current = temp.filePath("Trichrome Lab");
    const QString old = temp.filePath(previousLabName);
    if (labDataDirectory(current) != current) return 4;
    if (!QDir().mkpath(old + "/LightCalibration") || !QDir().mkpath(current + "/logs")) return 5;
    if (labDataDirectory(current) != old) return 6;
    QFile queue(current + "/studio05.json");
    if (!queue.open(QFile::WriteOnly) || labDataDirectory(current) != current) return 7;
    QStandardPaths::setTestModeEnabled(true);
    if (labDataDirectory(temp.filePath("isolated")) != temp.filePath("isolated")) return 8;
    return 0;
}
