#pragma once

#include "../src/light_calibration.hpp"
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QImage>
#include <QPointer>
#include <QQuickItem>
#include <QQuickWindow>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTimer>
#include <QUrl>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <memory>
#include "light_fixture.hpp"
#include "../src/light_balance.hpp"
#include <QElapsedTimer>
#include <QEventLoop>
#include <QThread>

// Optional input: pass the exact *_1R.tiff path, never scan the user's folder.
inline void verifyMonoTiffSet(const QString& redPath={}) {
    using namespace softloaf::trichrome::desktop;
    using light_fixture::require;
    using light_fixture::monoTiff;
    QTemporaryDir tmp;
    require(tmp.isValid(),"TIFF session root");
    TrichromeImageProvider provider;
    LightCalibration m(&provider,tmp.path());
    m.change("mono",true);
    auto wait=[&]{
        QElapsedTimer elapsed;elapsed.start();
        while(m.busy()&&elapsed.elapsed()<30000){
            QCoreApplication::processEvents(QEventLoop::AllEvents,20);
            QThread::msleep(2);
        }
        require(!m.busy(),"TIFF measurement timeout");
    };
    auto load=[&](const QString& r,const QString& g,const QString& b){
        require(m.fileRole(r)=="R"&&m.fileRole(QUrl::fromLocalFile(g).toString())=="G"&&m.fileRole(b)=="B",
                "compact TIFF suffixes");
        m.assignSet({b,r,g});wait();
        require(m.paths()==QVariantMap{{"R",r},{"G",g},{"B",b}}&&m.readings().size()==3&&m.revision()>0,
                "read shuffled TIFF set: "+m.message().toStdString());
        for(const auto& item:m.readings()){
            auto data=item.toMap();
            auto meta=data.value("capture").toMap();
            require(data["format"]=="mono_tiff"&&data["planes"].toList().size()==1&&
                    data["hash"].toString().size()==64&&!meta.value("available").toBool()&&
                    !meta.contains("iso")&&!meta.contains("exposure_seconds"),"TIFF metering without invented EXIF");
        }
    };
    const auto r=monoTiff(tmp,"set_1R",32000),g=monoTiff(tmp,"set_2G",32001),b=monoTiff(tmp,"set_3B",32002);
    m.assignSet({r,g,monoTiff(tmp,"other_3B",32003)});
    require(m.paths().isEmpty()&&!m.message().isEmpty(),"mixed TIFF sets rejected");
    m.assign("R",r);wait();
    m.assign("G",monoTiff(tmp,"small_2G",32004,16,1,300));wait();
    require(m.paths().size()==1&&!m.message().isEmpty(),"TIFF geometry mismatch rejected");
    m.assign("G",monoTiff(tmp,"depth_2G",128,8));wait();
    require(m.paths().size()==1&&!m.message().isEmpty(),"TIFF depth mismatch rejected");
    m.assign("G",light_fixture::fixture(tmp,"raw_2G",{8000,0,0,0},true));wait();
    require(m.paths().size()==1&&!m.message().isEmpty(),"mixed RAW and TIFF rejected");
    m.reset();
    load(r,g,b);
    require(m.finishLights("scanner",true)&&m.balance(0).isEmpty(),"save scanner levels, not a RAW profile");
    const auto original=m.lampPreset("scanner");
    require(original["model"]==m.config()["model"]&&original["knobs"]==m.config()["knobs"],"auto-save scanner lamps");
    m.reset();
    m.updateLampLevels({45,60,70});
    load(r,g,b);
    require(m.finishLights("scanner",true)&&m.lampPreset("scanner")==original&&
        m.lampPreset("scanner (2)")["knobs"].toList()==QVariantList{45,60,70},"keep conflicting presets");
    m.reset();
    m.change("ref","base");
    m.assign("B",b);wait();
    m.assign("R",monoTiff(tmp,"film_1R",16000));wait();
    require(m.shown()!="RGB","incomplete film set");
    m.assign("G",g);wait();
    const auto rgb=provider.requestImage("preview",nullptr,{});
    require(m.shown()=="RGB"&&!rgb.isNull()&&rgb.pixelColor(0,0).red()<rgb.pixelColor(0,0).green(),"RGB preview before analysis");
    m.assign("G",{});
    require(m.shown()!="RGB","drop stale composite");
    m.change("ref","panel");
    m.resetLampLevels();
    m.reset();
    load(r,g,b);m.measure(true);wait();
    auto values=m.advice().value("extracted").toList();
    require(m.phase()=="measured"&&m.shown()=="RGB"&&values.size()==3&&
            std::abs(values[0].toDouble()-32000./65535.)<1e-9,"TIFF set analysis: "+m.message().toStdString());
    m.startCheck();
    load(monoTiff(tmp,"next_1R",32005),monoTiff(tmp,"next_2G",32006),monoTiff(tmp,"next_3B",32007));
    m.measure(true);wait();
    require(m.phase()=="verified","TIFF repeat: "+m.message().toStdString());
    m.archive("checked");
    require(m.phase()=="saved"&&m.balance(0).isEmpty(),"unknown TIFF camera cannot qualify as a RAW profile");
    if(!redPath.isEmpty()){
        m.reset();
        require(redPath.endsWith("_1R.tiff"),"expected an exact *_1R.tiff path");
        const auto prefix=redPath.left(redPath.size()-7);
        load(redPath,prefix+"2G.tiff",prefix+"3B.tiff");
        const auto red=m.readings().value("R").toMap();
        std::fprintf(stderr,"TIFF set: %d x %d, %d bit, three mono planes. Guide: %s\n",
            red["rawWidth"].toInt(),red["rawHeight"].toInt(),red["rawBits"].toInt(),
            m.exposureGuide("G")["detail"].toString().toUtf8().constData());
        m.measure(true);wait();
        require(m.message().isEmpty()&&m.shown()=="RGB"&&m.advice().contains("ok"),
                "TIFF set composite: "+m.message().toStdString());
    }
}

