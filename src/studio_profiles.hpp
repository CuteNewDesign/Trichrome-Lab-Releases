#pragma once
#include "dcp_pipeline.hpp"
#include "input_icc.hpp"
#include "qt_path_utils.hpp"
#include "source_metadata.hpp"
#include <QDir>
#include <QRegularExpression>
#include <QSaveFile>
#include <QVariantMap>

namespace softloaf::trichrome::desktop::profiles {

inline QString folder(const QString& state) {
    return QDir(state).filePath("input-profiles");
}

inline QString hash(const QByteArray& data) {
    return QString::fromLatin1(QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex());
}

inline QByteArray read(const QString& path) {
    QFile file(path);
    if (!QFileInfo(path).isFile() || !file.open(QIODevice::ReadOnly) ||
        file.size() <= 0 || file.size() > kMaxInputIccBytes) return {};
    const auto data = file.read(kMaxInputIccBytes + 1);
    return data.size() == file.size() && data.size() <= kMaxInputIccBytes ? data : QByteArray{};
}

// Current frame metadata is checked on import and again for each rendered
// frame. A profile from a camera cannot stand in for a three-shot rig.
inline CompositeMetadata capture(const QStringList& files, const QString& sensor) {
    if (files.size() == 3) {
        ProjectTrichromeGroup group;
        const char* roles[] = {"red","green","blue"};
        for (int i=0; i<3; ++i) {
            ProjectTrichromeSource source;
            source.role = roles[i];
            source.path = files[i].toStdString();
            group.sources.push_back(std::move(source));
        }
        return MetadataForGroup(group, sensor);
    }
    CompositeMetadata meta;
    if (files.size() == 1) meta.representative = ReadCaptureMetadata(PathFromQString(files.front()));
    return meta;
}

// A recipe only needs this immutable content ID. Replacing the source file
// or selecting another profile cannot recolor a pending export after restart.
inline QVariantMap importFile(const QString& path, const QString& state, const QStringList& files,
                              const QString& sensor, QString* error) {
    const QFileInfo file(path);
    QString type = file.suffix().toLower();
    if (type == "icm") type = "icc";
    if (type != "icc" && type != "dcp") {
        *error = "Choose an ICC, ICM or DCP file / 请选择 ICC、ICM 或 DCP 文件";
        return {};
    }
    const auto data = read(path);
    if (data.isEmpty()) {
        *error = "Unreadable, empty or over 32 MB / 文件无法读取、为空或超过 32 MB";
        return {};
    }
    QString name;
    QVariantMap info;
    if (type == "icc") {
        if (!ValidateInputIcc(data, &name, error)) return {};
    } else {
        DcpSettings dcp;
        if (!ParseDcpSettings(data, &dcp, error)) {
            if (!error->contains(" / ")) *error += " / 无效的 DCP，请检查相机或合成系统标识";
            return {};
        }
        if (!files.isEmpty() && !DcpMatchesCapture(capture(files,sensor),dcp,files.size()==3,error)) return {};
        name = dcp.name;
        info["model"] = dcp.restriction;
        info["embeddable"] = dcp.embeddable;
    }
    const auto id = hash(data);
    const auto dir = folder(state);
    QSaveFile dest(QDir(dir).filePath(id+"."+type));
    if (state.isEmpty() || !QDir().mkpath(dir) || !dest.open(QIODevice::WriteOnly) ||
        dest.write(data) != data.size() || !dest.commit()) {
        *error = "Could not store the input profile / 无法保存输入配置文件";
        return {};
    }
    info["id"] = id;
    info["name"] = name.simplified().left(256);
    info["file"] = file.fileName();
    info["type"] = type;
    return info;
}

inline QByteArray resolve(const QVariantMap& info, const QString& state) {
    static const QRegularExpression sha256("^[0-9a-f]{64}$");
    const auto id = info.value("id").toString(), type = info.value("type").toString();
    if (state.isEmpty() || !sha256.match(id).hasMatch() || (type!="icc" && type!="dcp")) return {};
    const auto data = read(QDir(folder(state)).filePath(id+"."+type));
    return hash(data)==id ? data : QByteArray{};
}

inline bool canEmbed(const QVariantMap& config) {
    const auto info = config.value("inputProfile").toMap();
    return config.value("kind")=="tri" && config.value("profileEnabled").toBool() &&
           info.value("type")=="dcp" && info.value("embeddable").toBool();
}

} // namespace softloaf::trichrome::desktop::profiles
