#include "rgb_light_controller.hpp"

#include <algorithm>

#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLoggingCategory>
#include <QRegularExpression>
#include <QSettings>
#include <QVariantMap>
#include <QVersionNumber>

namespace softloaf::trichrome::desktop {
Q_LOGGING_CATEGORY(rgbLightLog, "trichrome.rgb_light")

namespace {

constexpr quint8 kCommandType = 0x01;
constexpr quint8 kResponseType = 0x81;
constexpr quint8 kTelemetryType = 0x82;
constexpr quint8 kStatusEventType = 0x83;
constexpr quint8 kSetFocusChannelCommand = 0x14;
constexpr quint8 kReadFocusChannelCommand = 0x15;
constexpr quint8 kAck = 0x06;
constexpr quint8 kNak = 0x15;
constexpr quint8 kCan = 0x18;
constexpr quint8 kCrcRequest = 0x43;
constexpr quint8 kSoh = 0x01;
constexpr quint8 kStx = 0x02;
constexpr quint8 kEot = 0x04;

QString ResultDescription(quint8 result) {
    switch (result) {
        case 0x01: return QStringLiteral("Unknown command or invalid command length");
        case 0x02: return QStringLiteral("Invalid command length");
        case 0x03: return QStringLiteral("Invalid parameter");
        case 0x04: return QStringLiteral("Device is busy");
        case 0x05: return QStringLiteral("Command is not implemented");
        default: return QStringLiteral("Device rejected the command");
    }
}

QString FaultDescription(quint8 fault, quint16 value) {
    switch (fault) {
        case 1:
            return QStringLiteral("Over-temperature: %1 °C").arg(value / 10.0, 0, 'f', 1);
        case 2:
            return QStringLiteral("Under-voltage: %1 V").arg(value / 100.0, 0, 'f', 2);
        case 3:
            return QStringLiteral("LED driver fault");
        default:
            return QStringLiteral("Device fault %1").arg(fault);
    }
}

}  // namespace

RgbLightController::RgbLightController(QObject* parent)
    : QObject(parent) {
    for(auto signal : {&RgbLightController::connectionChanged, &RgbLightController::deviceInfoChanged,
                       &RgbLightController::commandBusyChanged, &RgbLightController::otaChanged,
                       &RgbLightController::progressChanged, &RgbLightController::faultChanged})
        connect(this,signal,this,&RgbLightController::airAvailabilityChanged);
    const auto abortOnBusy=[this]{
        if(airPending() && (shooting_active_ || !fault_message_.isEmpty())){
            setLastError(QStringLiteral("AIR became busy or reported a fault"));
            clearCommandState();
        }
    };
    connect(this,&RgbLightController::progressChanged,this,abortOnBusy);
    connect(this,&RgbLightController::faultChanged,this,abortOnBusy);
    scan_timer_.setInterval(1000);
    command_timer_.setSingleShot(true);
    ota_timer_.setSingleShot(true);

    connect(&scan_timer_, &QTimer::timeout, this, &RgbLightController::scanPorts);
    connect(&command_timer_, &QTimer::timeout, this,
            &RgbLightController::handleCommandTimeout);
    connect(&ota_timer_, &QTimer::timeout, this, &RgbLightController::handleOtaTimeout);
    connect(&serial_, &QSerialPort::readyRead, this, &RgbLightController::readSerialData);
    connect(&serial_, &QSerialPort::errorOccurred, this,
            &RgbLightController::handleSerialError);

    scan_timer_.start();
    loadSoftwarePresets();
    // Verification can shut down the controller before the first event loop.
    QTimer::singleShot(0, this, [this] {
        if (scan_timer_.isActive()) scanPorts();
    });
}

QVariantList RgbLightController::softwarePresets() const {
    QVariantList result;
    result.reserve(static_cast<qsizetype>(software_presets_.size()));
    for (qsizetype index = 0; index < static_cast<qsizetype>(software_presets_.size());
         ++index) {
        const SoftwarePreset& preset = software_presets_[index];
        QVariantMap item;
        item.insert(QStringLiteral("index"), index);
        item.insert(QStringLiteral("name"), preset.name);
        item.insert(QStringLiteral("speedMode"), preset.speed_mode);
        item.insert(QStringLiteral("focusChannel"), preset.focus_channel);
        result.push_back(item);
    }
    return result;
}

bool RgbLightController::focusChannelSupported() const {
    const QVersionNumber version = QVersionNumber::fromString(
        protocol_version_.trimmed().remove(QRegularExpression(QStringLiteral("^[vV]"))));
    return !version.isNull() &&
           QVersionNumber::compare(version, QVersionNumber(1, 3)) >= 0;
}

bool RgbLightController::airReady() const {
    return airDevice() && !initial_sync_active_ && !airPending() && !commandBusy() &&
           !shooting_active_ && !otaRunning() && fault_message_.isEmpty();
}

bool RgbLightController::airProtocolSupported() const {
    // Both revisions use the same RGB state event and acknowledgement layout.
    static const QRegularExpression version(QStringLiteral("^[vV]?1\\.[34](?:\\.[0-9]+)?$"));
    return version.match(protocol_version_.trimmed()).hasMatch();
}

bool RgbLightController::airDevice() const {
    if (!connected_ || !airProtocolSupported()) return false;
    auto normalized=[](QString name){
        return name.trimmed().toUpper().remove(QRegularExpression(QStringLiteral("[ _-]")));
    };
    const QString model=normalized(product_model_);
    if (model=="AIR" || model=="RGBAIR" || model=="LIGHTAIR" || model=="RGBLIGHTAIR" ||
        model=="CUTENEWRGBAIR" || model=="CUTENEWRGBLIGHTAIR") return true;
    // VID/PID are shared. The generic protocol label alone cannot identify AIR.
    static const QRegularExpression airSerial(QStringLiteral("^LIGHT-AIR-[0-9]{4}-[0-9]{4}$"));
    return model=="RGBWRI" && (normalized(usb_description_)=="CUTENEWRGBAIR" ||
                              airSerial.match(serial_number_.trimmed()).hasMatch());
}

bool RgbLightController::applyAirLevels(int red,int green,int blue) {
    return beginAirRequest(std::array<int,3>{red,green,blue});
}

bool RgbLightController::readAirLevels() {
    return beginAirRequest(std::nullopt);
}

bool RgbLightController::beginAirRequest(std::optional<std::array<int,3>> levels) {
    if (!airReady()) {
        setLastError(QStringLiteral("Connect an idle RGB AIR (protocol 1.3 or 1.4)"));
        return false;
    }
    QByteArray set(1,char(0x03));
    if (levels) {
        for (int i=0; i<3; ++i) {
            int v=(*levels)[i];
            if (v<0 || v>100) {
                setLastError(QStringLiteral("AIR levels must be in the range 0–100"));
                return false;
            }
            // In protocols 1.3 and 1.4 the on/off flag and the retained level are
            // distinct: even an OFF channel must have brightness 1..100.
            set.append(char(v!=0));
            set.append(char(v?v:std::clamp(channel_level_[i],1,100)));
        }
    }
    air_request_.emplace();
    air_request_->expected=levels;
    if (levels) command_queue_.enqueue({0x03,set});
    command_queue_.enqueue({0x20,QByteArray(1,char(0x20))});
    setLastError({});
    emit commandBusyChanged();
    sendNextCommand();
    return true;
}

bool RgbLightController::retryAirRead() {
    if (!air_request_ || air_request_->readRetried || !airDevice() || otaRunning() ||
        shooting_active_ || !fault_message_.isEmpty()) return false;
    // A lost write ACK or a status event from just before the change can
    // leave the output uncertain. Query the device once, never replay 0x03.
    if (pending_command_ == 0x03) air_request_->missingWriteAck = pending_sequence_;
    else if (pending_command_ != 0x20) return false;
    air_request_->readRetried = true;
    air_request_->observed.reset();
    air_request_->readAck = false;
    command_timer_.stop();
    pending_command_ = -1;
    command_queue_.clear();
    command_queue_.enqueue({0x20, QByteArray(1, char(0x20))});
    sendNextCommand();
    return true;
}

void RgbLightController::checkAirReadback() {
    if (!air_request_ || !air_request_->readAck || !air_request_->observed) return;
    const bool match=!air_request_->expected || *air_request_->expected==*air_request_->observed;
    if (!match && retryAirRead()) return;
    if (!match) setLastError(QStringLiteral("AIR readback differs from the requested RGB levels"));
    clearCommandState(match);
}

void RgbLightController::scanNow() {
    scanPorts();
}

std::optional<QSerialPortInfo> RgbLightController::matchingPort() const {
    const QList<QSerialPortInfo> ports = QSerialPortInfo::availablePorts();
    for (const QSerialPortInfo& info : ports) {
        if (info.hasVendorIdentifier() && info.hasProductIdentifier() &&
            info.vendorIdentifier() == rgb_light::kUsbVendorId &&
            info.productIdentifier() == rgb_light::kUsbProductId) {
            return info;
        }
    }
    return std::nullopt;
}

void RgbLightController::scanPorts() {
    const std::optional<QSerialPortInfo> found = matchingPort();

    // macOS can transiently omit an otherwise healthy USB CDC endpoint from a
    // single enumeration pass. Keep the live port open unless the device is
    // absent for three consecutive scans; real unplug errors are still handled
    // immediately by QSerialPort::errorOccurred.
    if (ota_stage_ == OtaStage::Idle && connected_) {
        if (found) {
            missing_scan_count_ = 0;
        } else {
            ++missing_scan_count_;
            qCWarning(rgbLightLog).noquote()
                << QStringLiteral("USB scan miss %1/3 while connected")
                       .arg(missing_scan_count_);
            if (missing_scan_count_ < 3) return;
        }
    } else if (found) {
        missing_scan_count_ = 0;
    }

    const bool now_available = found.has_value();
    if (available_ != now_available) {
        available_ = now_available;
        emit connectionChanged();
    }

    if (ota_stage_ == OtaStage::WaitingBootloader) {
        if (found && !serial_.isOpen()) openBootloaderPort(*found);
        return;
    }
    if (ota_stage_ == OtaStage::WaitingApplication) {
        if (found && !serial_.isOpen()) {
            ota_stage_ = OtaStage::Idle;
            if (openApplicationPort(*found)) {
                ota_timer_.stop();
                firmware_data_.clear();
                ota_progress_ = 100;
                ota_status_ = QStringLiteral("Firmware update complete");
                scan_timer_.setInterval(1000);
                emit otaChanged();
            } else {
                ota_stage_ = OtaStage::WaitingApplication;
            }
        }
        return;
    }
    if (ota_stage_ != OtaStage::Idle) return;

    if (connected_ && !found) {
        qCWarning(rgbLightLog) << "USB device absent for three scans; closing port";
        closePort();
        connected_ = false;
        missing_scan_count_ = 0;
        port_name_.clear();
        clearCommandState();
        setConnectionStatus(QStringLiteral("Device disconnected"));
        emit connectionChanged();
        return;
    }
    if (!connected_ && auto_connect_ && found) openApplicationPort(*found);
    if (!connected_ && !found && auto_connect_)
        setConnectionStatus(QStringLiteral("Searching for device"));
}

bool RgbLightController::openApplicationPort(const QSerialPortInfo& info) {
    closePort();
    serial_.setPort(info);
    serial_.setBaudRate(QSerialPort::Baud115200);
    serial_.setDataBits(QSerialPort::Data8);
    serial_.setParity(QSerialPort::NoParity);
    serial_.setStopBits(QSerialPort::OneStop);
    serial_.setFlowControl(QSerialPort::NoFlowControl);
    if (!serial_.open(QIODevice::ReadWrite)) {
        setLastError(QStringLiteral("Could not open device: %1").arg(serial_.errorString()));
        setConnectionStatus(QStringLiteral("Connection failed"));
        return false;
    }

    parser_.reset();
    usb_description_=info.description();
    product_model_.clear();
    serial_number_.clear();
    hardware_version_.clear();
    firmware_version_.clear();
    protocol_version_.clear();
    emit deviceInfoChanged();
    connected_ = true;
    available_ = true;
    missing_scan_count_ = 0;
    for (int channel = 0; channel < 3; ++channel) {
        requested_channel_enabled_[channel].reset();
        requested_channel_level_[channel].reset();
    }
    requested_shutter_mode_.reset();
    requested_speed_mode_.reset();
    port_name_ = info.portName();
    setLastError({});
    setConnectionStatus(QStringLiteral("Connected"));
    emit connectionChanged();
    initial_sync_active_ = true;
    initial_sync_retries_remaining_ = 2;
    QTimer::singleShot(500, this, [this]() {
        if (connected_ && initial_sync_active_ && !otaRunning())
            enqueueDeviceRefresh();
    });
    return true;
}

bool RgbLightController::openBootloaderPort(const QSerialPortInfo& info) {
    closePort();
    serial_.setPort(info);
    serial_.setBaudRate(QSerialPort::Baud115200);
    serial_.setDataBits(QSerialPort::Data8);
    serial_.setParity(QSerialPort::NoParity);
    serial_.setStopBits(QSerialPort::OneStop);
    serial_.setFlowControl(QSerialPort::NoFlowControl);
    if (!serial_.open(QIODevice::ReadWrite)) return false;

    port_name_ = info.portName();
    ota_stage_ = OtaStage::WaitingInitialC;
    ota_status_ = QStringLiteral("Bootloader connected; waiting for transfer request");
    ota_timer_.start(15000);
    emit otaChanged();
    emit connectionChanged();
    return true;
}

void RgbLightController::closePort() {
    if (serial_.isOpen()) serial_.close();
    parser_.reset();
}

void RgbLightController::connectDevice() {
    auto_connect_ = true;
    setLastError({});
    scanPorts();
}

void RgbLightController::disconnectDevice() {
    if (otaRunning()) return;
    auto_connect_ = false;
    if (connected_ && !shooting_active_) {
        QByteArray payload;
        payload.append(static_cast<char>(0x03));
        for (int channel = 0; channel < 3; ++channel) {
            payload.append(static_cast<char>(0));
            payload.append(static_cast<char>(std::clamp(channel_level_[channel], 1, 100)));
        }
        serial_.write(rgb_light::EncodeFrame(kCommandType, next_sequence_++, payload));
        serial_.waitForBytesWritten(250);
    }
    closePort();
    connected_ = false;
    clearCommandState();
    setConnectionStatus(QStringLiteral("Disconnected by user"));
    emit connectionChanged();
}

void RgbLightController::refreshDevice() {
    if(airPending())return;
    initial_sync_active_ = false;
    initial_sync_retries_remaining_ = 0;
    enqueueDeviceRefresh();
}

void RgbLightController::enqueueDeviceRefresh() {
    if (!connected_ || otaRunning()) return;
    enqueueCommand(0x21);
    enqueueCommand(0x20);
    enqueueCommand(0x13);
}

void RgbLightController::setChannelEnabled(int channel, bool enabled) {
    if (channel < 0 || channel > 2) return;
    if (channel_enabled_[channel] == enabled &&
        !requested_channel_enabled_[channel].has_value()) return;
    QByteArray fields;
    fields.append(static_cast<char>(channel));
    fields.append(static_cast<char>(enabled ? 1 : 0));
    if (!sendRealtimeCommand(0x02, fields)) return;
    requested_channel_enabled_[channel] = enabled;
    channel_enabled_[channel] = enabled;
    emit stateChanged();
}

void RgbLightController::setChannelBrightness(int channel, int value) {
    if (channel < 0 || channel > 2 || value < 1 || value > 100) return;
    if (channel_level_[channel] == value &&
        !requested_channel_level_[channel].has_value()) return;
    QByteArray fields;
    fields.append(static_cast<char>(channel));
    fields.append(static_cast<char>(value));
    if (!sendRealtimeCommand(0x01, fields)) return;
    requested_channel_level_[channel] = value;
    channel_level_[channel] = value;
    emit stateChanged();
}

void RgbLightController::setAllChannels(bool red_on, int red_value,
                                        bool green_on, int green_value,
                                        bool blue_on, int blue_value) {
    const int values[3] = {red_value, green_value, blue_value};
    const bool enabled[3] = {red_on, green_on, blue_on};
    QByteArray fields;
    for (int channel = 0; channel < 3; ++channel) {
        if (values[channel] < 1 || values[channel] > 100) return;
        fields.append(static_cast<char>(enabled[channel] ? 1 : 0));
        fields.append(static_cast<char>(values[channel]));
    }
    if (!sendRealtimeCommand(0x03, fields)) return;
    for (int channel = 0; channel < 3; ++channel) {
        requested_channel_enabled_[channel] = enabled[channel];
        requested_channel_level_[channel] = values[channel];
        channel_enabled_[channel] = enabled[channel];
        channel_level_[channel] = values[channel];
    }
    emit stateChanged();
}

void RgbLightController::setShutterMode(int mode) {
    if(airPending())return;
    if (mode < 0 || mode > 1) return;
    if ((requested_shutter_mode_.has_value() &&
         mode == *requested_shutter_mode_) ||
        (!requested_shutter_mode_.has_value() && mode == shutter_mode_)) return;
    if (!connected_ || otaRunning()) {
        setLastError(QStringLiteral("Device is not connected"));
        return;
    }
    requested_shutter_mode_ = mode;
    shutter_mode_ = mode;
    emit stateChanged();
    enqueueCommand(0x10, QByteArray(1, static_cast<char>(mode)));
}

void RgbLightController::setSpeedMode(int mode) {
    if(airPending())return;
    if (mode < 0 || mode > 2) return;
    if ((requested_speed_mode_.has_value() && mode == *requested_speed_mode_) ||
        (!requested_speed_mode_.has_value() && mode == speed_mode_)) return;
    if (!connected_ || otaRunning()) {
        setLastError(QStringLiteral("Device is not connected"));
        return;
    }
    requested_speed_mode_ = mode;
    speed_mode_ = mode;
    emit stateChanged();
    enqueueCommand(0x11, QByteArray(1, static_cast<char>(mode)));
}

void RgbLightController::setFocusChannel(int channel) {
    if(airPending())return;
    if (channel < 0 || channel > 1) return;
    if (!connected_ || otaRunning()) {
        setLastError(QStringLiteral("Device is not connected"));
        return;
    }
    if (!focusChannelSupported()) {
        setLastError(QStringLiteral(
            "Focus light control requires device protocol 1.3 or newer"));
        return;
    }
    if (shooting_active_) {
        setLastError(QStringLiteral("Device is busy"));
        return;
    }
    if (shutter_mode_ == 1) {
        setLastError(QStringLiteral(
            "Focus light is fixed to mixed light in single-shot mode"));
        return;
    }
    if ((requested_focus_channel_.has_value() &&
         channel == *requested_focus_channel_) ||
        (!requested_focus_channel_.has_value() && channel == focus_channel_)) return;

    requested_focus_channel_ = channel;
    focus_channel_ = channel;
    emit stateChanged();
    enqueueCommand(kSetFocusChannelCommand,
                   QByteArray(1, static_cast<char>(channel)));
}

void RgbLightController::setCustomTiming(int focus_ms, int stable_ms,
                                         int shot_ms, int exposure_ms) {
    if (focus_ms < 1 || focus_ms > 10000 || stable_ms < 1 || stable_ms > 10000 ||
        shot_ms < 1 || shot_ms > 1000 || exposure_ms < 1 || exposure_ms > 60000) {
        setLastError(QStringLiteral("Custom timing is outside the allowed range"));
        return;
    }
    QByteArray fields;
    rgb_light::AppendLe32(&fields, static_cast<quint32>(focus_ms));
    rgb_light::AppendLe32(&fields, static_cast<quint32>(stable_ms));
    rgb_light::AppendLe32(&fields, static_cast<quint32>(shot_ms));
    rgb_light::AppendLe32(&fields, static_cast<quint32>(exposure_ms));
    enqueueCommand(0x12, fields);
}

void RgbLightController::setSimpleCustomTiming(int focus_ms,
                                                int channel_duration_ms) {
    const int fixed_part = static_cast<int>(stable_ms_ + shot_ms_);
    if (channel_duration_ms <= fixed_part ||
        channel_duration_ms - fixed_part > 60000) {
        setLastError(QStringLiteral(
            "Channel duration must be longer than the current stable and shutter time"));
        return;
    }
    setCustomTiming(focus_ms, static_cast<int>(stable_ms_),
                    static_cast<int>(shot_ms_), channel_duration_ms - fixed_part);
}

void RgbLightController::saveSoftwarePreset(const QString& name) {
    const QString normalized = name.trimmed();
    if (normalized.isEmpty()) {
        setLastError(QStringLiteral("Enter a name for the software preset"));
        return;
    }
    if (normalized.size() > 40) {
        setLastError(QStringLiteral("Software preset names can contain up to 40 characters"));
        return;
    }

    SoftwarePreset preset;
    preset.name = normalized;
    for (int channel = 0; channel < 3; ++channel) {
        preset.channel_enabled[channel] = channel_enabled_[channel];
        preset.channel_level[channel] = channel_level_[channel];
    }
    preset.speed_mode = speed_mode_;
    preset.focus_channel = focusChannel();
    preset.focus_ms = focus_ms_;
    preset.stable_ms = stable_ms_;
    preset.shot_ms = shot_ms_;
    preset.exposure_ms = exposure_ms_;

    const auto existing = std::find_if(
        software_presets_.begin(), software_presets_.end(),
        [&normalized](const SoftwarePreset& value) {
            return value.name.compare(normalized, Qt::CaseInsensitive) == 0;
        });
    if (existing != software_presets_.end()) {
        *existing = preset;
    } else {
        if (software_presets_.size() >= 32) {
            setLastError(QStringLiteral("A maximum of 32 software presets can be saved"));
            return;
        }
        software_presets_.push_back(std::move(preset));
    }
    persistSoftwarePresets();
    setLastError({});
    emit presetsChanged();
}

void RgbLightController::applySoftwarePreset(int index) {
    if (index < 0 || index >= static_cast<int>(software_presets_.size())) return;
    if (!connected_ || shooting_active_ || otaRunning() || airPending()) {
        setLastError(QStringLiteral("The device must be connected and idle to apply a preset"));
        return;
    }
    const SoftwarePreset& preset = software_presets_[index];
    setAllChannels(preset.channel_enabled[0], preset.channel_level[0],
                   preset.channel_enabled[1], preset.channel_level[1],
                   preset.channel_enabled[2], preset.channel_level[2]);
    setShutterMode(0);
    if (focusChannelSupported()) setFocusChannel(preset.focus_channel);
    setSpeedMode(preset.speed_mode);
    if (preset.speed_mode == 2) {
        setCustomTiming(static_cast<int>(preset.focus_ms),
                        static_cast<int>(preset.stable_ms),
                        static_cast<int>(preset.shot_ms),
                        static_cast<int>(preset.exposure_ms));
    }
}

void RgbLightController::deleteSoftwarePreset(int index) {
    if (index < 0 || index >= static_cast<int>(software_presets_.size())) return;
    software_presets_.erase(software_presets_.begin() + index);
    persistSoftwarePresets();
    emit presetsChanged();
}

void RgbLightController::loadSoftwarePresets() {
    const QByteArray encoded = QSettings().value(
        QStringLiteral("rgbLightAir/softwarePresets")).toByteArray();
    QJsonParseError error;
    const QJsonDocument document = QJsonDocument::fromJson(encoded, &error);
    if (error.error != QJsonParseError::NoError || !document.isArray()) return;

    software_presets_.clear();
    for (const QJsonValue& value : document.array()) {
        if (!value.isObject() || software_presets_.size() >= 32) continue;
        const QJsonObject object = value.toObject();
        SoftwarePreset preset;
        preset.name = object.value(QStringLiteral("name")).toString().trimmed();
        if (preset.name.isEmpty()) continue;
        const QJsonArray enabled = object.value(QStringLiteral("enabled")).toArray();
        const QJsonArray levels = object.value(QStringLiteral("levels")).toArray();
        if (enabled.size() != 3 || levels.size() != 3) continue;
        for (int channel = 0; channel < 3; ++channel) {
            preset.channel_enabled[channel] = enabled[channel].toBool();
            preset.channel_level[channel] = std::clamp(levels[channel].toInt(1), 1, 100);
        }
        preset.speed_mode = std::clamp(object.value(QStringLiteral("speed")).toInt(), 0, 2);
        preset.focus_channel = std::clamp(
            object.value(QStringLiteral("focusChannel")).toInt(0), 0, 1);
        preset.focus_ms = static_cast<quint32>(std::clamp(
            object.value(QStringLiteral("focusMs")).toInt(400), 1, 10000));
        preset.stable_ms = static_cast<quint32>(std::clamp(
            object.value(QStringLiteral("stableMs")).toInt(60), 1, 10000));
        preset.shot_ms = static_cast<quint32>(std::clamp(
            object.value(QStringLiteral("shotMs")).toInt(100), 1, 1000));
        preset.exposure_ms = static_cast<quint32>(std::clamp(
            object.value(QStringLiteral("exposureMs")).toInt(150), 1, 60000));
        software_presets_.push_back(std::move(preset));
    }
}

void RgbLightController::persistSoftwarePresets() const {
    QJsonArray presets;
    for (const SoftwarePreset& preset : software_presets_) {
        QJsonObject object;
        object.insert(QStringLiteral("name"), preset.name);
        QJsonArray enabled;
        QJsonArray levels;
        for (int channel = 0; channel < 3; ++channel) {
            enabled.append(preset.channel_enabled[channel]);
            levels.append(preset.channel_level[channel]);
        }
        object.insert(QStringLiteral("enabled"), enabled);
        object.insert(QStringLiteral("levels"), levels);
        object.insert(QStringLiteral("speed"), preset.speed_mode);
        object.insert(QStringLiteral("focusChannel"), preset.focus_channel);
        object.insert(QStringLiteral("focusMs"), static_cast<qint64>(preset.focus_ms));
        object.insert(QStringLiteral("stableMs"), static_cast<qint64>(preset.stable_ms));
        object.insert(QStringLiteral("shotMs"), static_cast<qint64>(preset.shot_ms));
        object.insert(QStringLiteral("exposureMs"), static_cast<qint64>(preset.exposure_ms));
        presets.append(object);
    }
    QSettings().setValue(QStringLiteral("rgbLightAir/softwarePresets"),
                         QJsonDocument(presets).toJson(QJsonDocument::Compact));
}

void RgbLightController::startShooting() {
    if (shutter_mode_ == 0 && !channel_enabled_[0] && !channel_enabled_[1] &&
        !channel_enabled_[2]) {
        setLastError(QStringLiteral("Enable at least one RGB channel before sequential shooting"));
        return;
    }
    enqueueCommand(0x22);
}

void RgbLightController::startThreeChannelShooting() {
    if (!channel_enabled_[0] && !channel_enabled_[1] && !channel_enabled_[2]) {
        setLastError(QStringLiteral(
            "Enable at least one RGB channel before three-shot capture"));
        return;
    }
    if (shutter_mode_ != 0)
        enqueueCommand(0x10, QByteArray(1, static_cast<char>(0)));
    enqueueCommand(0x22);
}

void RgbLightController::startSingleShooting() {
    if (shutter_mode_ != 1)
        enqueueCommand(0x10, QByteArray(1, static_cast<char>(1)));
    enqueueCommand(0x22);
}

void RgbLightController::setSerialNumber(const QString& serial_number) {
    static const QRegularExpression pattern(
        QStringLiteral("^LIGHT-AIR-[0-9]{4}-[0-9]{4}$"));
    const QString normalized = serial_number.trimmed().toUpper();
    if (!pattern.match(normalized).hasMatch()) {
        setLastError(QStringLiteral("Serial number must use LIGHT-AIR-YYMM-NNNN"));
        return;
    }
    enqueueCommand(0x23, normalized.toLatin1());
}

bool RgbLightController::sendRealtimeCommand(quint8 command,
                                             const QByteArray& fields) {
    if(airPending())return false;
    if (!connected_ || otaRunning()) {
        setLastError(QStringLiteral("Device is not connected"));
        return false;
    }

    QByteArray payload;
    payload.reserve(1 + fields.size());
    payload.append(static_cast<char>(command));
    payload.append(fields);
    if (payload.size() > rgb_light::kMaxPayloadSize) {
        setLastError(QStringLiteral("Command payload is too large"));
        return false;
    }

    const quint8 sequence = next_sequence_++;
    if (next_sequence_ == 0) next_sequence_ = 1;
    const QByteArray frame = rgb_light::EncodeFrame(kCommandType, sequence, payload);
    if (serial_.write(frame) != frame.size()) {
        setLastError(QStringLiteral("Could not write command to the device"));
        return false;
    }
    serial_.flush();
    qCInfo(rgbLightLog).noquote()
        << QStringLiteral("TX realtime cmd=0x%1 seq=%2")
               .arg(command, 2, 16, QLatin1Char('0'))
               .arg(sequence);
    return true;
}

void RgbLightController::enqueueCommand(quint8 command, const QByteArray& fields) {
    if(airPending())return;
    if (!connected_ || otaRunning()) {
        setLastError(QStringLiteral("Device is not connected"));
        return;
    }
    QByteArray payload;
    payload.reserve(1 + fields.size());
    payload.append(static_cast<char>(command));
    payload.append(fields);
    if (payload.size() > rgb_light::kMaxPayloadSize) {
        setLastError(QStringLiteral("Command payload is too large"));
        return;
    }
    const bool was_busy = commandBusy();
    command_queue_.enqueue({command, payload});
    if (!was_busy) emit commandBusyChanged();
    sendNextCommand();
}

void RgbLightController::sendNextCommand() {
    if (pending_command_ >= 0 || command_queue_.isEmpty() || !connected_ || otaRunning())
        return;
    const QueuedCommand command = command_queue_.dequeue();
    pending_command_ = command.command;
    pending_sequence_ = next_sequence_++;
    pending_payload_ = command.payload;
    if (next_sequence_ == 0) next_sequence_ = 1;
    const QByteArray frame = rgb_light::EncodeFrame(
        kCommandType, pending_sequence_, command.payload);
    if (command_port_->write(frame) != frame.size()) {
        setLastError(QStringLiteral("Could not write command to the device"));
        clearCommandState();
        return;
    }
    if (command_port_==&serial_) serial_.flush();
    if(pending_command_<0)return; // synchronous serial error
    command_elapsed_.restart();
    qCInfo(rgbLightLog).noquote()
        << QStringLiteral("TX cmd=0x%1 seq=%2 queued=%3")
               .arg(command.command, 2, 16, QLatin1Char('0'))
               .arg(pending_sequence_)
               .arg(command_queue_.size());
    command_timer_.start(1500);
}

void RgbLightController::readSerialData() {
    const QByteArray bytes = serial_.readAll();
    if (otaRunning()) {
        if (ota_stage_ != OtaStage::WaitingBootloader &&
            ota_stage_ != OtaStage::WaitingApplication) {
            processYmodemBytes(bytes);
        }
        return;
    }
    const QList<rgb_light::Frame> frames = parser_.append(bytes);
    for (const rgb_light::Frame& frame : frames) handleFrame(frame);
}

void RgbLightController::handleFrame(const rgb_light::Frame& frame) {
    if (frame.type == kResponseType) handleResponse(frame);
    else if (frame.type == kTelemetryType) handleTelemetry(frame.payload);
    else if (frame.type == kStatusEventType) {
        const auto& p=frame.payload;
        // Read state is an unsolicited 0x83/01; it may be received before
        // or after the correlated 0x20 ACK. A write's own event is not enough.
        if (airPending() && pending_command_==0x20 && frame.sequence==0 &&
            p.size()==10 && p[0]==char(1)) {
            std::array<int,3> levels{};
            const bool verifyingWrite=air_request_->expected.has_value();
            for (int c=0;c<3;++c) {
                const auto enabled=quint8(p[1+2*c]),value=quint8(p[2+2*c]);
                if(enabled>1 || value<1 || value>100)return;
                // Read the same stored brightness as Device Control, even when
                // a channel is temporarily off. A write must match actual output.
                levels[c]=verifyingWrite && !enabled ? 0 : value;
            }
            if(quint8(p[7])>1 || quint8(p[8])>2 || quint8(p[9])>1 ||
                (p[7]==char(1)&&p[9]!=char(0)))return;
            air_request_->observed=levels;
            for (int c=0;c<3;++c) {
                requested_channel_enabled_[c].reset();
                requested_channel_level_[c].reset();
            }
        }
        handleStatusEvent(frame.payload);
        checkAirReadback();
    }
}

void RgbLightController::handleResponse(const rgb_light::Frame& frame) {
    if (frame.payload.size() < 2 || pending_command_ < 0) return;
    const quint8 command = static_cast<quint8>(frame.payload[0]);
    const quint8 result = static_cast<quint8>(frame.payload[1]);
    // A delayed rejection still applies while verifying a timed-out write.
    if (air_request_ && command == 0x03 && air_request_->missingWriteAck == frame.sequence) {
        if (result != 0) {
            setLastError(ResultDescription(result));
            clearCommandState();
        }
        return;
    }
    if (frame.sequence != pending_sequence_ || command != pending_command_) return;
    if (airPending()) {
        if(result!=0){
            setLastError(ResultDescription(result));
            clearCommandState();
            return;
        }
        if(command==0x20){
            // Keep this command and its timeout active until BOTH replies.
            air_request_->readAck=true;
            checkAirReadback();
            return;
        }
    }

    const qint64 elapsed_ms = command_elapsed_.isValid()
        ? command_elapsed_.elapsed() : -1;
    const QByteArray completed_payload = pending_payload_;
    qCInfo(rgbLightLog).noquote()
        << QStringLiteral("RX cmd=0x%1 seq=%2 result=%3 elapsed_ms=%4")
               .arg(command, 2, 16, QLatin1Char('0'))
               .arg(frame.sequence)
               .arg(result)
               .arg(elapsed_ms);

    command_timer_.stop();
    pending_command_ = -1;
    pending_sequence_ = 0;
    pending_payload_.clear();
    command_elapsed_.invalidate();
    if (result != 0) {
        // A queued shutter depends on the preceding mode/focus command.
        // Never fire it after that prerequisite was rejected by the device.
        clearCommandState();
        shutter_mode_ = confirmed_shutter_mode_;
        speed_mode_ = confirmed_speed_mode_;
        focus_channel_ = confirmed_shutter_mode_ == 1 ? 0 : confirmed_focus_channel_;
        emit stateChanged();
        emit commandBusyChanged();
        setLastError(ResultDescription(result));
        return;
    } else {
        setLastError({});
        if (command == 0x13) parseTiming(frame.payload);
        else if (command == kReadFocusChannelCommand) parseFocusChannel(frame.payload);
        else if (command == 0x21) parseDeviceInfo(frame.payload);
        else if (command == 0x10 && completed_payload.size() >= 2) {
            confirmed_shutter_mode_ = static_cast<quint8>(completed_payload[1]);
            if (!requested_shutter_mode_.has_value() ||
                *requested_shutter_mode_ == confirmed_shutter_mode_) {
                shutter_mode_ = confirmed_shutter_mode_;
                requested_shutter_mode_.reset();
            }
            if (confirmed_shutter_mode_ == 1) {
                focus_channel_ = 0;
                confirmed_focus_channel_ = 0;
                requested_focus_channel_.reset();
            }
            emit stateChanged();
        } else if (command == 0x11 && completed_payload.size() >= 2) {
            confirmed_speed_mode_ = static_cast<quint8>(completed_payload[1]);
            if (!requested_speed_mode_.has_value() ||
                *requested_speed_mode_ == confirmed_speed_mode_) {
                speed_mode_ = confirmed_speed_mode_;
                requested_speed_mode_.reset();
            }
            emit stateChanged();
        } else if (command == kSetFocusChannelCommand &&
                   completed_payload.size() >= 2) {
            const int requested = static_cast<quint8>(completed_payload[1]);
            confirmed_focus_channel_ = confirmed_shutter_mode_ == 1 ? 0 : requested;
            // The response only carries a result code. It acknowledges the
            // in-flight value, not a newer focus choice waiting in the queue.
            if (!requested_focus_channel_.has_value() ||
                *requested_focus_channel_ == confirmed_focus_channel_) {
                focus_channel_ = confirmed_focus_channel_;
                requested_focus_channel_.reset();
            }
            emit stateChanged();
        } else if (command == 0x12) enqueueCommand(0x13);
        else if (command == 0x23) enqueueCommand(0x21);
    }
    emit commandBusyChanged();
    sendNextCommand();
    if (initial_sync_active_ && pending_command_ < 0 && command_queue_.isEmpty()) {
        initial_sync_active_ = false;
        initial_sync_retries_remaining_ = 0;
        emit airAvailabilityChanged();
    }
}

void RgbLightController::parseTiming(const QByteArray& payload) {
    quint32 focus = 0, stable = 0, shot = 0, exposure = 0;
    if (payload.size() < 18 || !rgb_light::ReadLe32(payload, 2, &focus) ||
        !rgb_light::ReadLe32(payload, 6, &stable) ||
        !rgb_light::ReadLe32(payload, 10, &shot) ||
        !rgb_light::ReadLe32(payload, 14, &exposure)) return;
    focus_ms_ = focus;
    stable_ms_ = stable;
    shot_ms_ = shot;
    exposure_ms_ = exposure;
    emit timingChanged();
}

void RgbLightController::parseDeviceInfo(const QByteArray& payload) {
    QList<QString> fields;
    qsizetype begin = 2;
    while (fields.size() < 5 && begin < payload.size()) {
        const qsizetype end = payload.indexOf('\0', begin);
        if (end < 0) return;
        fields.push_back(QString::fromLatin1(payload.constData() + begin, end - begin));
        begin = end + 1;
    }
    if (fields.size() != 5) return;
    product_model_ = fields[0];
    serial_number_ = fields[1];
    hardware_version_ = fields[2];
    firmware_version_ = fields[3];
    protocol_version_ = fields[4];
    emit deviceInfoChanged();
    if (focusChannelSupported()) enqueueCommand(kReadFocusChannelCommand);
    else {
        focus_channel_ = 0;
        confirmed_focus_channel_ = 0;
        requested_focus_channel_.reset();
        emit stateChanged();
    }
}

void RgbLightController::parseFocusChannel(const QByteArray& payload) {
    if (payload.size() < 3) return;
    int channel = static_cast<quint8>(payload[2]);
    if (channel < 0 || channel > 1) channel = 0;
    if (confirmed_shutter_mode_ == 1) channel = 0;
    confirmed_focus_channel_ = channel;
    if (!requested_focus_channel_.has_value() ||
        *requested_focus_channel_ == channel) {
        focus_channel_ = channel;
        requested_focus_channel_.reset();
    }
    emit stateChanged();
}

void RgbLightController::handleTelemetry(const QByteArray& payload) {
    quint16 temperature = 0, voltage = 0;
    if (payload.size() < 9 || !rgb_light::ReadLe16(payload, 0, &temperature) ||
        !rgb_light::ReadLe16(payload, 2, &voltage)) return;
    temperature_c_ = static_cast<qint16>(temperature) / 10.0;
    voltage_v_ = voltage / 100.0;
    const bool active = static_cast<quint8>(payload[8]) != 0;
    if (shooting_active_ != active) {
        shooting_active_ = active;
        if (!active) {
            shooting_phase_ = 0;
            shooting_channel_ = -1;
        }
        emit progressChanged();
    }
    emit telemetryChanged();
}

void RgbLightController::handleStatusEvent(const QByteArray& payload) {
    if (payload.isEmpty()) return;
    const quint8 event = static_cast<quint8>(payload[0]);
    if (event == 0x01 && payload.size() >= 9) {
        for (int channel = 0; channel < 3; ++channel) {
            const bool device_enabled =
                static_cast<quint8>(payload[1 + channel * 2]) != 0;
            const int device_level = std::clamp<int>(
                static_cast<quint8>(payload[2 + channel * 2]), 1, 100);

            if (requested_channel_enabled_[channel].has_value()) {
                if (device_enabled == *requested_channel_enabled_[channel])
                    requested_channel_enabled_[channel].reset();
            } else {
                channel_enabled_[channel] = device_enabled;
            }

            if (requested_channel_level_[channel].has_value()) {
                if (device_level == *requested_channel_level_[channel])
                    requested_channel_level_[channel].reset();
            } else {
                channel_level_[channel] = device_level;
            }
        }
        const int device_shutter_mode = static_cast<quint8>(payload[7]);
        const int device_speed_mode = static_cast<quint8>(payload[8]);
        if (requested_shutter_mode_.has_value()) {
            if (device_shutter_mode == *requested_shutter_mode_) {
                confirmed_shutter_mode_ = device_shutter_mode;
                shutter_mode_ = device_shutter_mode;
                requested_shutter_mode_.reset();
            }
        } else {
            confirmed_shutter_mode_ = device_shutter_mode;
            shutter_mode_ = device_shutter_mode;
        }
        if (requested_speed_mode_.has_value()) {
            if (device_speed_mode == *requested_speed_mode_) {
                confirmed_speed_mode_ = device_speed_mode;
                speed_mode_ = device_speed_mode;
                requested_speed_mode_.reset();
            }
        } else {
            confirmed_speed_mode_ = device_speed_mode;
            speed_mode_ = device_speed_mode;
        }
        if (device_shutter_mode == 1) {
            confirmed_focus_channel_ = 0;
            focus_channel_ = 0;
            requested_focus_channel_.reset();
        } else if (payload.size() >= 10) {
            int device_focus_channel = static_cast<quint8>(payload[9]);
            if (device_focus_channel > 1) device_focus_channel = 0;
            if (requested_focus_channel_.has_value()) {
                if (device_focus_channel == *requested_focus_channel_) {
                    confirmed_focus_channel_ = device_focus_channel;
                    focus_channel_ = device_focus_channel;
                    requested_focus_channel_.reset();
                }
            } else {
                confirmed_focus_channel_ = device_focus_channel;
                focus_channel_ = device_focus_channel;
            }
        } else if (!focusChannelSupported()) {
            confirmed_focus_channel_ = 0;
            focus_channel_ = 0;
            requested_focus_channel_.reset();
        }
        emit stateChanged();
        // Protocol 1.3: 0x10 succeeds via a state event; a separate 0x81 ACK
        // is optional. Only a matching in-flight mode is a confirmation.
        // 0x14 still requires its explicit response, even if a state arrives.
        if (pending_command_ == 0x10 && pending_payload_.size() == 2 &&
            device_shutter_mode == static_cast<quint8>(pending_payload_[1])) {
            rgb_light::Frame acknowledgement;
            acknowledgement.type = kResponseType;
            acknowledgement.sequence = pending_sequence_;
            acknowledgement.payload = QByteArray::fromHex("1000");
            handleResponse(acknowledgement);
        }
    } else if (event == 0x02 && payload.size() >= 6) {
        shooting_phase_ = static_cast<quint8>(payload[1]);
        shooting_channel_ = static_cast<quint8>(payload[2]);
        shooting_step_ = static_cast<quint8>(payload[3]);
        shooting_total_ = static_cast<quint8>(payload[4]);
        shooting_active_ = static_cast<quint8>(payload[5]) != 0;
        emit progressChanged();
    } else if (event == 0x03 && payload.size() >= 5) {
        // event, fault code, active flag and one little-endian 16-bit value.
        quint16 value = 0;
        rgb_light::ReadLe16(payload, 3, &value);
        const bool active = static_cast<quint8>(payload[2]) != 0;
        fault_message_ = active
            ? FaultDescription(static_cast<quint8>(payload[1]), value)
            : QString();
        emit faultChanged();
    }
}

void RgbLightController::handleCommandTimeout() {
    if (pending_command_ < 0) return;
    if(airPending()){
        if (retryAirRead()) return;
        setLastError(QStringLiteral("AIR confirmation timed out; read the device again"));
        clearCommandState();
        return;
    }
    const int timed_out_command = pending_command_;
    const quint8 timed_out_sequence = pending_sequence_;
    const qint64 elapsed_ms = command_elapsed_.isValid()
        ? command_elapsed_.elapsed() : -1;
    qCWarning(rgbLightLog).noquote()
        << QStringLiteral("TIMEOUT cmd=0x%1 seq=%2 elapsed_ms=%3; dependent queue cancelled")
               .arg(timed_out_command, 2, 16, QLatin1Char('0'))
               .arg(timed_out_sequence)
               .arg(elapsed_ms);
    pending_command_ = -1;
    pending_sequence_ = 0;
    pending_payload_.clear();
    command_elapsed_.invalidate();
    command_queue_.clear();
    if (initial_sync_active_ && initial_sync_retries_remaining_ > 0) {
        --initial_sync_retries_remaining_;
        qCInfo(rgbLightLog).noquote()
            << QStringLiteral("Initial device sync timed out; retrying silently (%1 remaining)")
                   .arg(initial_sync_retries_remaining_);
        emit commandBusyChanged();
        QTimer::singleShot(500, this, [this]() {
            if (connected_ && initial_sync_active_ && !otaRunning())
                enqueueDeviceRefresh();
        });
        return;
    }
    initial_sync_active_ = false;
    initial_sync_retries_remaining_ = 0;
    const bool restore_modes = requested_shutter_mode_.has_value() ||
                               requested_speed_mode_.has_value() ||
                               requested_focus_channel_.has_value();
    requested_shutter_mode_.reset();
    requested_speed_mode_.reset();
    requested_focus_channel_.reset();
    shutter_mode_ = confirmed_shutter_mode_;
    speed_mode_ = confirmed_speed_mode_;
    focus_channel_ = confirmed_focus_channel_;
    setLastError(QStringLiteral("Device response timed out; command was not repeated"));
    if (restore_modes) emit stateChanged();
    emit commandBusyChanged();
    if (timed_out_command != 0x20) enqueueCommand(0x20);
}

void RgbLightController::clearCommandState(bool airConfirmed) {
    const bool was_busy = commandBusy();
    const auto finished=air_request_;
    air_request_.reset();
    command_timer_.stop();
    pending_command_ = -1;
    pending_sequence_ = 0;
    pending_payload_.clear();
    command_elapsed_.invalidate();
    command_queue_.clear();
    initial_sync_active_ = false;
    initial_sync_retries_remaining_ = 0;
    requested_shutter_mode_.reset();
    requested_speed_mode_.reset();
    requested_focus_channel_.reset();
    for (int channel = 0; channel < 3; ++channel) {
        requested_channel_enabled_[channel].reset();
        requested_channel_level_[channel].reset();
    }
    if (was_busy) emit commandBusyChanged();
    if(finished){
        if(!connected_)setLastError(QStringLiteral("Device disconnected"));
        auto levels=airConfirmed && finished->observed?*finished->observed:std::array<int,3>{-1,-1,-1};
        emit airLevelsFinished(airConfirmed,levels[0],levels[1],levels[2]);
    }
}

void RgbLightController::handleSerialError(QSerialPort::SerialPortError error) {
    if (error == QSerialPort::NoError) return;
    if (airPending() && (error==QSerialPort::ReadError || error==QSerialPort::WriteError ||
                         error==QSerialPort::NotOpenError)) {
        setLastError(serial_.errorString());
        clearCommandState();
        return;
    }
    if(error==QSerialPort::NotOpenError)return;
    if (otaRunning()) {
        if (ota_stage_ == OtaStage::WaitingBootloader ||
            ota_stage_ == OtaStage::WaitingApplication) return;
        failOta(QStringLiteral("Firmware transfer lost the USB connection"), false);
        return;
    }
    if (error != QSerialPort::ResourceError && error != QSerialPort::DeviceNotFoundError)
        return;
    qCWarning(rgbLightLog).noquote()
        << QStringLiteral("Serial disconnect error=%1 message=%2")
               .arg(static_cast<int>(error))
               .arg(serial_.errorString());
    setLastError(serial_.errorString());
    closePort();
    connected_ = false;
    missing_scan_count_ = 0;
    clearCommandState();
    setConnectionStatus(QStringLiteral("Device disconnected"));
    emit connectionChanged();
}

void RgbLightController::setConnectionStatus(const QString& value) {
    if (connection_status_ == value) return;
    connection_status_ = value;
    emit connectionChanged();
}

void RgbLightController::setLastError(const QString& value) {
    if (last_error_ == value) return;
    last_error_ = value;
    emit errorChanged();
}

void RgbLightController::startFirmwareUpdate(const QUrl& firmware_url) {
    if (!connected_ || otaRunning() || shooting_active_ || commandBusy()) {
        setLastError(QStringLiteral("The device must be connected and idle before updating"));
        return;
    }
    const QString path = firmware_url.toLocalFile();
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        setLastError(QStringLiteral("Could not open firmware file"));
        return;
    }
    firmware_data_ = file.readAll();
    if (firmware_data_.isEmpty() || firmware_data_.size() > 491520) {
        firmware_data_.clear();
        setLastError(QStringLiteral("Firmware must be a 1 to 491520 byte .bin file"));
        return;
    }