// Synthetic-only regression. The second triplet uses different linear sensor
// samples, not renamed or edited real photographs. Its calibration lives in a
// temporary application-data root and cannot enter the user's recipe list.
inline void verifySimulatedLightBalance() {
    using namespace softloaf::trichrome::desktop;
    using light_fixture::require;
    using light_fixture::raw;
    QTemporaryDir dir;
    require(dir.isValid(),"temporary session");
    {
        TrichromeImageProvider images;
        LightCalibration m(&images,dir.path());
        const QVariantList proMix{50,100,50},airMix{50,100,10},filmBase{50,50,100},other{50,50,50};
        auto levels=[&m]{return m.config()["knobs"].toList();};
        require(levels()==proMix,"PRO quick defaults");
        m.change("mode","fine");
        require(levels()==proMix,"PRO fine defaults");
        m.change("model","AIR");
        require(levels()==airMix,"AIR fine defaults");
        m.change("mode","delivery");
        require(levels()==other,"delivery should not inherit MIX defaults");
        m.change("mode","quick");
        require(levels()==airMix,"AIR quick defaults");
        m.change("mono",true);
        require(m.config()["mode"]=="tri"&&levels()==airMix,"mono AIR three-shot panel defaults");
        m.change("mode","quick");
        require(!m.config()["mono"].toBool()&&levels()==airMix,"leave mono for MIX");
        m.change("mode","tri");
        require(levels()==airMix,"color AIR three-shot panel defaults");
        m.change("ref","base");
        require(levels()==filmBase,"AIR three-shot film-base defaults");
        m.change("model","PRO");
        require(levels()==filmBase,"PRO three-shot film-base defaults");
        m.change("ref","panel");
        require(levels()==proMix,"PRO three-shot panel defaults");
        m.change("mode","quick");
        require(levels()==proMix,"PRO quick after three-shot");
        m.change("ref","base");
        require(levels()==filmBase,"PRO base MIX defaults");
        m.change("model","AIR");
        require(levels()==filmBase,"AIR base MIX defaults");
        m.change("ref","panel");
        require(levels()==airMix,"AIR panel MIX defaults");
        m.change("model","PRO");
        const QVariantList values{0,47,100};
        m.change("knobs",values);
        require(!m.hasWork() && m.config()["knobs"].toList()==values,"0 and 100 percent");
        m.change("knobs",QVariantList{5,-1,3});
        m.change("knobs",QVariantList{1,2,101});
        m.change("knobs",QVariantList{1,2,1.5});
        m.change("model","unexpected");
        require(m.config()["knobs"].toList()==values && m.config()["model"]=="PRO","reject invalid lamp values");
        require(m.saveLamp("  负片  ",false) && !m.saveLamp("",false),"save lamp without a measurement");
        m.change("model","AIR");
        require(levels()==airMix,"PRO edit did not leak into AIR");
        const QVariantList airValues{22,0,61};
        m.change("knobs",airValues);
        m.change("device",QVariantMap{{"model","RGB AIR"}});
        m.change("mode","fine");
        require(levels()==airValues&&m.config().contains("device"),"readback lost on navigation");
        m.change("model","PRO");
        require(levels()==values&&!m.config().contains("device"),"restore PRO independent of AIR");
        m.change("model","AIR");
        require(levels()==airValues,"restore AIR independent of PRO");
        require(!m.saveLamp("负片",false) && m.saveLamp("Slide",false),"confirm overwrite");
        m.saveDraft();
        m.resetLampLevels();
        require(levels()==airMix,"restore starting levels");
        m.resume();
        m.change("mode","quick");
        require(levels()==airValues,"restored draft survives navigation");
        require(m.saved().isEmpty()&&m.balance(0).isEmpty(),"preset is not a verified record");
        LightCalibration reloaded(&images,dir.path());
        auto pro=reloaded.lampPreset("负片");
        require(pro.size()==2 && pro["model"]=="PRO" && pro["knobs"].toList()==values,"compact PRO record");
        require(reloaded.useLamp("Slide") && reloaded.config()["model"]=="AIR" &&
                reloaded.config()["knobs"].toList()==airValues && !reloaded.hasWork(),"restore AIR");
        reloaded.change("mode","tri");
        reloaded.change("mode","fine");
        require(reloaded.config()["knobs"].toList()==airValues,"preserve preset across navigation");
        require(reloaded.saveLamp("负片",true) && reloaded.lampPreset("负片")["model"]=="AIR","overwrite");
        require(reloaded.removeLamp("Slide")&&!reloaded.useLamp("Slide"),"remove");
        LightCalibration reopen(&images,dir.path());
        require(reopen.lampNames()==QStringList{"负片"} && reopen.removeLamp("负片"),"persistent delete");
    }
    QElapsedTimer elapsed;
    elapsed.start();
    auto wait=[&](LightCalibration& m){
        while(m.busy() && elapsed.elapsed()<45000){
            QCoreApplication::processEvents(QEventLoop::AllEvents,20);
            QThread::msleep(5);
        }
        require(!m.busy(),"simulation timeout");
    };
    {
        TrichromeImageProvider source;
        const auto mixDir=dir.filePath("color");
        LightCalibration m(&source,mixDir);
        m.change("mode","quick");
        m.change("ref","base");
        auto file=light_fixture::fixture(dir,"base_RGB",{raw(201),raw(199),raw(199),raw(201)},
                                         false,false,false,false,15872,true);
        m.assign("MIX",file);wait(m);
        require(m.exposureGuide("MIX").isEmpty()&&!m.finishMix("without base"),"sample required");
        m.sampleFilm({.3,.2,.4,.4});wait(m);
        m.pickFilmPoint(.4,.35);wait(m);
        require(m.readings().value("MIX").toMap()["roiPixels"].toList()==QVariantList{124,66,8,8},"8x8 sensor area");
        m.change("roll","test-roll");
        require(m.paths().value("MIX")==file,"first roll ID discarded the loaded MIX");
        m.measure(false);wait(m);
        auto report=m.advice();
        require(report["ok"].toBool()&&report["pointAligned"].toBool()&&report["mix"].toList().size()==3&&
                report["messageZh"].toString().contains("不适合制作 DCP"),"film-base MIX guidance");
        m.saveDraft();m.reset();m.resume();
        require(m.phase()=="draft"&&m.paths()["MIX"]==file&&m.advice().isEmpty()&&!m.finishMix("stale"),
                "restored drafts need fresh readings before saving");
        m.refreshSamples();wait(m);
        require(m.finishMix("base")&&m.phase()=="saved"&&m.saved()==QStringList{"base"}&&
                m.profile(0)["config"].toMap()["roll"]=="test-roll"&&m.balance(0).isEmpty(),
                "finish refreshed MIX directly, without generating three-shot gains");
        LightCalibration reloaded(&source,mixDir);
        reloaded.recall(0);
        require(reloaded.phase()=="saved"&&reloaded.saved()==m.saved()&&reloaded.paths()==m.paths()&&
                reloaded.advice()["pointTarget"].toInt()==200,"saved MIX did not survive reload");
        m.change("ref","panel");
        require(!m.hasWork()&&m.advice().isEmpty(),"stale base data on panel");

        // The AIR controller reports live levels, but each RAW owns its capture settings.
        m.change("model","AIR");
        const QVariantMap device{{"model","RGB AIR"},{"serial","mock"}};
        const QVariantList original{41,100,10},live{69,100,10};
        m.updateAirLevels(original,device);
        const auto offset=light_fixture::fixture(dir,"offset_RGB",{raw(197),raw(200),raw(200),raw(202)},
                                                  false,false,false,false,15872,true);
        m.assign("MIX",offset);wait(m);
        m.measure(true);wait(m);
        require(!m.advice()["ok"].toBool()&&!m.finishMix("offset")&&m.saved().size()==1,"MIX with a five-code spread passed");
        const auto panel=light_fixture::fixture(dir,"panel_RGB",{raw(185),raw(186),raw(186),raw(189)},
                                                 false,false,false,false,15872,true);
        m.assign("MIX",panel);wait(m);
        const auto advice=m.exposureGuide("MIX");
        require(advice["state"]=="ready"&&advice["target"].toInt()==187&&
                !advice["canLock"].toBool(),"aligned panel should not need a reference lock");
        m.updateAirLevels(live,device);
        require(m.exposureGuide("MIX")==advice,"live update changed the earlier balance reading");
        m.change("roi",QVariantList{.10,.10,.30,.30});
        m.refreshSamples();wait(m);
        require(m.readings()["MIX"].toMap()["knobs"].toList()==original&&
                m.readings()["MIX"].toMap()["device"].toMap()==device,"ROI refresh lost the AIR snapshot");
        m.measure(false);wait(m);
        require(m.advice()["ok"].toBool()&&m.advice()["knobs"].toList()==original&&
                m.config()["knobs"].toList()==live,"report must use captured levels without changing live dials");
        require(!m.finishMix("changed")&&m.saved()==QStringList{"base"},
                "changed lamp levels should block saving a previous exposure");
        m.updateAirLevels(original,device);
        QFile modified(panel);
        require(modified.open(QIODevice::Append)&&modified.write("x",1)==1,"change synthetic RAW after import");
        modified.close();
        require(!m.finishMix("stale-file")&&m.saved()==QStringList{"base"},
                "a RAW modified after importing must not be saved");
    }
    const QStringList roles{"R","G","B"};
    QStringList verificationPaths;
    QVariantList gains;
    {
        TrichromeImageProvider source;
        LightCalibration m(&source,dir.path());
        m.change("mode","tri");
        for(int shot=0;shot<2;++shot){
            // ~0.50, 0.40, 0.32 plus small, unequal repeat deviations.
            std::array<std::array<uint16_t,4>,3> values{{
                {8192,1160,1160,950}, {1210,6656,6656,1170}, {910,1190,1190,5427}
            }};
            if(shot){
                values[0][0]+=17;
                values[1][1]-=8;values[1][2]-=8;
                values[2][3]+=4;
            }
            for(int i=0;i<3;++i){
                const QString name=QString("sim%1_%2_%3").arg(shot).arg(i+1).arg(roles[i]);
                auto file=light_fixture::fixture(dir,name,values[i],false,false,false,false,15872,true);
                if(shot)verificationPaths<<file;
                m.assign(roles[i],file);wait(m);
                require(m.paths().value(roles[i]).toString()==file,"assign simulator: "+m.message().toStdString());
            }
            m.measure(true);wait(m);
            auto report=m.advice();
            require(report["ok"].toBool(),"measure: "+m.message().toStdString()+" "+report["message"].toString().toStdString());
            auto camera=report["camera"].toMap();
            require(camera["iso"].toInt()==100&&std::abs(camera["exposure_seconds"].toDouble()-1./125.)<1.e-6,"fixture EXIF missing");
            if(!shot){
                require(m.phase()=="measured"&&!m.finishMix("wrong-mode")&&m.saved().isEmpty(),
                        "separated exposures still require an independent check");
                gains=report["gains"].toList();
                require(gains.size()==3 && std::abs(gains[0].toDouble()-.64)<.005 &&
                        std::abs(gains[1].toDouble()-.80)<.005 && gains[2].toDouble()==1.,"unexpected gains");
                m.startCheck();
                require(m.verifying()&&m.phase()=="adjusted"&&m.paths().isEmpty(),"verification transition");
            }else{
                const double spread=report["spread"].toDouble();
                require(m.phase()=="verified"&&report["gains"].toList()==gains&&
                    spread>0. && spread<=.02,"independent gains / spread");
                m.archive("simulated");
                require(m.phase()=="saved"&&m.saved().size()==1,"save verified session");
                std::fprintf(stderr,"Simulated repeat spread %.6f\n",spread);
            }
        }
    }
    TrichromeImageProvider source;
    LightCalibration loaded(&source,dir.path());
    require(loaded.saved()==QStringList{"simulated"},"reload failed");
    loaded.recall(0);
    auto balance=loaded.balance(0);
    require(loaded.phase()=="saved"&&balance["verified"].toBool()&&balance["gains"].toList()==gains,
            "reloaded balance not verified");
    cv::Mat pixels(2,3,CV_32FC3,cv::Scalar(.5,.4,.32));
    QString error;
    const bool applied=applyLightBalance(pixels,balance,verificationPaths,"bayer",&error);
    require(applied,"applyLightBalance: "+error.toStdString());
    for(int c=0;c<3;++c)
        require(std::abs(pixels.at<cv::Vec3f>(1,2)[c]-.32)<.003,"balance not applied exactly once");
    require(loaded.saveLamp("same",false)&&loaded.useLamp("same")&&loaded.phase()=="saved",
            "same values must preserve measurement");
    loaded.change("ref","base");
    require(!loaded.verifying()&&loaded.phase()=="draft"&&loaded.advice().isEmpty(),"reference invalidation");
    loaded.recall(0);
    loaded.change("knobs",QVariantList{52,50,50});
    require(!loaded.verifying()&&loaded.phase()=="draft"&&loaded.advice().isEmpty(),"knob invalidation");
    require(loaded.balance(0)==balance,"invalidation corrupted archived calibration");
}

