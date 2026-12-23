#pragma once

#include <array>
#include <optional>
#include <vector>

#include <QByteArray>
#include <QElapsedTimer>
#include <QObject>
#include <QQueue>
#include <QSerialPort>
#include <QSerialPortInfo>
#include <QTimer>
#include <QUrl>
#include <QVariantList>

#include "rgb_light_protocol.hpp"

namespace softloaf::trichrome::desktop {

class RgbLightController : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool available READ available NOTIFY connectionChanged)
    Q_PROPERTY(bool connected READ connected NOTIFY connectionChanged)
    Q_PROPERTY(bool airProtocolSupported READ airProtocolSupported NOTIFY deviceInfoChanged)
    Q_PROPERTY(bool airDevice READ airDevice NOTIFY airAvailabilityChanged)
    Q_PROPERTY(bool airReady READ airReady NOTIFY airAvailabilityChanged)
    Q_PROPERTY(bool airPending READ airPending NOTIFY airAvailabilityChanged)
    Q_PROPERTY(bool commandBusy READ commandBusy NOTIFY commandBusyChanged)
    Q_PROPERTY(QString connectionStatus READ connectionStatus NOTIFY connectionChanged)
    Q_PROPERTY(QString lastError READ lastError NOTIFY errorChanged)
    Q_PROPERTY(QString portName READ portName NOTIFY connectionChanged)
    Q_PROPERTY(QString productModel READ productModel NOTIFY deviceInfoChanged)
    Q_PROPERTY(QString serialNumber READ serialNumber NOTIFY deviceInfoChanged)
    Q_PROPERTY(QString hardwareVersion READ hardwareVersion NOTIFY deviceInfoChanged)
    Q_PROPERTY(QString firmwareVersion READ firmwareVersion NOTIFY deviceInfoChanged)
    Q_PROPERTY(QString protocolVersion READ protocolVersion NOTIFY deviceInfoChanged)
    Q_PROPERTY(bool redEnabled READ redEnabled NOTIFY stateChanged)
    Q_PROPERTY(bool greenEnabled READ greenEnabled NOTIFY stateChanged)
    Q_PROPERTY(bool blueEnabled READ blueEnabled NOTIFY stateChanged)
    Q_PROPERTY(int redLevel READ redLevel NOTIFY stateChanged)
    Q_PROPERTY(int greenLevel READ greenLevel NOTIFY stateChanged)
    Q_PROPERTY(int blueLevel READ blueLevel NOTIFY stateChanged)
    Q_PROPERTY(int shutterMode READ shutterMode NOTIFY stateChanged)
    Q_PROPERTY(int speedMode READ speedMode NOTIFY stateChanged)
    Q_PROPERTY(int focusChannel READ focusChannel NOTIFY stateChanged)
    Q_PROPERTY(bool focusChannelSupported READ focusChannelSupported NOTIFY deviceInfoChanged)
    Q_PROPERTY(quint32 focusMs READ focusMs NOTIFY timingChanged)
    Q_PROPERTY(quint32 stableMs READ stableMs NOTIFY timingChanged)
    Q_PROPERTY(quint32 shotMs READ shotMs NOTIFY timingChanged)
    Q_PROPERTY(quint32 exposureMs READ exposureMs NOTIFY timingChanged)
    Q_PROPERTY(quint32 channelDurationMs READ channelDurationMs NOTIFY timingChanged)
    Q_PROPERTY(double temperatureC READ temperatureC NOTIFY telemetryChanged)
    Q_PROPERTY(double voltageV READ voltageV NOTIFY telemetryChanged)
    Q_PROPERTY(bool shootingActive READ shootingActive NOTIFY progressChanged)
    Q_PROPERTY(int shootingPhase READ shootingPhase NOTIFY progressChanged)
    Q_PROPERTY(int shootingChannel READ shootingChannel NOTIFY progressChanged)
    Q_PROPERTY(int shootingStep READ shootingStep NOTIFY progressChanged)
    Q_PROPERTY(int shootingTotal READ shootingTotal NOTIFY progressChanged)
    Q_PROPERTY(QString faultMessage READ faultMessage NOTIFY faultChanged)
    Q_PROPERTY(bool otaRunning READ otaRunning NOTIFY otaChanged)
    Q_PROPERTY(int otaProgress READ otaProgress NOTIFY otaChanged)
    Q_PROPERTY(QString otaStatus READ otaStatus NOTIFY otaChanged)
    Q_PROPERTY(QVariantList softwarePresets READ softwarePresets NOTIFY presetsChanged)

 public:
    explicit RgbLightController(QObject* parent = nullptr);

    bool available() const { return available_; }
    bool airProtocolSupported() const;
    bool airDevice() const;
    bool airReady() const;
    bool airPending() const { return air_request_.has_value(); }
    bool connected() const { return connected_; }
    bool commandBusy() const { return pending_command_ >= 0 || !command_queue_.isEmpty(); }
    QString connectionStatus() const { return connection_status_; }
    QString lastError() const { return last_error_; }
    QString portName() const { return port_name_; }
    QString productModel() const { return product_model_; }
    QString serialNumber() const { return serial_number_; }
    QString hardwareVersion() const { return hardware_version_; }
    QString firmwareVersion() const { return firmware_version_; }
    QString protocolVersion() const { return protocol_version_; }
    bool redEnabled() const { return channel_enabled_[0]; }
    bool greenEnabled() const { return channel_enabled_[1]; }
    bool blueEnabled() const { return channel_enabled_[2]; }
    int redLevel() const { return channel_level_[0]; }
    int greenLevel() const { return channel_level_[1]; }
    int blueLevel() const { return channel_level_[2]; }
    int shutterMode() const { return shutter_mode_; }
    int speedMode() const { return speed_mode_; }
    int focusChannel() const { return shutter_mode_ == 1 ? 0 : focus_channel_; }
    bool focusChannelSupported() const;
    quint32 focusMs() const { return focus_ms_; }
    quint32 stableMs() const { return stable_ms_; }
    quint32 shotMs() const { return shot_ms_; }
    quint32 exposureMs() const { return exposure_ms_; }
    quint32 channelDurationMs() const { return stable_ms_ + shot_ms_ + exposure_ms_; }
    double temperatureC() const { return temperature_c_; }
    double voltageV() const { return voltage_v_; }
    bool shootingActive() const { return shooting_active_; }
    int shootingPhase() const { return shooting_phase_; }
    int shootingChannel() const { return shooting_channel_; }
    int shootingStep() const { return shooting_step_; }
    int shootingTotal() const { return shooting_total_; }
    QString faultMessage() const { return fault_message_; }
    bool otaRunning() const { return ota_stage_ != OtaStage::Idle; }
    int otaProgress() const { return ota_progress_; }
    QString otaStatus() const { return ota_status_; }
    QVariantList softwarePresets() const;

    Q_INVOKABLE bool applyAirLevels(int red,int green,int blue);
    Q_INVOKABLE bool readAirLevels();
    Q_INVOKABLE void scanNow();
    Q_INVOKABLE void connectDevice();
    Q_INVOKABLE void disconnectDevice();
    Q_INVOKABLE void refreshDevice();
    Q_INVOKABLE void setChannelEnabled(int channel, bool enabled);
    Q_INVOKABLE void setChannelBrightness(int channel, int value);
    Q_INVOKABLE void setAllChannels(bool red_on, int red_value,
                                    bool green_on, int green_value,
                                    bool blue_on, int blue_value);
    Q_INVOKABLE void setShutterMode(int mode);
    Q_INVOKABLE void setSpeedMode(int mode);
    Q_INVOKABLE void setFocusChannel(int channel);
    Q_INVOKABLE void setCustomTiming(int focus_ms, int stable_ms,
                                     int shot_ms, int exposure_ms);
    Q_INVOKABLE void setSimpleCustomTiming(int focus_ms, int channel_duration_ms);
    Q_INVOKABLE void startShooting();
    Q_INVOKABLE void startThreeChannelShooting();
    Q_INVOKABLE void startSingleShooting();
    Q_INVOKABLE void saveSoftwarePreset(const QString& name);
    Q_INVOKABLE void applySoftwarePreset(int index);
    Q_INVOKABLE void deleteSoftwarePreset(int index);
    Q_INVOKABLE void setSerialNumber(const QString& serial_number);
    Q_INVOKABLE void startFirmwareUpdate(const QUrl& firmware_url);
    Q_INVOKABLE void cancelFirmwareUpdate();
    Q_INVOKABLE void shutdown();

 signals:
    void connectionChanged();
    void airAvailabilityChanged();
    // A read returns retained dials. An apply confirms effective output (off = 0).
    void airLevelsFinished(bool ok, int red, int green, int blue);
    void commandBusyChanged();
    void errorChanged();
    void deviceInfoChanged();
    void stateChanged();
    void timingChanged();
    void telemetryChanged();
    void progressChanged();
    void faultChanged();
    void otaChanged();
    void presetsChanged();

 private:
    friend struct RgbLightControllerTestAccess;
    enum class OtaStage {
        Idle,
        WaitingBootloader,
        WaitingInitialC,
        WaitingHeaderAck,
        WaitingHeaderC,
        WaitingDataAck,
        WaitingEotNak,
        WaitingEotAck,
        WaitingFinalAck,
        WaitingApplication,
    };

    struct QueuedCommand {
        quint8 command = 0;
        QByteArray payload;
    };

    struct SoftwarePreset {
        QString name;
        bool channel_enabled[3] = {false, false, false};
        int channel_level[3] = {1, 1, 1};
        int speed_mode = 0;
        int focus_channel = 0;
        quint32 focus_ms = 400;
        quint32 stable_ms = 60;
        quint32 shot_ms = 100;
        quint32 exposure_ms = 150;
    };

    void scanPorts();
    std::optional<QSerialPortInfo> matchingPort() const;
    bool openApplicationPort(const QSerialPortInfo& info);
    bool openBootloaderPort(const QSerialPortInfo& info);
    void closePort();
    void setConnectionStatus(const QString& value);
    void setLastError(const QString& value);
    bool sendRealtimeCommand(quint8 command, const QByteArray& fields);
    void enqueueDeviceRefresh();
    void enqueueCommand(quint8 command, const QByteArray& fields = {});
    void sendNextCommand();
    void handleFrame(const rgb_light::Frame& frame);
    void handleResponse(const rgb_light::Frame& frame);
    void handleTelemetry(const QByteArray& payload);
    void handleStatusEvent(const QByteArray& payload);
    void parseDeviceInfo(const QByteArray& payload);
    void parseTiming(const QByteArray& payload);
    void parseFocusChannel(const QByteArray& payload);
    void handleCommandTimeout();
    void handleSerialError(QSerialPort::SerialPortError error);
    void readSerialData();
    void clearCommandState(bool airConfirmed=false);
    struct AirRequest {
        std::optional<std::array<int,3>> expected;
        std::optional<std::array<int,3>> observed;
        std::optional<quint8> missingWriteAck;
        bool readAck=false;
        bool readRetried=false;
    };
    bool beginAirRequest(std::optional<std::array<int,3>> levels);
    bool retryAirRead();
    void checkAirReadback();

    void beginBootloaderWait();
    void processYmodemBytes(const QByteArray& bytes);
    QByteArray ymodemPacket(quint8 marker, quint8 block, const QByteArray& data) const;
    void sendYmodemHeader(bool empty_header);
    void sendNextYmodemBlock();
    void sendYmodemEot(OtaStage next_stage);
    void resendYmodemPacket();
    void handleOtaTimeout();
    void completeOtaTransfer();
    void failOta(const QString& reason, bool send_cancel = true);
    void resetOtaState();
    void loadSoftwarePresets();
    void persistSoftwarePresets() const;

    QSerialPort serial_;
    QIODevice* command_port_=&serial_; // Existing friend harness uses a QBuffer, never a real port.
    QString usb_description_;
    std::optional<AirRequest> air_request_;
    QTimer scan_timer_;
    QTimer command_timer_;
    QTimer ota_timer_;
    rgb_light::FrameParser parser_;
    QQueue<QueuedCommand> command_queue_;
    int pending_command_ = -1;
    quint8 pending_sequence_ = 0;
    QByteArray pending_payload_;
    QElapsedTimer command_elapsed_;
    quint8 next_sequence_ = 1;
    int missing_scan_count_ = 0;
    bool initial_sync_active_ = false;
    int initial_sync_retries_remaining_ = 0;
    bool auto_connect_ = true;
    bool available_ = false;
    bool connected_ = false;
    QString connection_status_ = QStringLiteral("Searching for device");
    QString last_error_;
    QString port_name_;
    QString product_model_;
    QString serial_number_;
    QString hardware_version_;
    QString firmware_version_;
    QString protocol_version_;
    bool channel_enabled_[3] = {false, false, false};
    int channel_level_[3] = {1, 1, 1};
    std::optional<bool> requested_channel_enabled_[3];
    std::optional<int> requested_channel_level_[3];
    int shutter_mode_ = 0;
    int speed_mode_ = 0;
    int confirmed_shutter_mode_ = 0;
    int confirmed_speed_mode_ = 0;
    int focus_channel_ = 0;
    int confirmed_focus_channel_ = 0;
    std::optional<int> requested_shutter_mode_;
    std::optional<int> requested_speed_mode_;
    std::optional<int> requested_focus_channel_;
    quint32 focus_ms_ = 400;
    quint32 stable_ms_ = 60;
    quint32 shot_ms_ = 100;
    quint32 exposure_ms_ = 150;
    double temperature_c_ = 0.0;
    double voltage_v_ = 0.0;
    bool shooting_active_ = false;
    int shooting_phase_ = 0;
    int shooting_channel_ = -1;
    int shooting_step_ = 0;
    int shooting_total_ = 0;
    QString fault_message_;

    OtaStage ota_stage_ = OtaStage::Idle;
    QByteArray firmware_data_;
    QString firmware_name_;
    qsizetype firmware_offset_ = 0;
    qsizetype last_data_size_ = 0;
    quint8 ymodem_block_ = 1;
    QByteArray last_ymodem_packet_;
    int ymodem_retries_ = 0;
    int consecutive_can_ = 0;
    int ota_progress_ = 0;
    QString ota_status_;
    std::vector<SoftwarePreset> software_presets_;
};

}  // namespace softloaf::trichrome::desktop