    firmware_name_ = QFileInfo(path).fileName();
    if (!firmware_name_.endsWith(QStringLiteral(".bin"), Qt::CaseInsensitive)) {
        firmware_data_.clear();
        setLastError(QStringLiteral("Select a .bin firmware image"));
        return;
    }
    clearCommandState();
    ota_progress_ = 0;
    ota_status_ = QStringLiteral("Requesting bootloader");
    firmware_offset_ = 0;
    ymodem_block_ = 1;
    ymodem_retries_ = 0;
    consecutive_can_ = 0;
    ota_stage_ = OtaStage::WaitingBootloader;
    emit otaChanged();

    QByteArray payload(1, static_cast<char>(0x30));
    const quint8 sequence = next_sequence_++;
    if (next_sequence_ == 0) next_sequence_ = 1;
    serial_.write(rgb_light::EncodeFrame(kCommandType, sequence, payload));
    serial_.flush();
    scan_timer_.stop();
    QTimer::singleShot(350, this, &RgbLightController::beginBootloaderWait);
}

void RgbLightController::beginBootloaderWait() {
    if (ota_stage_ != OtaStage::WaitingBootloader) return;
    closePort();
    connected_ = false;
    port_name_.clear();
    setConnectionStatus(QStringLiteral("Waiting for bootloader"));
    ota_status_ = QStringLiteral("Waiting for bootloader USB connection");
    scan_timer_.setInterval(250);
    ota_timer_.start(20000);
    // Give the application CDC endpoint time to disappear before accepting a
    // matching VID/PID as the bootloader. Both firmware stages use the same
    // USB identity, so reopening immediately can race the reset.
    QTimer::singleShot(1000, this, [this]() {
        if (ota_stage_ == OtaStage::WaitingBootloader) {
            scan_timer_.start();
            scanPorts();
        }
    });
    emit connectionChanged();
    emit otaChanged();
}