// Run inside the event loop. Only synthetic DNGs enter this temporary inbox.
inline void verifyLightCoach(softloaf::trichrome::desktop::LightCalibration& meter,
                             QQuickWindow* win,const QString& out,const QString& input) {
    using light_fixture::require;
    QTemporaryDir dir;
    require(dir.isValid(),"temporary coach session");
    require(QMetaObject::invokeMethod(win,"openLight"),"open light calibration");
    QQuickWindow* dialog=nullptr;
    for(auto* w:QGuiApplication::allWindows())
        if(w->objectName()=="lightWindow")dialog=qobject_cast<QQuickWindow*>(w);
    require(dialog&&dialog->isVisible(),"missing light window");
    dialog->setProperty("zh",true);
    auto pick=[&](QString choice){
        require(QMetaObject::invokeMethod(dialog,"choose",Q_ARG(QVariant,QVariant(choice))),"choose");
    };
    auto change=[&](QString key,QString value){
        require(QMetaObject::invokeMethod(dialog,"change",Q_ARG(QVariant,QVariant(key)),
                                          Q_ARG(QVariant,QVariant(value)))&&meter.config()[key]==value,
                "change "+key.toStdString());
    };
    auto mixSetup=[&](QString capture,QString ref){
        require(dialog->property("step")=="workspace"&&dialog->property("guided").toBool()&&
                dialog->property("guideRole")=="MIX"&&meter.roles()==QStringList{"MIX"}&&
                meter.config()["mode"]=="quick"&&!meter.config()["mono"].toBool()&&
                meter.config()["capture"]==capture&&meter.config()["ref"]==ref,
                ("expected color MIX setup "+capture+" "+ref).toStdString());
    };
    auto back=[&](QString step){
        require(QMetaObject::invokeMethod(dialog,"back")&&dialog->property("step")==step,
                "back to "+step.toStdString());
    };
    auto shot=[&](QString name,QString subject="exposureCoach"){
        QEventLoop settle;
        QTimer::singleShot(100,&settle,&QEventLoop::quit);
        settle.exec();
        if(subject.isEmpty()){
            require(!dialog->property("showGuide").toBool()&&meter.revision()>0,"MIX preview not visible");
        }else{
            auto* view=dialog->findChild<QQuickItem*>(subject);
            require(view&&view->isVisible()&&view->width()>0&&view->height()>0,subject.toStdString()+" not visible");
        }
        require(dialog->grabWindow().save(QDir(out).filePath("studio-coach-"+name+".png")),
                "screenshot "+name.toStdString());
    };
    auto waitUntil=[&](auto done,QString action){
        QElapsedTimer elapsed;
        elapsed.start();
        while(!done()&&elapsed.elapsed()<15000){
            QCoreApplication::processEvents(QEventLoop::AllEvents,20);
            QThread::msleep(5);
        }
        require(done(),("timeout during "+action+": "+meter.message()).toStdString());
    };
    auto visibleText=[&](const char* name){
        auto* root=dialog->findChild<QQuickItem*>(name);
        require(root&&root->isVisible(),std::string("expected visible ")+name);
        QStringList lines;
        auto pending=root->childItems();
        while(!pending.isEmpty()){
            auto* item=pending.takeLast();
            if(!item->isVisible())continue;
            lines<<item->property("text").toString();
            pending.append(item->childItems());
        }
        return lines.join(" ");
    };
    auto coachText=[&]{return visibleText("exposureCoach");};
    auto firstShot=[&]{
        const auto text=coachText();
        require(text.contains("5500 K")&&text.contains("M 档")&&!text.contains("1/"),
                "initial exposure should not prescribe a shutter speed");
        require(text.contains("f/4–f/8")&&text.contains("最佳光圈")&&text.contains("最低原生 ISO")&&
                text.contains("64、80 或 100"),"show lens aperture guidance and native ISO examples");
    };
    auto checkSummary=[&]{
        const auto text=visibleText("savedCalibrationSummary").simplified();
        const auto levels=meter.advice()["knobs"].toList();
        require(levels.size()==3,"missing saved light levels");
        for(int i=0;i<3;++i)
            require(text.contains(QString("%1 %2%").arg(QStringLiteral("RGB").at(i)).arg(levels[i].toInt(),3,10,QChar('0'))),
                    "each channel must show three digits and a percent sign");
        const bool mono=meter.config()["mono"].toBool();
        const bool panel=meter.config()["ref"]=="panel";
        const bool wb=panel&&!mono;
        require(text.contains("自定义白平衡")==wb&&text.contains("空白光源")==wb&&
                text.contains("手动对焦")==wb&&!text.contains("扩散板")&&!text.contains("1/"),
                "unexpected white balance or shutter guidance");
        require(text.contains("只用快门调节曝光")==!mono&&text.contains("光圈、ISO 和光源参数不变")==!mono,
                "incorrect film exposure note");
        const auto saved=coachText();
        require(saved.contains("自定义白平衡")==wb&&(!mono||!saved.contains("白平衡"))&&
                (mono||panel||saved.contains("5500 K")),"incorrect guidance behind the saved dialog");
    };
    auto finish=[&](int center){
        // A completed import can precede Qt Quick's next layout pass.
        shot("finish-"+QString::number(center));
        auto* button=dialog->findChild<QQuickItem*>("coachImport");
        require(button&&button->isVisible()&&button->isEnabled(),"missing enabled Finish button");
        auto* nameField=dialog->findChild<QQuickItem*>("calibrationName");
        require(nameField&&nameField->isVisible()&&nameField->height()>0&&
                nameField->mapToScene({0,nameField->height()}).y()<=button->mapToScene({0,0}).y(),
                "calibration name above finish");
        const auto previous=meter.saved();
        const auto path=meter.paths();
        require(meter.phase()=="draft"&&meter.advice().isEmpty()&&path.size()==1,
                "expected one MIX with no separate measurement");
        require(QMetaObject::invokeMethod(button,"click"),"finish MIX");
        waitUntil([&]{return !meter.busy()&&dialog->property("completionVisible").toBool();},"completion reminder");
        const auto report=meter.advice();
        const auto record=meter.profile(0);
        require(meter.lampPreset(meter.property("savedLamp").toString())["knobs"]==meter.config()["knobs"],
                "MIX presets must match captured levels");
        require(meter.phase()=="saved"&&report["ok"].toBool()&&meter.saved().size()==previous.size()+1&&
                !record["name"].toString().trimmed().isEmpty()&&record["state"]=="saved"&&
                record["files"].toMap()==path&&record["config"].toMap()==meter.config()&&
                record["camera"].toMap()["iso"].toInt()==64&&
                record["advice"].toMap()==report&&report["referenceKelvin"].toInt()==5500&&
                !report.contains("customWhiteBalance")&&!report.contains("filmCheck"),
                ("expected one saved MIX, got "+meter.phase()+" "+meter.message()).toStdString());
        require(report["pointAligned"].toBool()&&report["pointTarget"].toInt()==center&&
                report["pointTolerance"].toInt()==2&&report["exposureOk"].toBool(),
                "MIX report must use the measured center and a two-code tolerance");
    };
    auto dismiss=[&]{
        const auto records=meter.saved();
        auto* ok=dialog->findChild<QQuickItem*>("acknowledgeCalibration");
        require(ok&&ok->isVisible()&&QMetaObject::invokeMethod(ok,"click"),"dismiss completion reminder");
        waitUntil([&]{return !dialog->property("completionVisible").toBool();},"closing reminder");
        require(meter.phase()=="saved"&&meter.saved()==records&&!meter.verifying()&&
                meter.folder().isEmpty()&&!dialog->property("receiving").toBool()&&!meter.finishMix("duplicate")&&
                meter.saved()==records,"saved MIX reopened capture or duplicated the record");
    };
    auto watch=[&](QString folder){
        require(QMetaObject::invokeMethod(dialog,"watchFolder",Q_ARG(QVariant,QVariant(folder)))&&
                meter.folder()==folder,"change coach inbox");
    };
    using light_fixture::raw;
    // Neutral as-shot WB and matching green sites give an unambiguous histogram peak.
    // Vary a few raw counts for independent repeats that round to the same 8-bit level.
    auto colorFrame=[&](QString name,int r,int g,int b,int variation=0){
        return light_fixture::fixture(dir,name,{uint16_t(raw(r)+variation),raw(g),raw(g),raw(b)},
                                      false,false,false,false,15872,true,false,1./125.,"Meter Test",64);
    };
    auto importMix=[&](QString path,bool incoming=false){
        if(!incoming){
            const auto url=QUrl::fromLocalFile(path).toString();
            require(QMetaObject::invokeMethod(dialog,"guideImport",Q_ARG(QVariant,QVariant(url))),"import MIX");
        }
        // The inbox waits for a stable RAW before replacing the previous shot.
        waitUntil([&]{return !meter.busy()&&(!incoming||meter.paths().value("MIX")==path);},path);
        require(meter.paths().size()==1&&meter.paths().value("MIX")==path&&meter.readings().contains("MIX"),
                ("import "+path+" into MIX: "+meter.message()).toStdString());
        return meter.exposureGuide("MIX");
    };
    auto check=[&](QVariantMap guide,QString state,std::array<int,3> codes){
        const auto reading=meter.readings()["MIX"].toMap();
        const auto peaks=reading["balancePeaks"].toList();
        const auto gains=reading["balanceGains"].toList();
        require(peaks.size()==3&&gains.size()==3,"missing camera WB histogram or gains");
        for(int i=0;i<3;++i)
            require(std::abs(gains[i].toDouble()-1.)<.001&&std::abs(peaks[i].toDouble()*255.-codes[i])<.5,
                    "unexpected camera WB or MIX histogram peak");
        const auto [low,high]=std::minmax_element(codes.begin(),codes.end());
        const int center=(*low+*high+1)/2;
        require(guide["codes"].toList()==QVariantList{codes[0],codes[1],codes[2]}&&
                guide["target"].toInt()==center&&guide["pointSpan"].toInt()==*high-*low&&
                std::abs(guide["peak"].toDouble()-*high/255.)<.005,
                "wrong channels, target or RAW peak: "+guide["detailZh"].toString().toStdString());
        require(guide["state"]==state&&
                !guide["titleZh"].toString().isEmpty()&&!guide["detailZh"].toString().isEmpty(),
                ("expected "+state+", got "+guide["state"].toString()+" "+guide["detailZh"].toString()).toStdString());
        require(guide["nextShutter"].toString().isEmpty(),"do not target a shutter speed");
    };
    auto redAdvice=[&](QVariantMap guide,int direction){
        require(guide["lamp"]=="R"&&guide["direction"].toInt()==direction&&
                guide["step"].toInt()*direction>0&&guide["nextLevel"].toInt()<=100&&
                guide["nextShutter"].toString().isEmpty(),"expected a bounded red lamp adjustment");
        for(auto* item:dialog->findChildren<QQuickItem*>())
            require(!item->isVisible()||!item->property("text").toString().contains("填入建议灯值"),
                    "unexpected trial percentage button");
    };

    // A single explicit file runs a read-only diagnostic in place of the
    // synthetic suite. Never scan the real capture folder for tests.
    if(QFileInfo(input).isFile()&&input.endsWith("_1R.tiff")){
        pick("mono");
        meter.assign("G",colorFrame("wrong_sensor",63,64,66));
        auto* popup=dialog->findChild<QObject*>("calibrationError");
        waitUntil([&]{return !meter.busy()&&popup&&popup->property("visible").toBool();},"sensor mismatch popup");
        require(popup->property("reason").toString().contains("彩色相机"),"explain color sensor mismatch");
        shot("mismatch");
        QMetaObject::invokeMethod(popup,"close");
        const auto prefix=input.left(input.size()-7);
        auto loadGroup=[&]{
            meter.assignSet({prefix+"3B.tiff",input,prefix+"2G.tiff"});
            waitUntil([&]{return !meter.busy();},"TIFF group");
            require(meter.readings().size()==3&&meter.paths()["R"]==input,"TIFF slot assignment");
        };
        loadGroup();
        shot("scanner");
        auto saveMono=[&](const QString& name){
            if(!dialog->property("guideData").toMap().value("allReady").toBool())return;
            require(dialog->setProperty("confirmed",true),"confirm mono set");
            waitUntil([&]{return dialog->property("canFinish").toBool();},"save mono levels");
            require(QMetaObject::invokeMethod(dialog,"guideNext"),"save mono group");
            waitUntil([&]{return dialog->property("completionVisible").toBool();},"mono summary");
            shot(name);
            checkSummary();
            dismiss();
        };
        saveMono("mono-panel-saved");
        meter.reset();
        change("ref","base");loadGroup();
        require(meter.shown()=="RGB","missing mono film preview");
        shot("scanner-area");
        meter.sampleFilm({.15,.15,.45,.4});
        waitUntil([&]{return !meter.busy();},"TIFF region");
        auto* dropper=dialog->findChild<QQuickItem*>("filmDropper");
        auto* area=dialog->findChild<QQuickItem*>("filmSamplingSurface");
        require(dropper&&area&&dropper->isVisible()&&area->isVisible()&&QMetaObject::invokeMethod(dropper,"click")&&
                dropper->property("highlighted").toBool(),"select eyedropper");
        meter.pickFilmPoint(.3,.25);
        waitUntil([&]{return !meter.busy();},"TIFF 8x8");
        require(meter.readings().size()==3&&meter.groupWarning().isEmpty(),
                "TIFF retest left a stale group warning");
        // A balanced set still requires the user to confirm the RGB order.
        if(dialog->property("guideData").toMap().value("allReady").toBool()){
            require(!dialog->property("confirmed").toBool()&&!dialog->property("canFinish").toBool(),
                    "TIFF group finished without confirming frame order");
            require(dialog->setProperty("confirmed",true),"confirm TIFF frame order");
            waitUntil([&]{return dialog->property("canFinish").toBool();},"confirmed TIFF group");
        }
        require(dialog->property("finishWarning").toString().isEmpty(),"unexpected TIFF settings warning");
        for(const auto& data:meter.readings()){
            const auto region=data.toMap().value("roiPixels").toList();
            require(region.value(2)==8&&region.value(3)==8,"full-resolution 8x8 TIFF sample");
        }
        shot("scanner-dropper");
        saveMono("mono-base-saved");
        std::fprintf(stderr,"PASS TIFF UI: wrong sensor popup, group, film sampling\n");
        return;
    }
    if(QFileInfo(input).isFile()){
        pick("color");pick("single");pick("quick");change("model","AIR");
        mixSetup("single","panel");
        const auto guide=importMix(QFileInfo(input).absoluteFilePath());
        const auto reading=meter.readings()["MIX"].toMap();
        const auto peaks=reading["balancePeaks"].toList();
        require(peaks.size()==3&&reading["balanceHistogram"].toList().size()==3,"missing MIX histogram");
        const auto* curves=dialog->findChild<QQuickItem*>("balanceCurves");
        require(curves&&curves->isVisible(),"histogram hidden");
        shot("sample");
        auto* scale=dialog->findChild<QQuickItem*>("balanceEv");
        require(scale&&scale->setProperty("checked",true),"switch to relative EV");
        shot("sample-ev");
        require(!dialog->property("sampling").toBool()&&dialog->property("showGuide").toBool(),
                "panel mode should not ask for a sample");
        if(peaks==QVariantList{63./255,64./255,66./255})
            require(dialog->property("canFinish").toBool(),"valid camera MIX should finish");
        std::fprintf(stderr,"PASS sample: peaks %.0f %.0f %.0f, guard %.4f, %s -> %s (%s)\n",
            peaks[0].toDouble()*255.,peaks[1].toDouble()*255.,peaks[2].toDouble()*255.,
            reading["balanceGuard"].toDouble(),guide["shutter"].toString().toUtf8().constData(),
            guide["nextShutter"].toString().toUtf8().constData(),guide["state"].toString().toUtf8().constData());
        return;
    }
    pick("color");pick("tri");
    require(dialog->property("step")=="intent","three-shot needs reference selection");
    pick("quick");
    auto* stone=win->findChild<QQuickItem*>("toneStone");
    require(stone&&QMetaObject::invokeMethod(stone,"click"),"switch to Stone for coach");
    const auto initialSize=dialog->size();
    dialog->resize(1220,842);
    shot("stone");
    auto* readings=dialog->findChild<QQuickItem*>("coachReadings");
    auto* tips=dialog->findChild<QQuickItem*>("coachTips");
    auto* list=dialog->findChild<QQuickItem*>("coachChecklist");
    require(readings&&!readings->isVisible()&&list&&!list->isVisible(),"hide empty readings and extra tips");
    require(tips&&QMetaObject::invokeMethod(tips,"click")&&list->isVisible(),"open shooting tips");
    shot("stone-tips");
    // Repeater delegates belong to the visual tree, not the QObject hierarchy.
    auto visual=[&](const QString& name)->QQuickItem*{
        auto items=dialog->contentItem()->childItems();
        while(!items.isEmpty()){
            auto* item=items.takeLast();
            if(item->objectName()==name)return item;
            items.append(item->childItems());
        }
        return nullptr;
    };
    for(const auto& channel:QStringList{"R","G","B"}){
        auto* shortcut=visual("coachChannel_"+channel);
        auto* dial=visual("dial-"+channel);
        require(shortcut&&dial,"find MIX channel and matching dial");
        require(QMetaObject::invokeMethod(shortcut,"click")&&dial->hasFocus(),"focus matching dial from MIX");
    }
    auto* red=visual("dial-R");
    auto* alert=visual("errorGuide");
    const auto level=red->property("text");
    require(alert&&!alert->property("active").toBool(),"unexpected guidance before invalid input");
    red->setProperty("text","123");
    require(QMetaObject::invokeMethod(red,"editingFinished")&&alert->property("active").toBool()&&
            alert->property("subject").value<QQuickItem*>()==red,"invalid R should highlight its editor");
    shot("invalid-level");
    red->setProperty("text",level);
    require(QMetaObject::invokeMethod(red,"editingFinished")&&!alert->property("active").toBool(),
            "correcting R should clear the alert");
    dialog->resize(initialSize);
    change("model","AIR");
    require(!list->isVisible(),"close tips on light model change");
    mixSetup("tri","panel");
    require(meter.config()["knobs"].toList()==QVariantList{50,100,10},"AIR panel levels");
    shot("panel");
    firstShot();
    const auto normalSize=dialog->size();
    dialog->resize(970,610);
    dialog->setProperty("zh",false);
    shot("panel-compact-en");
    require(coachText().contains("Lowest native ISO"),"missing English ISO guidance");
    dialog->setProperty("zh",true);
    dialog->resize(normalSize);
    // Simulate level updates without claiming a live serial connection.
    const QVariantMap mock{{"model","RGB AIR"}};
    const QVariantList firstLevels{41,100,10},newLevels{69,100,10};
    meter.updateAirLevels(firstLevels,mock);
    check(importMix(colorFrame("dark_RGB",82,95,70)),"lamp",{82,95,70});
    require(readings->isVisible(),"show measured readings");
    shot("dark");
    const auto exif=coachText();
    require(exif.contains("ISO 64")&&exif.contains("f/5.6")&&!exif.contains("f/4–f/8")&&!exif.contains("最低原生 ISO"),
            "show the actual EXIF instead of the initial suggestions after import");
    check(importMix(colorFrame("valid_RGB",63,64,66)),"ready",{63,64,66});
    require(dialog->property("canFinish").toBool(),"63,64,66 panel ready");
    shot("valid-panel");
    check(importMix(colorFrame("under_RGB",0,0,0)),"check",{0,0,0});
    require(!dialog->property("canFinish").toBool(),"underexposed MIX save enabled");
    check(importMix(colorFrame("high_RGB",245,246,247)),"ready",{245,246,247});
    check(importMix(colorFrame("bright_RGB",210,255,220)),"lamp",{210,255,220});
    shot("bright");
    require(!dialog->property("canFinish").toBool(),"clipped MIX save enabled");
    const auto split=light_fixture::fixture(dir,"split_RGB",{raw(200),raw(210),raw(190),raw(180)},
                                            false,false,false,false,15872,true);
    require(importMix(split)["state"]=="check","split green sites should trigger a sample check");
    require(!dialog->property("canFinish").toBool(),"split green sites allowed a save");

    // Existing RAWs are ignored. Each new, unambiguous arrival updates MIX without another click.
    watch(dir.path());
    require(meter.candidates().isEmpty(),"inbox must ignore previous files");
    shot("inbox");
    const auto panel=importMix(colorFrame("DSC_430",169,200,181),true);
    check(panel,"lamp",{169,200,181});
    redAdvice(panel,1);
    shot("lamp");
    auto* evScale=dialog->findChild<QQuickItem*>("balanceEv");
    require(evScale&&evScale->setProperty("checked",true),"EV scale");
    shot("lamp-ev");
    require(meter.exposureGuide("MIX")==panel,"display scale must not change metering");
    evScale->setProperty("checked",false);
    dialog->resize(970,610);
    dialog->setProperty("zh",false);
    shot("mix-compact-en");
    dialog->setProperty("zh",true);
    dialog->resize(normalSize);
    meter.updateAirLevels(newLevels,mock);
    require(meter.config()["knobs"].toList()==newLevels&&meter.exposureGuide("MIX")==panel&&
            meter.readings()["MIX"].toMap()["knobs"].toList()==firstLevels,
            "new AIR levels must not rewrite the previous shot");
    check(importMix(colorFrame("DSC_431",185,186,189),true),"ready",{185,186,189});
    require(meter.readings()["MIX"].toMap()["knobs"].toList()==newLevels,
            "the next RAW needs the new AIR levels");
    shot("ready");
    const auto prior=meter.paths();
    colorFrame("DSC_432",195,200,194);
    const auto selected=colorFrame("DSC_433",201,199,201,1);
    waitUntil([&]{return !meter.busy()&&dialog->property("inboxAmbiguous").toBool();},"ambiguous inbox");
    require(meter.candidates().size()==2&&meter.paths()==prior,"multiple arrivals replaced the current MIX");
    shot("inbox-review");
    watch(dir.path());
    bool changedDuringWrite=false;
    const auto watchChange=QObject::connect(&meter,&softloaf::trichrome::desktop::LightCalibration::inboxScanned,
        dialog,[&](const QStringList& paths){
            if(!paths.isEmpty()&&!changedDuringWrite){
                changedDuringWrite=true;
                meter.updateAirLevels(firstLevels,mock);
            }
        });
    colorFrame("DSC_434",165,200,189);
    waitUntil([&]{return dialog->property("inboxAmbiguous").toBool();},"dial change during transfer");
    QObject::disconnect(watchChange);
    require(changedDuringWrite&&meter.candidates().size()==1&&meter.paths()==prior,
            "a lamp change during transfer must require review");
    meter.updateAirLevels(newLevels,mock);
    watch("");
    check(importMix(colorFrame("drift_RGB",197,200,202)),"lamp",{197,200,202});
    require(!dialog->property("canFinish").toBool(),"five-code spread allowed a save");
    shot("reference-drift");
    check(importMix(selected),"ready",{201,199,201});
    watch(dir.path());
    require(dialog->property("receiving").toBool(),"inbox unavailable before Finish");
    finish(200);
    require(meter.advice()["knobs"].toList()==newLevels,"saved MIX lost its shot settings");
    shot("completed");
    checkSummary();
    dialog->resize(970,610);
    dialog->setProperty("zh",false);
    shot("completed-compact-en");
    dialog->setProperty("zh",true);
    dialog->resize(normalSize);
    dismiss();
    watch("");

    meter.reset();
    back("intent");back("capture");pick("single");
    require(dialog->property("step")=="intent","single needs reference selection");
    pick("base");
    mixSetup("single","base");
    require(meter.config()["knobs"].toList()==QVariantList{50,50,100},"film-base MIX starting levels");
    change("model","PRO");
    require(meter.config()["knobs"].toList()==QVariantList{50,50,100}&&
            meter.config()["roll"].toString().isEmpty(),"PRO base defaults without a roll ID");
    shot("base");
    firstShot();
    importMix(colorFrame("base_offset_RGB",220,200,200));
    require(dialog->property("sampling").toBool()&&!dialog->property("canFinish").toBool(),"must select base");
    shot("select-base");
    meter.sampleFilm({.2,.35,.4,.2});
    waitUntil([&]{return !meter.busy();},"frame the base");
    meter.pickFilmPoint(.3,.4);
    waitUntil([&]{return !meter.busy();},"pick a sample");
    const auto base=meter.exposureGuide("MIX");
    check(base,"lamp",{220,200,200});
    redAdvice(base,-1);
    shot("base-lamp");
    check(importMix(colorFrame("base_RGB",120,121,123)),"ready",{120,121,123});
    shot("mix-base");
    const auto high=importMix(colorFrame("aligned_RGB",240,240,240));
    check(high,"ready",{240,240,240});
    require(high["nextShutter"].toString().isEmpty(),"aligned 240 should keep the shutter");
    finish(240);
    shot("base-completed");
    checkSummary();
    dismiss();
    require(meter.saved().size()==2&&meter.profile(0)["config"].toMap()["ref"]=="base"&&
            meter.profile(1)["config"].toMap()["ref"]=="panel","saving base lost the panel record");
}

