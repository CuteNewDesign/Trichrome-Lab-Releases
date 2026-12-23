#include <cassert>
#include <stdexcept>

#include <QBuffer>
#include <QCoreApplication>
#include <QSettings>
#include <QTemporaryDir>

#include "rgb_light_controller.hpp"

namespace softloaf::trichrome::desktop {
struct RgbLightControllerTestAccess {
    static void Require(bool condition, const char* message) {
        if (!condition) throw std::runtime_error(message);
    }
    static void Prepare(RgbLightController& c) {
        c.scan_timer_.stop();
        c.connected_ = false; // Tests never open a physical USB device.
        c.clearCommandState();
        c.protocol_version_ = QStringLiteral("1.3");
        c.shutter_mode_ = c.confirmed_shutter_mode_ = 0;
        c.speed_mode_ = c.confirmed_speed_mode_ = 0;
        c.focus_channel_ = c.confirmed_focus_channel_ = 0;
        c.shooting_active_ = false;
        c.setLastError({});
    }
    static void Pending(RgbLightController& c, const char* payload, quint8 seq = 42) {
        c.pending_payload_ = QByteArray::fromHex(payload);
        c.pending_command_ = static_cast<quint8>(c.pending_payload_[0]);
        c.pending_sequence_ = seq;
        c.command_timer_.start(1500);
    }
    static void Deliver(RgbLightController& c, quint8 type, const char* payload, quint8 seq = 42) {
        c.handleFrame({type, seq, QByteArray::fromHex(payload)});
    }
    static void Air(RgbLightController& c) {
        Prepare(c);
        QBuffer wire;
        Require(wire.open(QIODevice::ReadWrite),"open in-memory USB transport");
        c.command_port_=&wire;
        c.product_model_="CUTENEW_RGB_AIR";
        Require(!c.airReady() && !c.readAirLevels(),"AIR accepted disconnected request");
        c.connected_=true;
        c.product_model_="RGB PRO";
        Require(!c.airReady()&&!c.applyAirLevels(20,40,60),"PRO treated as AIR");
        c.product_model_="RGBWRI";
        Require(!c.airReady(),"unknown generic controller treated as AIR");
        c.usb_description_="CUTENEW_RGB_AIR";
        Require(c.airReady(),"AIR USB identity not recognized");
        c.usb_description_.clear();
        c.serial_number_="LIGHT-AIR-2612-0001";
        Require(c.airReady(),"AIR serial identity not recognized");
        c.serial_number_.clear();
        c.product_model_="CUTENEW_RGB_AIR";
        for (const auto* version : {"1.3", "1.4", "v1.4.0"}) {
            c.protocol_version_=QString::fromLatin1(version);
            Require(c.airReady(),"supported AIR protocol rejected");
        }
        for (const auto* version : {"", "1.2", "1.5", "2.0", "1.40", "1.4x", "v1.4.0.1"}) {
            c.protocol_version_=QString::fromLatin1(version);
            Require(!c.airReady()&&!c.readAirLevels()&&!c.applyAirLevels(1,2,3)&&wire.data().isEmpty(),
                    "unsupported AIR protocol accepted");
        }
        c.protocol_version_="1.3";
        c.shooting_active_=true;
        Require(!c.readAirLevels(),"AIR request while shooting");
        c.shooting_active_=false;
        Require(!c.applyAirLevels(0,-1,100)&&!c.applyAirLevels(101,2,3)&&wire.data().isEmpty(),
                "invalid levels reached the wire");
        int count=0;
        bool ok=false;
        std::array<int,3> levels{};
        auto connection=QObject::connect(&c,&RgbLightController::airLevelsFinished,
            [&](bool good,int red,int green,int blue){++count;ok=good;levels={red,green,blue};});
        c.channel_level_[1]=64;
        c.channel_level_[0]=12;
        const auto duration=c.channelDurationMs();
        Require(c.applyAirLevels(50,0,100)&&c.airPending()&&!c.airReady(),"AIR request not pending");
        auto writeSeq=c.pending_sequence_;
        Require(c.pending_payload_==QByteArray::fromHex("03013200400164")&&c.redLevel()==12,
                "write did not preserve disabled level or overwrote confirmed cache");
        Require(!c.readAirLevels(),"interleaved read accepted");
        c.setShutterMode(1);c.startShooting();c.setChannelBrightness(0,7);
        Require(c.shutterMode()==0&&c.command_queue_.size()==1,"AIR transaction not exclusive");
        Deliver(c,0x83,"01013200400164000000",0);
        Deliver(c,0x81,"0300",writeSeq+1);
        Require(count==0&&c.pending_command_==0x03,"event or stale ACK bypassed write ACK");
        Deliver(c,0x81,"0300",writeSeq);
        const auto readSeq=c.pending_sequence_;
        Require(c.pending_payload_==QByteArray::fromHex("20")&&readSeq!=writeSeq,"missing AIR readback");
        Deliver(c,0x81,"2000",readSeq);
        Deliver(c,0x83,"01013200",0);
        Deliver(c,0x83,"01013200400164000000",readSeq);
        Deliver(c,0x83,"01013200400165000000",0);
        Require(!count&&c.airPending(),"partial or invalid event confirmed RGB");
        Deliver(c,0x83,"01013200400164000000",0);
        Require(count==1&&ok&&levels==std::array<int,3>{50,0,100}&&c.airReady(),
                "correct readback failed");
        rgb_light::FrameParser parser;
        auto sent=parser.append(wire.data());
        Require(sent.size()==2&&sent[0].payload==QByteArray::fromHex("03013200400164")&&
                sent[1].payload==QByteArray::fromHex("20")&&c.channelDurationMs()==duration,
                "unexpected command or timing change");
        c.requested_channel_level_[0]=80; // Old unconfirmed slider intent, not real state.
        Require(c.readAirLevels(),"read-only request rejected");
        Deliver(c,0x83,"01010c01220037000000",0);
        Require(count==1&&c.airPending(),"unsolicited event substituted for ACK");
        Deliver(c,0x81,"2000",c.pending_sequence_);
        Require(count==2&&ok&&levels==std::array<int,3>{12,34,55}&&
                c.redLevel()==12&&c.greenLevel()==34&&c.blueLevel()==55&&
                c.redEnabled()&&c.greenEnabled()&&!c.blueEnabled(),
                "AIR read lost stored brightness or channel state");
        Require(c.applyAirLevels(1,2,3),"cannot test mismatch");
        Deliver(c,0x81,"0300",c.pending_sequence_);
        Deliver(c,0x81,"2000",c.pending_sequence_);
        Deliver(c,0x83,"01010101020104000000",0);
        Require(count==2&&c.pending_command_==0x20,"first mismatch did not trigger a fresh read");
        Deliver(c,0x81,"2000",c.pending_sequence_);
        Deliver(c,0x83,"01010101020104000000",0);
        Require(count==3&&!ok&&levels[0]==-1&&!c.airPending(),"mismatched readback accepted");
        Require(c.applyAirLevels(10,20,30),"cannot test rejection");
        Deliver(c,0x81,"0304",c.pending_sequence_);
        Require(count==4&&!ok&&!c.commandBusy(),"write rejection left readback queued");
        Require(c.readAirLevels(),"cannot test timeout");
        const auto expiredRead=c.pending_sequence_;
        Deliver(c,0x81,"2000",expiredRead);
        c.handleCommandTimeout();
        Require(c.pending_command_==0x20&&c.pending_sequence_!=expiredRead,"read timeout did not retry");
        Deliver(c,0x81,"2000",expiredRead);
        Deliver(c,0x83,"01010101020103000000",0);
        Require(count==4&&c.airPending(),"stale read ACK confirmed a retry");
        c.handleCommandTimeout();
        Deliver(c,0x83,"01010101020103000000",0);
        Require(count==5&&!ok&&c.airReady(),"timeout or late status completed twice");
        Require(c.readAirLevels(),"cannot test disconnect");
        c.connected_=false;
        c.clearCommandState();
        Require(count==6&&!ok&&!c.airPending()&&!c.airReady(),"disconnect left AIR operation pending");

        // AIR 1.4 reports retained brightness even when all three lights are off.
        count=0;
        c.connected_=true;
        c.protocol_version_="1.4";
        c.product_model_="RGBWRI";
        Require(!c.airReady()&&!c.readAirLevels(),"protocol 1.4 alone identified an AIR");
        c.product_model_="CUTENEWRGB_AIR";
        constexpr auto allOff="0100290064000a000000";
        const auto offset=wire.size();
        Require(c.readAirLevels()&&c.airPending(),"AIR 1.4 read rejected");
        const auto seq=c.pending_sequence_;
        Deliver(c,0x81,"2000",seq);
        Require(count==0&&c.airPending(),"read ACK substituted for device state");
        Deliver(c,0x83,allOff,0);
        Require(count==1&&ok&&levels==std::array<int,3>{41,100,10}&&c.airReady()&&
                c.redLevel()==41&&c.greenLevel()==100&&c.blueLevel()==10&&
                !c.redEnabled()&&!c.greenEnabled()&&!c.blueEnabled(),
                "all-off AIR 1.4 did not return its three stored levels");
        Require(wire.data().mid(offset)==rgb_light::EncodeFrame(0x01,seq,QByteArray::fromHex("20")),
                "read-only AIR query sent more than a status request");

        // Writes still require the requested outputs, including their on/off flags.
        Require(c.applyAirLevels(41,100,10),"AIR 1.4 write rejected");
        Deliver(c,0x81,"0300",c.pending_sequence_);
        Deliver(c,0x81,"2000",c.pending_sequence_);
        Deliver(c,0x83,allOff,0);
        Deliver(c,0x81,"2000",c.pending_sequence_);
        Deliver(c,0x83,allOff,0);
        Require(count==2&&!ok&&c.airReady(),"stored brightness falsely confirmed enabled lights");
        Require(c.applyAirLevels(0,0,0),"AIR 1.4 all-off write rejected");
        Deliver(c,0x81,"0300",c.pending_sequence_);
        Deliver(c,0x81,"2000",c.pending_sequence_);
        Deliver(c,0x83,"0101290064000a000000",0);
        Deliver(c,0x81,"2000",c.pending_sequence_);
        Deliver(c,0x83,"0101290064000a000000",0);
        Require(count==3&&!ok&&c.airReady(),"enabled red channel falsely confirmed all-off");
        Require(c.applyAirLevels(0,0,0),"could not retry all-off write");
        Deliver(c,0x81,"0300",c.pending_sequence_);
        Deliver(c,0x83,allOff,0);
        Deliver(c,0x81,"2000",c.pending_sequence_);
        Require(count==4&&ok&&levels==std::array<int,3>{0,0,0}&&c.airReady(),
                "retained brightness prevented confirmation of disabled lights");

        constexpr auto mix="01012901640109000000";
        const auto lostAckOffset=wire.size();
        Require(c.applyAirLevels(41,100,9),"cannot test missing write ACK");
        c.handleCommandTimeout();
        Deliver(c,0x83,mix,0);
        Require(count==4&&c.pending_command_==0x20,"state alone confirmed a timed-out write");
        Deliver(c,0x81,"2000",c.pending_sequence_);
        sent=parser.append(wire.data().mid(lostAckOffset));
        Require(count==5&&ok&&levels==std::array<int,3>{41,100,9}&&c.airReady()&&
                sent.size()==2&&sent[0].payload.at(0)==char(3)&&sent[1].payload==QByteArray::fromHex("20"),
                "lost write ACK did not recover with just one status query");
        Require(c.applyAirLevels(41,100,9),"cannot test late rejection");
        const auto lateWrite=c.pending_sequence_;
        c.handleCommandTimeout();
        Deliver(c,0x83,mix,0);
        Deliver(c,0x81,"0304",lateWrite);
        Require(count==6&&!ok&&c.airReady(),"delayed write rejection ignored");

        const auto staleOffset=wire.size();
        Require(c.applyAirLevels(41,100,9),"cannot test stale state");
        Deliver(c,0x81,"0300",c.pending_sequence_);
        Deliver(c,0x83,allOff,0);
        Deliver(c,0x81,"2000",c.pending_sequence_);
        Require(count==6&&c.pending_command_==0x20,"stale state completed the write");
        Deliver(c,0x81,"2000",c.pending_sequence_);
        Deliver(c,0x83,mix,0);
        sent=parser.append(wire.data().mid(staleOffset));
        Require(count==7&&ok&&c.airReady()&&c.lastError().isEmpty()&&sent.size()==3&&
                sent[0].payload.at(0)==char(3)&&sent[1].payload==QByteArray::fromHex("20")&&
                sent[2].payload==QByteArray::fromHex("20"),"stale status retried a write or did not recover");

        Require(c.readAirLevels(),"cannot test read ACK loss");
        Deliver(c,0x83,allOff,0);
        c.handleCommandTimeout();
        Deliver(c,0x81,"2000",c.pending_sequence_);
        Require(count==7&&c.airPending(),"retry reused a previous status event");
        Deliver(c,0x83,mix,0);
        Require(count==8&&ok&&levels==std::array<int,3>{41,100,9}&&c.airReady(),"poll did not recover");
        Require(c.readAirLevels(),"cannot test device fault during recovery");
        c.handleCommandTimeout();
        Deliver(c,0x83,"0303010000",0);
        Require(count==9&&!ok&&!c.airReady()&&!c.airPending()&&!c.faultMessage().isEmpty(),
                "five-byte fault event failed to abort recovery");
        Deliver(c,0x83,"0303000000",0);
        Require(c.airReady()&&c.readAirLevels(),"cannot test shooting during a query");
        Deliver(c,0x83,"020100010301",0);
        Require(count==10&&!ok&&!c.airReady()&&!c.airPending(),"shooting did not cancel the query");
        Deliver(c,0x83,"020000000000",0);
        Require(c.airReady(),"idle AIR failed to recover after shooting");
        QObject::disconnect(connection);
        c.connected_=false;
        c.command_port_=&c.serial_;
    }
    static void Run(RgbLightController& c) {
        Prepare(c);
        Require(c.focusChannelSupported(), "protocol 1.3 focus control missing");
        c.protocol_version_ = QStringLiteral("1.2");
        Require(!c.focusChannelSupported(), "old firmware must not receive focus commands");
        c.protocol_version_ = QStringLiteral("1.3");

        c.focus_channel_ = c.confirmed_focus_channel_ = 1;
        Pending(c, "1001");
        c.command_queue_.enqueue({0x22, QByteArray::fromHex("22")});
        Deliver(c, 0x83, "01016401640164000001"); // Old three-shot state.
        Require(c.pending_command_ == 0x10, "unmatched mode event completed a command");
        Deliver(c, 0x83, "010164"); // Truncated state is not an ACK.
        Require(c.pending_command_ == 0x10, "short state completed a command");
        Deliver(c, 0x83, "01016401640164010000", 0); // Event sequence need not echo command.
        Require(c.pending_command_ == -1 && !c.command_timer_.isActive(),
                "mode state confirmation did not stop the ACK timeout");
        Require(c.shutterMode() == 1 && c.focusChannel() == 0,
                "single-shot did not force mixed-light focus");
        Require(c.command_queue_.size() == 1, "confirmed switch lost the queued shutter");
        c.handleCommandTimeout();
        Require(c.lastError().isEmpty(), "confirmed switch later reported a timeout");
        c.command_queue_.clear();
        Pending(c, "22", 43);
        Deliver(c, 0x81, "1000", 42); // Optional late ACK must not finish the shot.
        Require(c.pending_command_ == 0x22, "late mode ACK affected a later command");

        c.clearCommandState();
        Pending(c, "1000");
        Deliver(c, 0x83, "01016401640164000000", 0);
        Require(c.shutterMode() == 0 && c.focusChannel() == 0,
                "returning to three-shot restored an obsolete green-focus choice");

        Prepare(c);
        Pending(c, "1401");
        c.requested_focus_channel_ = 1;
        c.focus_channel_ = 1;
        Deliver(c, 0x83, "01016401640164000001", 0);
        Require(c.pending_command_ == 0x14, "focus state incorrectly replaced explicit 0x14 ACK");
        Deliver(c, 0x81, "1400", 41);
        Require(c.pending_command_ == 0x14, "wrong-sequence focus ACK was accepted");
        Deliver(c, 0x81, "1400");
        Require(c.pending_command_ == -1 && c.focusChannel() == 1, "valid green-focus ACK failed");

        Prepare(c);
        Pending(c, "1401");
        c.requested_focus_channel_ = 0; // User already chose mixed again.
        c.focus_channel_ = 0;
        c.command_queue_.enqueue({0x14, QByteArray::fromHex("1400")});
        Deliver(c, 0x81, "1400");
        Require(c.focusChannel() == 0 && c.requested_focus_channel_ == 0 &&
                c.confirmed_focus_channel_ == 1, "older focus ACK overwrote newest user choice");
        c.command_queue_.clear();
        Pending(c, "1400", 43);
        Deliver(c, 0x81, "1400", 43);
        Require(!c.requested_focus_channel_ && c.focusChannel() == 0, "latest focus not confirmed");

        Pending(c, "15");
        c.requested_focus_channel_ = 0;
        Deliver(c, 0x81, "150001");
        Require(c.focusChannel() == 0 && c.requested_focus_channel_ == 0,
                "older focus read overwrote newest user choice");

        Prepare(c);
        Pending(c, "15");
        Deliver(c, 0x81, "150001");
        Require(c.focusChannel() == 1, "EEPROM green-focus read was not applied");
        Deliver(c, 0x83, "01016401640164010001", 0);
        Require(c.focusChannel() == 0, "single-shot accepted invalid green-focus state");
        Deliver(c, 0x83, "010164016401640000", 0); // Legacy nine-byte state.
        Require(c.shutterMode() == 0, "legacy status is no longer supported");

        Prepare(c);
        Pending(c, "1401");
        c.requested_focus_channel_ = 1;
        c.focus_channel_ = 1;
        c.command_queue_.enqueue({0x22, QByteArray::fromHex("22")});
        Deliver(c, 0x81, "1404");
        Require(!c.commandBusy() && c.focusChannel() == 0 &&
                c.lastError() == QStringLiteral("Device is busy"), "busy rejection did not cancel dependent shot");
        Pending(c, "1001");
        c.command_queue_.enqueue({0x22, QByteArray::fromHex("22")});
        Deliver(c, 0x81, "1003");
        Require(!c.commandBusy() && c.shutterMode() == 0, "rejected mode switch could still trigger shutter");
        Pending(c, "14");
        Deliver(c, 0x81, "1401");
        Require(c.lastError() == QStringLiteral("Unknown command or invalid command length"),
                "protocol 1.3 error code 01 has wrong meaning");

        Prepare(c);
        c.connected_ = true;
        c.shooting_active_ = true;
        c.setFocusChannel(1);
        Require(!c.commandBusy() && c.lastError() == QStringLiteral("Device is busy"),
                "focus modification was sent during capture");
        c.connected_ = false;
        c.shooting_active_ = false;
    }
};
} // namespace softloaf::trichrome::desktop

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    QCoreApplication::setOrganizationName(QStringLiteral("TrichromeLabTests"));
    QCoreApplication::setApplicationName(QStringLiteral("RgbLightController"));

    QTemporaryDir settings_root;
    assert(settings_root.isValid());
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope,
                       settings_root.path());
    QSettings().clear();

    softloaf::trichrome::desktop::RgbLightController controller;
    assert(controller.softwarePresets().isEmpty());
    assert(controller.focusChannel() == 0);
    assert(!controller.focusChannelSupported());

    controller.saveSoftwarePreset(QStringLiteral("Studio"));
    assert(controller.softwarePresets().size() == 1);
    assert(controller.softwarePresets()[0].toMap().value(QStringLiteral("name")) ==
           QStringLiteral("Studio"));
    assert(controller.softwarePresets()[0].toMap().value(
               QStringLiteral("focusChannel")).toInt() == 0);

    controller.saveSoftwarePreset(QStringLiteral("studio"));
    assert(controller.softwarePresets().size() == 1);
    controller.saveSoftwarePreset(QStringLiteral("Portrait"));
    assert(controller.softwarePresets().size() == 2);

    controller.deleteSoftwarePreset(0);
    assert(controller.softwarePresets().size() == 1);
    assert(controller.softwarePresets()[0].toMap().value(QStringLiteral("name")) ==
           QStringLiteral("Portrait"));

    controller.setSimpleCustomTiming(400, 100);
    assert(!controller.lastError().isEmpty());
    controller.setFocusChannel(1);
    assert(controller.lastError() == QStringLiteral("Device is not connected"));
    controller.startThreeChannelShooting();
    assert(controller.lastError() ==
           QStringLiteral("Enable at least one RGB channel before three-shot capture"));
    softloaf::trichrome::desktop::RgbLightControllerTestAccess::Run(controller);
    softloaf::trichrome::desktop::RgbLightControllerTestAccess::Air(controller);
    controller.shutdown();
    return 0;
}