QByteArray RgbLightController::ymodemPacket(quint8 marker, quint8 block,
                                            const QByteArray& data) const {
    QByteArray packet;
    packet.reserve(3 + data.size() + 2);
    packet.append(static_cast<char>(marker));
    packet.append(static_cast<char>(block));
    packet.append(static_cast<char>(0xffu - block));
    packet.append(data);
    const quint16 crc = rgb_light::Crc16Xmodem(data);
    packet.append(static_cast<char>((crc >> 8) & 0xffu));
    packet.append(static_cast<char>(crc & 0xffu));
    return packet;
}

void RgbLightController::sendYmodemHeader(bool empty_header) {
    QByteArray data(128, '\0');
    if (!empty_header) {
        const QByteArray name = QByteArrayLiteral("app.bin");
        const QByteArray size = QByteArray::number(firmware_data_.size());
        const qsizetype required = name.size() + 1 + size.size() + 1;
        if (required > data.size()) {
            failOta(QStringLiteral("Firmware header is too large"));
            return;
        }
        std::copy(name.cbegin(), name.cend(), data.begin());
        std::copy(size.cbegin(), size.cend(), data.begin() + name.size() + 1);
    }
    last_ymodem_packet_ = ymodemPacket(kSoh, 0, data);
    ymodem_retries_ = 0;
    serial_.write(last_ymodem_packet_);
    ota_stage_ = empty_header ? OtaStage::WaitingFinalAck : OtaStage::WaitingHeaderAck;
    ota_status_ = empty_header ? QStringLiteral("Finishing firmware transfer")
                               : QStringLiteral("Sending firmware information");
    ota_timer_.start(10000);
    emit otaChanged();
}