// Called by --studio-verify before entering the Qt event loop. Input RAWs
// remain read-only. No generated picture is treated as an independent check.
inline void verifyLightSession(softloaf::trichrome::desktop::LightCalibration& meter,
                               QQuickWindow* win,QString out,QString folder,QString kind) {
    if(kind=="lightcoach"&&QStandardPaths::isTestModeEnabled()&&win&&QDir(out).exists()){
        QTimer::singleShot(0,qApp,[=,&meter]{
            try{
                verifyLightCoach(meter,win,out,folder);
                if(!QFileInfo(folder).isFile())
                    std::fprintf(stderr,"PASS lightcoach: MIX ±2, AIR snapshots, inbox, direct panel/base saves and camera WB reminders\n");
                QCoreApplication::exit(0);
            }catch(const std::exception& e){
                std::fprintf(stderr,"FAIL lightcoach: %s\n",e.what());
                QCoreApplication::exit(83);
            }
        });
        return;
    }
    if(kind=="lightguide"&&QStandardPaths::isTestModeEnabled()&&win&&QDir(out).exists()){
        // Drive the actual QML picker and preset form without connecting a lamp.
        QTimer::singleShot(0,qApp,[=]{QMetaObject::invokeMethod(win,"openLight");});
        auto timer=new QTimer(qApp);
        QObject::connect(timer,&QTimer::timeout,qApp,[=,&meter,step=0]()mutable{
            QQuickWindow* dialog=nullptr;
            for(auto w:QGuiApplication::allWindows())if(w->objectName()=="lightWindow")
                dialog=qobject_cast<QQuickWindow*>(w);
            auto fail=[](int code){QCoreApplication::exit(code);};
            if(!dialog){fail(67);return;}
            auto shot=[&](QString name){return dialog->grabWindow().save(out+"/studio-"+name+".png");};
            auto pick=[&](QString value){return QMetaObject::invokeMethod(dialog,"choose",Q_ARG(QVariant,QVariant(value)));};
            auto back=[&]{return QMetaObject::invokeMethod(dialog,"back");};
            auto at=[&](QString name){return dialog->property("step").toString()==name;};
            auto levels=[&](int blue){return meter.config()["knobs"].toList()==QVariantList{50,100,blue};};
            auto mix=[&](QString capture,QString ref){
                return at("workspace")&&meter.config()["mode"]=="quick"&&meter.config()["ref"]==ref&&
                       meter.config()["capture"]==capture&&!meter.config()["mono"].toBool()&&
                       meter.roles()==QStringList{"MIX"};
            };
            auto baseLevels=[&]{return meter.config()["knobs"].toList()==QVariantList{50,50,100};};
            switch(step++){
            case 0:
                if(!at("camera")||!shot("modes")||!pick("mono"))fail(68);
                return;
            case 1:
                pick("single");
                if(!at("workspace")||!shot("mono")||!levels(50)||
                   !meter.config()["mono"].toBool()||meter.roles()!=QStringList{"R","G","B"})fail(69);
                return;
            case 2:
                if(!back()||!at("camera")||!pick("color")||!at("capture")||
                   !pick("tri")||!at("intent")||!pick("quick")||!mix("tri","panel")||!levels(50)||
                   !back()||!at("intent")||!pick("base")||!mix("tri","base")||!baseLevels()||
                   !back()||!at("intent")||!back()||!at("capture"))fail(70);
                return;
            case 3:
                if(!at("capture")||!shot("capture")||!pick("single"))fail(71);
                return;
            case 4:
                if(!at("intent")||!shot("intent")||!pick("fine")||!at("intent")||
                   !pick("quick")||!mix("single","panel")||!levels(50))fail(72);
                return;
            case 5:
                if(!shot("panel")||!back()||!at("intent")||!pick("base")||!mix("single","base")||!baseLevels())fail(73);
                return;
            case 6:
                if(!shot("guide")){fail(74);return;}
                meter.change("model","AIR");
                dialog->resize(970,610);
                if(!baseLevels())fail(75);
                return;
            case 7:
                if(!shot("air")){fail(76);return;}
                dialog->setProperty("lampName","Gold 200");
                QMetaObject::invokeMethod(dialog,"change",Q_ARG(QVariant,QVariant("knobs")),
                                          Q_ARG(QVariant,QVariant(QVariantList{0,37,100})));
                if(!QMetaObject::invokeMethod(dialog,"saveLamp")||meter.lampPreset("Gold 200")["knobs"].toList()!=QVariantList{0,37,100})fail(77);
                return;
            case 8:
                if(!back()||!at("intent")||!pick("quick")||!mix("single","panel")||!levels(10)||
                   !back()||!pick("delivery")||meter.roles().size()!=3){fail(78);return;}
                meter.change("model","PRO");
                dialog->setProperty("zh",false);
                return;
            case 9:
                if(meter.roles().size()!=6||!shot("delivery")||!back()||!at("intent")){fail(79);return;}
                if(!back()||!back()||!at("camera")||!meter.saveLamp("PRO · Slide",false)){fail(81);return;}
                dialog->setProperty("zh",true);
                return;
            case 10:{
                auto* lamps=dialog->findChild<QQuickItem*>("openLampPresets");
                if(!lamps||!lamps->isVisible()||!QMetaObject::invokeMethod(lamps,"click"))fail(82);
                return;
            }
            case 11:{
                auto* library=dialog->findChild<QObject*>("lampLibrary");
                if(!library||!library->property("visible").toBool()||!shot("lamp-library")||
                   !QMetaObject::invokeMethod(library,"close")){fail(84);return;}
                QMetaObject::invokeMethod(dialog,"openDevice");
                return;
            }
            default:
                for(auto w:QGuiApplication::allWindows()){
                    if(w->objectName()!="rgbControlWindow"||!w->isVisible())continue;
                    auto device=qobject_cast<QQuickWindow*>(w);
                    if(device&&device->grabWindow().save(out+"/studio-device.png")){
                        timer->stop();QCoreApplication::exit(0);return;
                    }
                }
                fail(80);return;
            }
        });
        timer->start(350);
        return;
    }
    if(kind=="lightfine"&&QStandardPaths::isTestModeEnabled()&&win&&QDir(out).exists()){
        QTimer::singleShot(0,qApp,[=,&meter]{
            QMetaObject::invokeMethod(win,"openLight");
            meter.change("mode","fine");
            for(auto w:QGuiApplication::allWindows())if(w->objectName()=="lightWindow")w->setProperty("step","workspace");
            QElapsedTimer elapsed;elapsed.start();
            auto wait=[&]{
                while(meter.busy()&&elapsed.elapsed()<90000){
                    QCoreApplication::processEvents(QEventLoop::AllEvents,10);
                    QThread::msleep(10);
                }
            };
            QStringList list;
            for(auto f:{"0_5_B.ARW","0_2_RGB.ARW","0_3_R.ARW","0_4_G.ARW"})list<<folder+"/"+f;
            meter.assignSet({list[0],list[1],list[2],folder+"/FUJI200_11_4_G.ARW"});
            if(meter.busy()||!meter.paths().empty()){QCoreApplication::exit(65);return;}
            meter.assignSet(list);wait();
            meter.measure(true);wait();
            auto advice=meter.advice();
            std::fprintf(stderr,"Fine MIX: %s | %s\n",meter.message().toUtf8().constData(),advice["message"].toString().toUtf8().constData());
            QTimer::singleShot(600,qApp,[=]{
                for(auto w:QGuiApplication::allWindows())if(w->objectName()=="lightWindow"){
                    if(auto* qw=qobject_cast<QQuickWindow*>(w))qw->grabWindow().save(out+"/studio-lightfine.png");
                }
                QCoreApplication::exit(advice["matrix4"].toList().size()==4?0:66);
            });
        });
        return;
    }
    if(!QStandardPaths::isTestModeEnabled() || !win || !QDir(out).exists() ||
       (kind!="light" && kind!="lighttri" && kind!="lightsim")){
        QTimer::singleShot(0,qApp,[]{QCoreApplication::exit(31);});
        return;
    }
    if(kind=="lightsim"){
        QTimer::singleShot(0,qApp,[folder]{
            try {
                verifyMonoTiffSet(QFileInfo(folder).isFile()?folder:QString());
                verifySimulatedLightBalance();
                std::fprintf(stderr,"PASS lightsim: MIX draft and direct save, AIR snapshots, repeated RGB calibration, gains, invalidation\n");
                QCoreApplication::exit(0);
            }catch(const std::exception& e){
                std::fprintf(stderr,"FAIL lightsim: %s\n",e.what());
                QCoreApplication::exit(55);
            }
        });
        return;
    }
    const bool tri=kind=="lighttri";
    const QString mode=tri?"tri":"quick";
    const QStringList roles=tri?QStringList{"R","G","B"}:QStringList{"MIX"};
    QStringList inputs;
    if(tri) {
        for(auto name:{"Flatfield_1_R.ARW","Flatfield_2_G.ARW","Flatfield_3_B.ARW"})
            inputs<<QDir(folder+"/色卡采样/三合一").filePath(name);
    }else inputs<<QDir(folder).filePath("0_2_RGB.ARW");

    enum Step {Open,WaitForWindow,Assign,Read,Snapshot};
    struct Run {
        Step step=Open;
        int index=0;
        int ticks=0;
        QPointer<QQuickWindow> window;
    };
    auto run=std::make_shared<Run>();
    auto timer=new QTimer(qApp);
    QObject::connect(timer,&QTimer::timeout,qApp,[=,&meter]{
        auto finish=[&](int code,const QString& reason) {
            timer->stop();
            std::fprintf(stderr,"Light session %s %s: %s | state=%s, message=%s\n",
                         kind.toUtf8().constData(),code?"FAIL":"PASS",reason.toUtf8().constData(),
                         meter.phase().toUtf8().constData(),meter.message().toUtf8().constData());
            QCoreApplication::exit(code);
        };
        if(++run->ticks>600){finish(32,"Timeout");return;}
        if(meter.busy())return;
        if(run->step==Open){
            for(const auto& file:inputs)if(!QFileInfo(file).isFile()){
                finish(33,"Missing: "+file);return;
            }
            if(!QMetaObject::invokeMethod(win,"openLight")){
                finish(34,"Cannot invoke openLight");return;
            }
            run->step=WaitForWindow;
            return;
        }
        if(run->step==WaitForWindow){
            for(auto* w:QGuiApplication::allWindows())
                if(w->objectName()=="lightWindow"&&w->isVisible())run->window=qobject_cast<QQuickWindow*>(w);
            if(!run->window){
                if(run->ticks>40)finish(35,"Light window did not open");
                return;
            }
            run->window->setProperty("step","workspace");
            meter.reset();meter.change("mono",false);meter.change("mode",mode);
            if(meter.roles()!=roles){finish(36,"Unexpected role list");return;}
            run->step=Assign;
            return;
        }
        if(!run->window){finish(37,"Light window closed");return;}
        if(run->step==Assign){
            int i=run->index;
            if(i && meter.paths().value(roles[i-1]).toString()!=inputs[i-1]){
                finish(38,"Assignment failed for "+roles[i-1]);return;
            }
            if(i<roles.size()){
                ++run->index;
                meter.assign(roles[i],inputs[i]);
                return;
            }
            if(tri){
                meter.measure(false);
                if(meter.busy()||meter.message().isEmpty()){
                    finish(39,"Unconfirmed RGB assignment was not blocked");return;
                }
            }
            run->step=Read;
            meter.measure(true);
            return;
        }
        if(run->step==Read){
            auto readings=meter.readings();
            for(const auto& role:roles){
                auto entry=readings.value(role).toMap();
                auto planes=entry["planes"].toList();
                if(planes.size()!=4 || entry["hash"].toString().size()!=64 ||
                   !entry["capture"].toMap()["available"].toBool()){
                    finish(40,"Missing raw planes, checksum or capture metadata for "+role);return;
                }
                QStringList labels;
                for(const auto& item:planes){
                    auto p=item.toMap();
                    if(p["count"].toDouble()<=0 || p["scanCount"].toDouble()<p["count"].toDouble() ||
                       !std::isfinite(p["mean"].toDouble()) || !std::isfinite(p["p999"].toDouble())){
                        finish(41,"Invalid metering statistics for "+role);return;
                    }
                    labels<<p["name"].toString();
                }
                if(labels!=QStringList{"R","G1","G2","B"}){finish(42,"Unexpected plane ordering");return;}
            }
            if(meter.revision()<=0||meter.shown()!=(tri?"RGB":"MIX")){
                finish(43,"Missing RAW / composite preview");return;
            }
            if(tri){
                auto extracted=meter.advice().value("extracted").toList();
                if(extracted.size()!=3){finish(44,"Missing native RGB extraction");return;}
                for(auto n:extracted)if(!(n.toDouble()>0 && std::isfinite(n.toDouble()))){
                    finish(45,"Invalid extracted value");return;
                }
                std::fprintf(stderr,"Native RGB: %.6f %.6f %.6f\n",extracted[0].toDouble(),
                             extracted[1].toDouble(),extracted[2].toDouble());
            }
            run->step=Snapshot;
            return;
        }
        if(run->step==Snapshot){
            if(!run->window->grabWindow().save(QDir(out).filePath("studio-"+kind+".png"))){
                finish(46,"Screenshot write failed");return;
            }
            auto advice=meter.advice();
            std::fprintf(stderr,"Guidance: %s\n",advice["message"].toString().toUtf8().constData());
            if(tri){
                const auto saved=meter.saved();
                meter.archive("first-fit-not-verified");
                if(meter.saved()!=saved||meter.phase()=="saved"){
                    finish(47,"Saved separated RGB without independent verification");return;
                }
            }
            auto files=meter.paths();
            auto before=meter.advice();
            QMetaObject::invokeMethod(run->window,"back");
            meter.saveDraft();
            if(run->window->property("step").toString()!=(tri?"capture":"intent")){
                finish(81,"Draft save interrupted the current step");return;
            }
            // “Continue calibration” restores an old separated RGB session.
            // Picking the color three-shot option again starts the new MIX setup.
            if(tri)run->window->setProperty("step","workspace");
            else QMetaObject::invokeMethod(run->window,"choose",Q_ARG(QVariant,QVariant(mode)));
            if(run->window->property("choosing").toBool()||meter.paths()!=files||meter.advice()!=before){
                finish(82,"Same setup lost measured data");return;
            }
            if(!meter.draftAvailable()){finish(48,"No draft");return;}
            if(tri){
                meter.reset();meter.resume();
                if(meter.paths()!=files||meter.phase()!="draft"||meter.config()["mode"]!=mode){
                    finish(49,"Draft restore failed");return;
                }
                finish(0,advice["ok"].toBool()?"Real RGB composite and draft; not verified":
                       "Real RGB composite; guidance requires a retake, not verified");
                return;
            }
            if(meter.phase()!=(advice["ok"].toBool()?"measured":"draft")||meter.verifying()){
                finish(50,"MIX changed phase or started an independent check");return;
            }
            meter.reset();meter.resume();
            if(meter.paths()!=files||meter.phase()!="draft"||meter.verifying()||meter.config()["mode"]!=mode){
                finish(49,"MIX draft restore failed");return;
            }
            finish(0,advice["ok"].toBool()?"MIX aligned, draft restored":"MIX needs a retake, draft restored");
        }
    });
    timer->start(250);
}
