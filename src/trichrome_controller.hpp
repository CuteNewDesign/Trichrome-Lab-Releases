#pragma once

#include <filesystem>
#include <array>
#include <deque>
#include <map>
#include <set>
#include <string>
#include <vector>

#include <QImage>
#include <QObject>
#include <QPointer>
#include <QThread>
#include <QTimer>
#include <QUrl>
#include <QVariantList>

#include "softloaf_trichrome/image_buf.hpp"
#include "softloaf_trichrome/model.hpp"
#include "calibration_profile.hpp"
#include "dcp_pipeline.hpp"

namespace softloaf::trichrome::desktop {

class TrichromeImageProvider;

class TrichromeController : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList groups READ groups NOTIFY groupsChanged)
    Q_PROPERTY(int activeGroup READ activeGroup NOTIFY activeGroupChanged)
    Q_PROPERTY(QString beforeCcmSource READ beforeCcmSource NOTIFY previewChanged)
    Q_PROPERTY(QString previewSource READ previewSource NOTIFY previewChanged)
    Q_PROPERTY(QString status READ status NOTIFY statusChanged)
    Q_PROPERTY(QString sensorMode READ sensorMode WRITE setSensorMode NOTIFY sensorModeChanged)
    Q_PROPERTY(QString roleOrder READ roleOrder WRITE setRoleOrder NOTIFY roleOrderChanged)
    Q_PROPERTY(QString sortMode READ sortMode WRITE setSortMode NOTIFY sortModeChanged)
    Q_PROPERTY(bool hasPreview READ hasPreview NOTIFY previewChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
    Q_PROPERTY(bool exporting READ exporting NOTIFY exportProgressChanged)
    Q_PROPERTY(int exportProgressCurrent READ exportProgressCurrent NOTIFY exportProgressChanged)
    Q_PROPERTY(int exportProgressTotal READ exportProgressTotal NOTIFY exportProgressChanged)
    Q_PROPERTY(QString exportProgressText READ exportProgressText NOTIFY exportProgressChanged)
    Q_PROPERTY(bool processProgressActive READ processProgressActive NOTIFY processProgressChanged)
    Q_PROPERTY(int processProgressCurrent READ processProgressCurrent NOTIFY processProgressChanged)
    Q_PROPERTY(int processProgressTotal READ processProgressTotal NOTIFY processProgressChanged)
    Q_PROPERTY(int previewReadyCount READ previewReadyCount NOTIFY processProgressChanged)
    Q_PROPERTY(int completeGroupCount READ completeGroupCount NOTIFY groupsChanged)
    Q_PROPERTY(QString hotFolderPath READ hotFolderPath NOTIFY hotFolderChanged)
    Q_PROPERTY(bool hotFolderEnabled READ hotFolderEnabled WRITE setHotFolderEnabled NOTIFY hotFolderChanged)
    Q_PROPERTY(int hotFolderIntervalMs READ hotFolderIntervalMs WRITE setHotFolderIntervalMs NOTIFY hotFolderChanged)
    Q_PROPERTY(bool hotFolderProcessing READ hotFolderProcessing NOTIFY hotFolderChanged)
    Q_PROPERTY(int hotFolderPendingCount READ hotFolderPendingCount NOTIFY hotFolderChanged)
    Q_PROPERTY(int hotFolderProcessedCount READ hotFolderProcessedCount NOTIFY hotFolderChanged)
    Q_PROPERTY(QString hotFolderLastOutput READ hotFolderLastOutput NOTIFY hotFolderChanged)
    Q_PROPERTY(QString exportFormat READ exportFormat WRITE setExportFormat NOTIFY exportSettingsChanged)
    Q_PROPERTY(QString activeFilmMode READ activeFilmMode NOTIFY exportSettingsChanged)
    Q_PROPERTY(bool filmFlatActive READ filmFlatActive NOTIFY exportSettingsChanged)
    Q_PROPERTY(QString activeCalibration READ activeCalibration WRITE setActiveCalibration NOTIFY exportSettingsChanged)
    Q_PROPERTY(QString exportColorSpace READ exportColorSpace WRITE setExportColorSpace NOTIFY exportSettingsChanged)
    Q_PROPERTY(QString exportNameSuffix READ exportNameSuffix WRITE setExportNameSuffix NOTIFY exportSettingsChanged)
    Q_PROPERTY(QString exportFolder READ exportFolder NOTIFY exportSettingsChanged)
    Q_PROPERTY(QString dcpSystem READ dcpSystem WRITE setDcpSystem NOTIFY exportSettingsChanged)
    Q_PROPERTY(QString dcpProfileName READ dcpProfileName NOTIFY exportSettingsChanged)
    Q_PROPERTY(bool dcpProfileLoaded READ dcpProfileLoaded NOTIFY exportSettingsChanged)
    Q_PROPERTY(bool dcpPreviewEnabled READ dcpPreviewEnabled WRITE setDcpPreviewEnabled NOTIFY dcpPreviewChanged)
    Q_PROPERTY(QString dcpNeutral READ dcpNeutral WRITE setDcpNeutral NOTIFY exportSettingsChanged)
    Q_PROPERTY(bool dcpAutoExport READ dcpAutoExport WRITE setDcpAutoExport NOTIFY exportSettingsChanged)
    Q_PROPERTY(bool dcpUncompressed READ dcpUncompressed WRITE setDcpUncompressed NOTIFY exportSettingsChanged)

 public:
    struct ExportSettings {
        QString format = "dng";
        QString color_space = "aces_ap0_linear";
        int bit_depth = 16;
        QString name_suffix = "_rgb";
        DcpSettings dcp;
    };

    explicit TrichromeController(TrichromeImageProvider* image_provider,
                                 QObject* parent = nullptr);

    QVariantList groups() const { return groups_model_; }
    int activeGroup() const { return active_group_; }
    QString beforeCcmSource() const { return hasPreview() ? before_ccm_source_ : QString(); }
    QString previewSource() const { return preview_source_; }
    QString status() const { return status_; }
    QString sensorMode() const { return sensor_mode_; }
    QString roleOrder() const { return role_order_; }
    QString sortMode() const { return sort_mode_; }
    bool hasPreview() const { return !preview_source_.isEmpty(); }
    bool busy() const { return busy_; }
    bool exporting() const { return exporting_; }
    int exportProgressCurrent() const { return export_progress_current_; }
    int exportProgressTotal() const { return export_progress_total_; }
    QString exportProgressText() const { return export_progress_text_; }
    bool processProgressActive() const { return process_progress_active_; }
    int processProgressCurrent() const { return process_progress_current_; }
    int processProgressTotal() const { return process_progress_total_; }
    int previewReadyCount() const;
    int completeGroupCount() const { return static_cast<int>(files_.size()) / 3; }
    QString hotFolderPath() const { return hot_folder_path_; }
    bool hotFolderEnabled() const { return hot_folder_enabled_; }
    int hotFolderIntervalMs() const { return hot_folder_interval_ms_; }
    bool hotFolderProcessing() const { return hot_folder_processing_; }
    int hotFolderPendingCount() const;
    int hotFolderProcessedCount() const { return hot_folder_processed_count_; }
    QString hotFolderLastOutput() const { return hot_folder_last_output_; }
    QString exportFormat() const { return export_format_; }
    QString activeFilmMode() const {
        return ccm_active_ && ccm_context_["version"].toInt()==4 ? ccm_context_["film_mode"].toString() : QString();
    }
    bool filmFlatActive() const { return ccm_active_ && ccm_flat_.active(); }
    QString activeCalibration() const { return active_calibration_; }
    QString exportColorSpace() const { return export_color_space_; }
    QString exportNameSuffix() const { return export_name_suffix_; }
    QString exportFolder() const { return export_folder_; }
    QString dcpSystem() const { return dcp_settings_.system; }
    QString dcpProfileName() const { return dcp_settings_.name; }
    bool dcpProfileLoaded() const { return dcp_settings_.active(); }
    bool dcpPreviewEnabled() const { return dcp_preview_enabled_; }
    void setDcpPreviewEnabled(bool enabled);
    QString dcpNeutral() const;
    bool dcpAutoExport() const { return dcp_auto_export_; }
    bool dcpUncompressed() const { return dcp_settings_.uncompressed; }
    Q_INVOKABLE void chooseDcpProfile(bool chinese);
    Q_INVOKABLE void clearDcpProfile();
    Q_INVOKABLE void openDcpPerformanceLog();
    Q_INVOKABLE void openDcpComposite(bool chinese);

    Q_INVOKABLE void chooseImport();
    Q_INVOKABLE void chooseImportFiles();
    Q_INVOKABLE void chooseImportFolder();
    Q_INVOKABLE void chooseHotFolder();
    Q_INVOKABLE void chooseExportFolder();
    Q_INVOKABLE void clearExportFolder();
    Q_INVOKABLE void scanHotFolderNow();
    Q_INVOKABLE void clear();
    Q_INVOKABLE void setActiveGroup(int index);
    Q_INVOKABLE void deleteGroup(int index);
    Q_INVOKABLE void composeActive();
    Q_INVOKABLE void chooseExport();
    Q_INVOKABLE void exportUsingPreferences(const QVariantList& selected_group_indexes);
    Q_INVOKABLE void exportCurrentUsingPreferences();
    Q_INVOKABLE void exportAllUsingPreferences();
    Q_INVOKABLE void startExport(const QUrl& folder_url,
                                 bool export_all,
                                 const QString& format,
                                 const QString& color_space,
                                 int bit_depth,
                                 const QString& name_suffix);
    Q_INVOKABLE void startExportSelected(const QUrl& folder_url,
                                         const QVariantList& group_indexes,
                                         const QString& format,
                                         const QString& color_space,
                                         int bit_depth,
                                         const QString& name_suffix);
    Q_INVOKABLE QString displayPath(const QUrl& url) const;
    Q_INVOKABLE bool openFolder(const QString& folder) const;
    Q_INVOKABLE void shutdown();

 public slots:
    void setSensorMode(const QString& value);
    void setRoleOrder(const QString& value);
    void setSortMode(const QString& value);
    void setHotFolderEnabled(bool enabled);
    void setHotFolderIntervalMs(int value);
    void setExportFormat(const QString& value);
    void setDcpSystem(const QString& value);
    void setDcpNeutral(const QString& value);
    void setDcpAutoExport(bool enabled);
    void setDcpUncompressed(bool enabled);
    void setActiveCalibration(const QString& path_or_empty);
    void setExportColorSpace(const QString& value);
    void setExportNameSuffix(const QString& value);

 signals:
    void groupsChanged();
    void activeGroupChanged();
    void previewChanged();
    void statusChanged();
    void sensorModeChanged();
    void roleOrderChanged();
    void sortModeChanged();
    void busyChanged();
    void exportProgressChanged();
    void processProgressChanged();
    void hotFolderChanged();
    void exportSettingsChanged();
    void exportCompleted(QString folder, int exportedCount);
    void dcpPreviewChanged();
    void rawQualityWarning(QString details);

 private:
    struct SourceFile {
        std::filesystem::path path;
        int selection_index = 0;
    };

    struct HotFileState {
        std::uintmax_t size = 0;
        std::filesystem::file_time_type modified{};
        int stable_polls = 0;
    };

    struct HotFolderBatch {
        std::vector<std::filesystem::path> paths;
        std::vector<std::string> identities;
        std::filesystem::path output;
        QString sensor_mode;
        QString role_order;
        QString color_space;
        QString format = QStringLiteral("dng");
        bool ccm_active = false;                   // 光谱校准跟随全局设置
        CalibrationTransform ccm;
        DcpSettings dcp;
        bool dcp_preview_enabled = true;
    };

    void setStatus(QString status);
    void setBusy(bool busy);
    void setExportProgress(bool exporting, int current, int total, QString text);
    void setProcessProgress(bool active, int current, int total);
    void resetPreviewReadiness(int total);
    void markPreviewReady(int group_index, bool ready);
    void importPicked(const std::vector<std::filesystem::path>& picked);
    std::vector<std::filesystem::path> resolveImportSelection(
        const std::vector<std::filesystem::path>& picked) const;
    void addFiles(std::vector<std::filesystem::path> paths);
    void addWorker(QThread* worker, const QString& task_name);
    void cancelAndDrainWorkers(int timeout_ms);
    void requestBackgroundFrameProcessingStop();
    void exportActiveTo(const QString& folder, const ExportSettings& settings);
    void exportGroupsTo(const QString& folder,
                        const ExportSettings& settings,
                        std::vector<int> group_indexes);
    void exportAllTo(const QString& folder, const ExportSettings& settings);
    void exportPreferredGroups(std::vector<int> group_indexes);
    QString defaultExportFolder() const;
    void startBackgroundFrameProcessing();
    void refreshDcpPreviews();
    void scanHotFolder();
    void startNextHotFolderBatch();
    void regroup();
    void rebuildGroupModel();
    ProjectTrichromeGroup projectGroupFor(int group_index) const;
    std::vector<std::filesystem::path> pathsForGroup(int group_index) const;
    QString fileFilter() const;
    QString publishPreview(const QImage& image, const QImage& before = {});
    void publishGroupThumbnail(int group_index, const QImage& image);

    std::vector<SourceFile> files_;
    QVariantList groups_model_;
    int active_group_ = -1;
    QString preview_source_, before_ccm_source_;
    QString status_ = "No photos loaded";
    QString sensor_mode_ = "bayer";
    QString role_order_ = "RGB";
    QString sort_mode_ = "filename";
    bool busy_ = false;
    bool exporting_ = false;
    int export_progress_current_ = 0;
    int export_progress_total_ = 0;
    QString export_progress_text_;
    bool process_progress_active_ = false;
    int process_progress_current_ = 0;
    int process_progress_total_ = 0;
    std::vector<bool> preview_ready_groups_;
    int preview_rev_ = 0;
    int thumbnail_rev_ = 0;
    int compose_generation_ = 0;
    int process_generation_ = 0;
    int export_generation_ = 0;
    int active_workers_ = 0;
    QImage current_preview_;
    TrichromeImageProvider* image_provider_ = nullptr;
    std::vector<QPointer<QThread>> workers_;
    QTimer hot_folder_timer_;
    QString hot_folder_path_;
    bool hot_folder_enabled_ = false;
    int hot_folder_interval_ms_ = 2000;
    bool hot_folder_processing_ = false;
    int hot_folder_processed_count_ = 0;
    QString hot_folder_last_output_;
    int hot_folder_generation_ = 0;
    std::map<std::string, HotFileState> hot_folder_file_states_;
    std::set<std::string> hot_folder_consumed_identities_;
    std::set<std::string> hot_folder_queued_identities_;
    std::set<std::string> hot_folder_reserved_outputs_;
    std::deque<HotFolderBatch> hot_folder_queue_;
    QString export_format_ = "dng";
    DcpSettings dcp_settings_;
    bool dcp_preview_enabled_ = true;
    bool dcp_auto_export_ = true;
    bool direct_dcp_import_ = false;
    QString active_calibration_;                     // .ccm.json 路径, 空=停用
    bool ccm_active_ = false;
    std::array<double, 9> ccm_matrix_ = {1,0,0, 0,1,0, 0,0,1};
    QJsonObject ccm_context_;
    FilmFlat ccm_flat_;
    ccm::Mat3d ccm_roots_{};
    std::string ccm_identity_ = "none";              // 缓存指纹用
    QString export_color_space_ = "acescg_linear";
    QString export_name_suffix_ = "_rgb";
    QString export_folder_;
};

}  // namespace softloaf::trichrome::desktop