void RgbLightController::sendNextYmodemBlock() {
    if (firmware_offset_ >= firmware_data_.size()) {
        sendYmodemEot(OtaStage::WaitingEotNak);
        return;
    }
    last_data_size_ = std::min<qsizetype>(1024, firmware_data_.size() - firmware_offset_);
    QByteArray data = firmware_data_.sliced(firmware_offset_, last_data_size_);
    data.append(QByteArray(1024 - data.size(), static_cast<char>(0x1a)));
    last_ymodem_packet_ = ymodemPacket(kStx, ymodem_block_, data);
    ymodem_retries_ = 0;
    serial_.write(last_ymodem_packet_);
    ota_stage_ = OtaStage::WaitingDataAck;
    ota_status_ = QStringLiteral("Transferring firmware");
    ota_timer_.start(10000);
    emit otaChanged();
}

void RgbLightController::sendYmodemEot(OtaStage next_stage) {
    last_ymodem_packet_ = QByteArray(1, static_cast<char>(kEot));
    ymodem_retries_ = 0;
    serial_.write(last_ymodem_packet_);
    ota_stage_ = next_stage;
    ota_status_ = QStringLiteral("Finalizing firmware data");
    ota_timer_.start(10000);
    emit otaChanged();
}

void RgbLightController::processYmodemBytes(const QByteArray& bytes) {
    for (const char raw : bytes) {
        const quint8 byte = static_cast<quint8>(raw);
        if (byte == kCan) {
            if (++consecutive_can_ >= 2) {
                failOta(QStringLiteral("Bootloader canceled the firmware transfer"), false);
                return;
            }
            continue;
        }
        consecutive_can_ = 0;

        if (byte == kCrcRequest) {
            if (ota_stage_ == OtaStage::WaitingInitialC) {
                ota_timer_.stop();
                sendYmodemHeader(false);
            } else if (ota_stage_ == OtaStage::WaitingHeaderC) {
                ota_timer_.stop();
                sendNextYmodemBlock();
            }
            continue;
        }
        if (byte == kNak) {
            if (ota_stage_ == OtaStage::WaitingEotNak) {
                ota_timer_.stop();
                sendYmodemEot(OtaStage::WaitingEotAck);
            } else {
                resendYmodemPacket();
            }
            continue;
        }
        if (byte != kAck) continue;

        ota_timer_.stop();
        switch (ota_stage_) {
            case OtaStage::WaitingHeaderAck:
                ota_stage_ = OtaStage::WaitingHeaderC;
                ota_timer_.start(10000);
                break;
            case OtaStage::WaitingDataAck:
                firmware_offset_ += last_data_size_;
                ota_progress_ = static_cast<int>(
                    (firmware_offset_ * 100) / std::max<qsizetype>(1, firmware_data_.size()));
                ++ymodem_block_;
                sendNextYmodemBlock();
                break;
            case OtaStage::WaitingEotAck:
                sendYmodemHeader(true);
                break;
            case OtaStage::WaitingFinalAck:
                completeOtaTransfer();
                break;
            default:
                break;
        }
        emit otaChanged();
    }
}

void RgbLightController::resendYmodemPacket() {
    if (last_ymodem_packet_.isEmpty() || ++ymodem_retries_ > 5) {
        failOta(QStringLiteral("Firmware transfer failed after repeated retries"));
        return;
    }
    serial_.write(last_ymodem_packet_);
    ota_timer_.start(10000);
}

void RgbLightController::handleOtaTimeout() {
    switch (ota_stage_) {
        case OtaStage::WaitingHeaderAck:
        case OtaStage::WaitingDataAck:
        case OtaStage::WaitingEotNak:
        case OtaStage::WaitingEotAck:
        case OtaStage::WaitingFinalAck:
            resendYmodemPacket();
            break;
        case OtaStage::WaitingApplication:
            failOta(QStringLiteral("Firmware sent, but the application did not reconnect"), false);
            break;
        default:
            failOta(QStringLiteral("Firmware update timed out"), false);
            break;
    }
}

void RgbLightController::completeOtaTransfer() {
    ota_timer_.stop();
    closePort();
    ota_stage_ = OtaStage::WaitingApplication;
    ota_progress_ = 100;
    ota_status_ = QStringLiteral("Firmware sent; waiting for device restart");
    scan_timer_.stop();
    ota_timer_.start(20000);
    QTimer::singleShot(1500, this, [this]() {
        if (ota_stage_ == OtaStage::WaitingApplication) {
            scan_timer_.setInterval(250);
            scan_timer_.start();
            scanPorts();
        }
    });
    emit otaChanged();
}

void RgbLightController::cancelFirmwareUpdate() {
    if (otaRunning()) failOta(QStringLiteral("Firmware update canceled"));
}

void RgbLightController::failOta(const QString& reason, bool send_cancel) {
    if (send_cancel && serial_.isOpen()) {
        serial_.write(QByteArray(2, static_cast<char>(kCan)));
        serial_.waitForBytesWritten(250);
    }
    ota_timer_.stop();
    closePort();
    ota_stage_ = OtaStage::Idle;
    firmware_data_.clear();
    last_ymodem_packet_.clear();
    ota_progress_ = 0;
    ota_status_ = reason;
    connected_ = false;
    auto_connect_ = true;
    setLastError(reason);
    setConnectionStatus(QStringLiteral("Searching for device"));
    scan_timer_.setInterval(1000);
    scan_timer_.start();
    emit otaChanged();
    emit connectionChanged();
}

void RgbLightController::resetOtaState() {
    ota_timer_.stop();
    ota_stage_ = OtaStage::Idle;
    firmware_data_.clear();
    last_ymodem_packet_.clear();
}

void RgbLightController::shutdown() {
    scan_timer_.stop();
    command_timer_.stop();
    ota_timer_.stop();
    auto_connect_ = false;
    closePort();
    connected_ = false;
    clearCommandState();
}

}  // namespace softloaf::trichrome::desktop
