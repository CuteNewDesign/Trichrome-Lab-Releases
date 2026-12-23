#pragma once
#include <QDebug>
#include <QDir>
#include <QFileInfo>
#include <QQuickItem>
#include <QEventLoop>
#include <QFile>
#include <QJsonDocument>
#include <QSettings>
#include <QTemporaryDir>
#include <QUuid>
#include <QQuickWindow>
#ifdef Q_OS_MACOS
#include <QScreen>
#include <QPixmap>
#endif
#include <QTimer>
#include <QStandardPaths>
#include <QApplication>
#include <QFontInfo>
#include <QFontDatabase>
#include <QQmlContext>
#include <cstdio>
#include <stdexcept>
#include <filesystem>
#include "../src/qt_path_utils.hpp"
#include "../src/studio.hpp"
#include "../src/studio_optics.hpp"
#ifdef Q_OS_WIN
#include <winsock2.h>
#include <qt_windows.h>
#endif
#include "input_profiles_verify.hpp"

// Real camera files or explicit synthetic DNGs. Write any exported TIFFs
// only under the verification output directory, never next to the source files.
inline void verifyStudioFlat(softloaf::trichrome::desktop::Studio& s,QQuickWindow* win,
                             const QString& out,const QString& mode,const QString& folder,const QString& ext) {
    const bool tri=mode=="flattri", white=mode=="flat" || mode=="rejectflat" || mode=="rejectwhite";
    const bool reject=mode.startsWith("reject");
    const bool batch=mode=="flatbatch";
    const auto base=folder+"/色卡采样/";
    QStringList flats,film;
    if(tri){
        // Deliberately unordered: the importer must identify R/G/B automatically.
        for(const auto* name:{"3_B","1_R","2_G"}) flats<<base+"三合一/Flatfield_"+name+ext;
        for(const auto* name:{"3_R","4_G","5_B"}) film<<folder+"/FUJI200_10_"+name+ext;
    }else{
        flats<<((reject && mode!="rejectwhite") ? base+(white?"Flatfield_White":"Flatfield_RGB")+ext
                       : folder+(white?"/0_1_W":"/0_2_RGB")+ext);
        film<<folder+(white?"/FUJI200_10_1_W":"/FUJI200_10_2_RGB")+ext;
    }
    const auto output=QDir(out).absoluteFilePath("flat-exports");
    win->resize(1490,928);
    s.set("zh",tri||white);
    s.set("kind",tri?"tri":white?"white":"mix");
    s.set("format","tiff");
    s.set("output",output);
    s.set("suffix","_flat");
    s.set("vig",true);

    enum Step { Build, Enabled, Disabled, Restored, Native, Export, Watch, Batch, PickLens, QueueChecked, CheckOutputs };
    auto* timer=new QTimer(win);
    QObject::connect(timer,&QTimer::timeout,win,[=,&s,step=Build,id=QString(),bins=QVariantList()]() mutable {
        auto require=[](bool ok,const char* message){if(!ok)throw std::runtime_error(message);};
        try {
            if(s.flatBusy()) return;
            const auto cfg=s.cfg();
            const auto profileId=cfg.value("flatProfile").toMap().value("id").toString();
            require(cfg.value("ccm").toString().isEmpty(),"unexpected CCM");
            if(step==Build){
                if(reject){
                    // Reference shots with a clipped green channel must not be used.
                    require(profileId.isEmpty() && !cfg.value("flatEnabled").toBool() &&
                            s.status().contains("G flat too bright"),"clipped green flat must be rejected");
                    timer->stop();
                    std::fprintf(stderr,"PASS %s: %s\n",qPrintable(mode),qPrintable(s.status()));
                    QCoreApplication::exit(0);
                    return;
                }
                require(!profileId.isEmpty() && cfg.value("flatEnabled").toBool(),"flat did not load");
                id=profileId;
                s.recipe("Flat test","save");
                if(mode=="selectedbatch"){
                    // Configure the middle frame, but export only its neighbours.
                    s.add({film.first(),folder+"/FUJI200_11_2_RGB"+ext,folder+"/FUJI200_12_2_RGB"+ext});
                    require(s.rows().size()==3,"need three film frames");
                    s.select(1);s.check(1,1,false);
                    step=PickLens;return;
                }
                if(batch){
                    // Only the known fixture directory: a flat plus three mixed-light frames.
                    const QStringList expected{"0_2_RGB"+ext,"FUJI200_10_2_RGB"+ext,
                                               "FUJI200_11_2_RGB"+ext,"FUJI200_12_2_RGB"+ext};
                    require(QDir(folder).entryList({"*_RGB"+ext},QDir::Files,QDir::Name)==expected,
                            "unexpected hot folder fixture");
                    s.set("include",true);s.set("auto",true);
                    s.set("hot",folder);s.set("interval",1);s.hold(true);s.watch(true);
                    step=Watch;return;
                }
                s.add(film);
                require(s.rows().size()==1,"unexpected frame count");
                step=Enabled;
                return;
            }
            if(step==PickLens){
                if(!s.revision())return;
                QString lens;
                for(const auto& choice:s.details().value("lensOptions").toList()){
                    if(choice.toMap().value("name").toString().contains("105mm F2.8 DG DN MACRO | Art 020"))
                        lens=choice.toMap().value("id").toString();
                }
                require(!lens.isEmpty(),"manual Sigma lens missing");
                s.chooseLens(s.rows()[1].toMap().value("id").toString(),lens);
                s.set("dist",false);
                auto* progress=win->findChild<QQuickItem*>("previewProgress");
                auto* image=win->findChild<QQuickItem*>("displayedPreview");
                require(!s.revision()&&s.displayRevision()>0&&s.details().isEmpty()&&
                        progress&&progress->isVisible()&&image&&!image->property("source").toUrl().isEmpty(),
                        "render pending without a loading backdrop or with stale readings");
                step=QueueChecked;return;
            }
            if(step==QueueChecked){
                if(!s.revision())return;
                require(s.details().value("match")=="manual"&&s.details().value("ca").toBool(),"manual choice not applied");
                auto* button=win->findChild<QQuickItem*>("exportSelected");
                require(button&&button->isEnabled(),"selected export disabled");
                s.hold(true);profile_test::press(button);
                require(s.remaining()==2,"selected export count");
                s.clearFlat();s.set("ca",false);s.set("dist",true);s.set("suffix","_changed");
                s.hold(false);step=CheckOutputs;return;
            }
            if(step==CheckOutputs){
                if(s.busy()||s.remaining())return;
                require(s.rows()[1].toMap().value("status")=="ready","unchecked current frame was exported");
                for(auto index:{0,2}){
                    const auto frame=s.rows()[index].toMap();
                    const auto report=frame.value("report").toString();
                    require(frame.value("status")=="done"&&!frame.contains("lensId")&&
                            report.contains("Flat")&&report.contains("CA")&&!report.contains("Dist "),
                            "selected job lost the queued flat, manual lens or switches");
                }
                timer->stop();std::fprintf(stderr,"PASS selectedbatch: manual lens + flat on two checked frames\n");
                QCoreApplication::exit(0);return;
            }
            if(step==Watch){
                if(!s.remaining())return;
                s.watch(false);
                require(s.remaining()==3 && s.rows().size()==3,"flat entered the batch");
                s.clearFlat(); // Neither this nor a later replacement may change these jobs.
                s.hold(false);step=Batch;return;
            }
            if(step==Batch){
                if(s.busy() || s.remaining())return;
                for(const auto& item:s.rows()){
                    const auto frame=item.toMap();
                    const QFileInfo dest(frame.value("output").toString());
                    require(frame.value("status")=="done" && frame.value("report").toString().contains("Flat")
                            && dest.size()>0 && dest.absolutePath()==output && dest.fileName().startsWith("FUJI200_"),
                            "hot folder flat export failed");
                }
                timer->stop();
                std::fprintf(stderr,"PASS flatbatch: 3 TIFFs, reference excluded, queued gains preserved\n");
                QCoreApplication::exit(0);return;
            }
            const auto row=s.rows().first().toMap();
            if(step==Export){
                if(s.busy() || s.remaining()) return;
                const QFileInfo dest(row.value("output").toString());
                require(row.value("status")=="done" && dest.size()>0 &&
                        dest.absolutePath()==output && dest.fileName().startsWith("FUJI200_10_3_R_flat") &&
                        dest.suffix()=="tif","queued TIFF output");
                require(row.value("report").toString().contains("Flat"),"queued flat was lost");
            }else{
                require(row.value("warning").toString().isEmpty(),"preview rejected");
                if(!s.revision()) return;
                const auto d=s.details();
                const bool flat=step==Enabled || step==Restored;
                require(profileId==id && cfg.value("flatEnabled").toBool()==(step!=Disabled),
                        "profile selection or switch lost");
                require(d.value("flatSource")==(flat?"independent":"none") &&
                        d.value("flat").toBool()==flat && d.value("vig").toBool()==(step==Disabled),
                        "flat / vignette exclusion");
                require(d.value("dist").toBool()==(step!=Native) && d.value("ca").toBool()==(step!=Native),
                        "unexpected optics state");
                const auto after=d.value("after").toList();
                require(after.size()==1024,"missing preview histogram");
                if(step==Enabled){
                    require(win->grabWindow().save(out+"/studio-"+mode+".png"),"screenshot");
                    bins=after;
                    s.set("flatEnabled",false);
                    step=Disabled;
                    return;
                }
                if(step==Disabled){
                    require(after!=bins,"flat switch did not change preview");
                    s.clearFlat();
                    require(s.cfg().value("flatProfile").toMap().isEmpty(),"clear failed");
                    s.recipe("Flat test","load");
                    step=Restored;
                    return;
                }
                if(step==Restored){
                    require(after==bins,"flat recipe did not restore preview");
                    if(tri){
                        s.set("format","dng_dcp");
                        step=Native;
                        return;
                    }
                }
                if(step==Native){
                    s.set("format","tiff");
                    s.hold(true);
                    s.enqueue("all");
                    require(s.remaining()==1 && s.paused(),"paused queue");
                    s.set("flatEnabled",false);
                    s.set("suffix","_changed");
                    s.hold(false);
                    step=Export;
                    return;
                }
            }
            timer->stop();
            std::fprintf(stderr,"PASS %s: standalone flat, lens exclusion, recipe, %s\n",
                         qPrintable(mode),tri?"native bypass + queued TIFF":white?"white light":"mixed RGB");
            QCoreApplication::exit(0);
        } catch(const std::exception& e) {
            timer->stop();
            std::fprintf(stderr,"FAIL %s step %d: %s | %s | %s\n",qPrintable(mode),int(step),
                         e.what(),qPrintable(s.info()),qPrintable(s.status()));
            QCoreApplication::exit(96);
        }
    });
    QTimer::singleShot(180000,timer,[=]{
        std::fprintf(stderr,"Timeout: %s verification\n",qPrintable(mode));
        QCoreApplication::exit(97);
    });
    s.loadFlat(flats,{});
    timer->start(450);
}

// Exercise the real title bar and the normal close guard, without exporting a frame.
inline void verifyStudioTitlebar(softloaf::trichrome::desktop::Studio& s,QQuickWindow* win,
                                 const QString& out,const QString& pendingRaw){
    qApp->setQuitOnLastWindowClosed(false); // A missed close guard must not exit successfully.
    s.set("kind","tri");s.set("zh",true);
    auto* timer=new QTimer(win);
    QObject::connect(timer,&QTimer::timeout,win,[=,&s,step=-1]()mutable{
        auto require=[](bool ok,const char* why){if(!ok)throw std::runtime_error(why);};
        auto item=[&](const char* name){
            auto* i=win->findChild<QQuickItem*>(name);
            require(i&&i->isVisible()&&i->isEnabled(),name);
            return i;
        };
        auto click=[&](const char* name){require(QMetaObject::invokeMethod(item(name),"click"),name);};
        auto shot=[&](QString name){
            const auto path=out+"/studio-titlebar-"+name+".png";
#ifdef Q_OS_MACOS
            // QQuickWindow alone omits the AppKit traffic lights. Limit the
            // capture to the specific verification window, never the desktop.
            if(QGuiApplication::platformName()=="cocoa" && win->screen()){
                const auto image=win->screen()->grabWindow(win->winId(),0,0,win->width(),win->height());
                if(!image.isNull()){require(image.save(path),"native screenshot");return;}
            }
#endif
            const auto image=win->grabWindow();
            require(image.save(path),"screenshot");
#ifdef Q_OS_WIN
            // The caption buttons have opaque backgrounds. The last title pixel
            // must match the separator in the blank part of the bar, even at 150%.
            const auto* bar=item("studioTitleBar");
            const auto scale=image.width()/qreal(win->width());
            const auto y=qRound(bar->height()*scale)-1;
            const auto divider=image.pixel(image.width()/2,y);
            require(divider!=image.pixel(image.width()/2,y-qRound(3*scale)), "missing title divider");
            for(auto name:{"minimizeButton","maximizeButton","closeButton"}){
                auto* button=item(name);
                const auto x=button->mapToScene(button->boundingRect().center()).x();
                require(image.pixel(qRound(x*scale),y)==divider,"window button obscures title divider");
            }
#endif
        };
        try{
            auto* dialog=win->findChild<QObject*>("studioConfirm");
            require(dialog&&win->isVisible(),"window or close dialog missing");
#ifdef Q_OS_WIN
            // Query the native boundary, which does not appear in grabWindow().
            if((step==-1||step==0||step==4||step==5||step==7)&&QGuiApplication::platformName()=="windows"){
                auto h=reinterpret_cast<HWND>(win->winId());
                RECT r{};
                require(GetWindowRect(h,&r),"window bounds");
                auto region=CreateRectRgn(0,0,0,0);
                require(region!=nullptr,"window region");
                const int kind=GetWindowRgn(h,region);
                const int x=r.right-r.left-1,y=r.bottom-r.top-1;
                const auto dpr=win->devicePixelRatio();
                const int diameter=qRound(10*dpr);
                const auto expected=CreateRoundRectRgn(0,0,x+2,y+2,diameter,diameter);
                const bool round=kind==COMPLEXREGION&&expected&&EqualRgn(region,expected)&&
                    !PtInRegion(region,0,0)&&!PtInRegion(region,x,0)&&
                    !PtInRegion(region,0,y)&&!PtInRegion(region,x,y)&&
                    PtInRegion(region,x/2,0)&&PtInRegion(region,x,y/2);
                if(expected)DeleteObject(expected);
                DeleteObject(region);
                std::fprintf(stderr,"titlebar check %d: state=%d zoomed=%d region=%d R5=%d dpr=%.2f diameter=%d\n",
                             step,int(win->windowState()),int(IsZoomed(h)),kind,int(round),dpr,diameter);
                require(step==4?kind==ERROR:round,"window corner clipping");
            }
#endif
            // Resizing first would hide a missing initial native clip.
            if(step==-1){win->resize(1000,620);++step;return;}
            if(step<2){
#ifdef Q_OS_MACOS
                if(QGuiApplication::platformName()=="cocoa"){
                    const auto inset=win->property("nativeTitleInset").toReal();
                    const auto mid=win->property("nativeTitleHeight").toReal()/2;
                    auto* brand=item("studioBrand");
                    const auto bounds=brand->mapRectToItem(nullptr,brand->boundingRect());
                    require(inset>0 && bounds.left()>=inset+15 &&
                            qAbs(bounds.center().y()-mid)<=1,"AppKit button clearance and alignment");
                    if(win->metaObject()->indexOfProperty("topPadding")>=0)
                        require(qAbs(win->property("topPadding").toReal())<=1,"duplicate title padding");
                }
#endif
                auto rect=[&](const char* name){auto* i=item(name);return i->mapRectToItem(nullptr,i->boundingRect());};
                auto bar=rect("studioTitleBar"),drag=rect("titleDragArea");
                require(win->size()==QSize(1000,620)&&qAbs(bar.top())<=1&&
                        bar.contains(drag)&&drag.contains(rect("studioBrand"))&&drag.contains(bar.center()),"title drag area");
                auto* shelf=win->findChild<QQuickItem*>("filmShelf");
                require(shelf&&!shelf->isVisible(),"film shelf visible without images");
                require(item("aboutButton")->property("text").toString()==(step?"About":"关于"),"language");
                const auto english=rect("languageEnglish"),about=rect("aboutButton");
                const QRectF footer(0,win->height()-50,win->width(),50);
                require(footer.contains(english)&&footer.contains(about)&&
                        english.right()<=about.left()&&qAbs(english.center().y()-about.center().y())<=1&&
                        win->width()-about.right()<=32,"About must follow English at right of footer");
                auto right=drag.right();
                QStringList controls;
                if(item("studioTitleBar")->property("showLightTools").toBool()){
                    controls<<"lightShortcut"<<"deviceShortcut";
                }else{
                    item("lightFallback");
                    item("deviceFallback");
                }
#ifdef Q_OS_WIN
                controls<<"minimizeButton"<<"maximizeButton"<<"closeButton";
#endif
                for(const auto& name:controls){
                    auto r=rect(qPrintable(name));
                    require(!r.isEmpty()&&r.left()>=right-0.5&&bar.adjusted(-1,-1,1,1).contains(r),"button overlap");
                    right=r.right();
                }
#ifdef Q_OS_WIN
                if(QGuiApplication::platformName()=="windows"){
                    auto h=reinterpret_cast<HWND>(win->winId());
                    RECT frame{};POINT origin{};
                    require(GetWindowRect(h,&frame)&&ClientToScreen(h,&origin)&&
                            qAbs(origin.y-frame.top)<=1,"duplicate native caption");
                    auto hit=[&](int x,int y){
                        return SendMessageW(h,WM_NCHITTEST,0,MAKELPARAM(x,y));
                    };
                    require(hit(frame.left+1,frame.top+1)==HTTOPLEFT&&
                            hit(frame.right-2,frame.bottom-2)==HTBOTTOMRIGHT&&
                            hit(frame.left+1,frame.top+100)==HTLEFT,"resize borders");
                }
#endif
                shot(step?"en":"zh");
                if(!step)click("languageEnglish");else click("aboutButton");
            }else if(step==2){
                QWindow* about=nullptr;
                for(auto* w:QGuiApplication::allWindows())if(w->objectName()=="aboutWindow")about=w;
                require(about&&about->isVisible()&&about->close(),"About window");
            }else if(step==3||step==4){
                if(step==4){
                    require(win->windowState()==Qt::WindowMaximized,"maximize");
#ifdef Q_OS_WIN
                    require(item("maximizeButton")->property("glyph")=="restore","restore icon");
                    if(QGuiApplication::platformName()=="windows"){
                        auto h=reinterpret_cast<HWND>(win->winId());
                        MONITORINFO m{sizeof(MONITORINFO)};RECT r{};POINT p{};
                        require(GetMonitorInfoW(MonitorFromWindow(h,MONITOR_DEFAULTTONEAREST),&m)&&
                                GetClientRect(h,&r)&&ClientToScreen(h,&p)&&
                                qAbs(p.x-m.rcWork.left)<=2&&qAbs(p.y-m.rcWork.top)<=2&&
                                qAbs(p.x+r.right-m.rcWork.right)<=2&&qAbs(p.y+r.bottom-m.rcWork.bottom)<=2,
                                "maximized work area");
                    }
#endif
                }
#ifdef Q_OS_WIN
                click("maximizeButton");
#else
                if(step==3)win->showMaximized();else win->showNormal();
#endif
            }else if(step==5){
                require(win->windowState()==Qt::WindowNoState&&win->size()==QSize(1000,620),"restore");
#ifdef Q_OS_WIN
                click("minimizeButton");
#else
                win->showMinimized();
#endif
            }else if(step==6){
                require(win->windowState()==Qt::WindowMinimized,"minimize");
                win->showNormal();
            }else if(step==7){
                require(win->windowState()==Qt::WindowNoState,"unminimize");
                s.add({pendingRaw});
                require(s.waiting()==1,"pending RAW fixture");
#ifdef Q_OS_WIN
                click("closeButton");
#else
                win->close();
#endif
            }else if(step==8){
                require(dialog->property("visible").toBool()&&win->property("action")=="close","close guard");
                shot("confirm");click("studioCancel");
            }else{
                require(!dialog->property("visible").toBool()&&!win->property("finishing").toBool()&&
                        s.waiting()==1,"cancel must keep pending RAW");
                timer->stop();QCoreApplication::exit(0);
            }
            ++step;
        }catch(const std::exception& e){
            std::fprintf(stderr,"FAIL titlebar %d: %s\n",step,e.what());
            timer->stop();QCoreApplication::exit(98);
        }
    });
    timer->start(450);
    QTimer::singleShot(20000,qApp,[]{std::fprintf(stderr,"FAIL titlebar timeout\n");QCoreApplication::exit(99);});
}

// Navigate the actual filtered filmstrip, preserving its export check marks.
inline void verifyStudioFilmNav(softloaf::trichrome::desktop::Studio& s,QQuickWindow* win,
                                const QString& out,const QStringList& film){
    s.set("kind","white");s.set("zh",true);
    win->resize(1490,928);
    s.add(film);
    auto* timer=new QTimer(win);
    QObject::connect(timer,&QTimer::timeout,win,[=,&s,step=0]()mutable{
        auto require=[](bool ok,const char* why){if(!ok)throw std::runtime_error(why);};
        try{
            const auto rows=s.rows();
            auto item=[&](const char* name){
                auto* i=win->findChild<QQuickItem*>(name);
                require(i&&i->isVisible(),name);
                return i;
            };
            auto closeImage=[&]{
                auto* button=item("closeFrame");
                require(button->isEnabled(),"close current image");
                if(step==6){
                    auto* shortcut=win->findChild<QObject*>("closeImageShortcut");
                    require(shortcut&&shortcut->property("sequence").toString()=="Ctrl+W"&&
                            !shortcut->property("autoRepeat").toBool()&&
                            QMetaObject::invokeMethod(shortcut,"activated"),"close shortcut");
                }else profile_test::press(button);
            };
            if(step>=6){
                require(win->isVisible(),"closing an image closed the application");
                if(step==8){
                    require(rows.isEmpty()&&s.current()==-1&&!s.revision()&&s.details().isEmpty(),"last image not cleared");
                    s.add({film[1]});
                }else{
                    const int expected=step==6?2:1;
                    require(rows.size()==expected&&s.current()==0,"wrong selection after close");
                    if(!s.revision())return;
                    const auto name=QFileInfo(film[step==6?0:1]).fileName();
                    require(item("fileCaption")->property("text")==name,"stale image after close");
                    if(step==9){
                        win->setProperty("stripOn",true);
                        win->setProperty("filter",QStringLiteral("all"));
                        win->resize(1490,928);
                        ++step;
                        return;
                    }
                    if(step==10){
                        item("filmActions");
                        auto* selected=win->findChild<QQuickItem*>("filmSelectionCount");
                        require(selected&&!selected->isVisible()&&item("frameCounter")->property("text")=="01 / 01",
                                "duplicate counter on a single image");
                        require(win->grabWindow().save(out+"/studio-filmnav-single.png"),"single screenshot");
                        timer->stop();QCoreApplication::exit(0);return;
                    }
                    require(rows.first().toMap()["checked"].toBool()==(step==6),"close changed export check");
                    closeImage();
                }
                ++step;
                return;
            }
            require(rows.size()==3,"need three white RAWs");
            if(!s.revision()||!rows.last().toMap()["thumb"].toInt())return;
            auto* prev=item("previousFrame");
            auto* next=item("nextFrame");
            auto* count=item("frameCounter");
            auto* group=item("frameGroup");
            auto* caption=item("fileCaption");
            const auto bounds=[](QQuickItem* i){return i->mapRectToItem(nullptr,i->boundingRect());};
            const auto shelf=bounds(item("filmShelf"));
            const auto inputs=bounds(item("captureHeading"));
            for(auto name:{"appendFiles","appendFolder"}){
                const auto r=profile_test::visibleBounds(item(name));
                require(r.bottom()<=inputs.top()&&!shelf.intersects(r),"imports not pinned above capture mode");
            }
            require(shelf.contains(bounds(group))&&bounds(caption).width()>40&&
                    bounds(caption).right()<=bounds(prev).left()&&bounds(prev).right()<=bounds(count).left()&&
                    bounds(count).right()<=bounds(next).left()&&
                    bounds(next).right()<=bounds(item("closeFrame")).left(),"navigation layout");
            if(step<4){
                const auto actions=bounds(item("filmActions")),thumbs=bounds(item("filmThumbnails"));
                auto* selected=item("filmSelectionCount");
                require(selected->property("text").toString()==(step<2?"已选 3 张":"已选 2 张")&&
                        !selected->property("truncated").toBool(),"selection count or width");
                require(shelf.contains(actions)&&!actions.intersects(bounds(group))&&
                        bounds(group).bottom()<=thumbs.top()&&actions.bottom()<=thumbs.top(),"film toolbar overlap");
            }else require(!win->property("stripOn").toBool(),"folded navigation");
            const int current[]={0,1,1,2,0,2};
            const QStringList counters{"01 / 03","02 / 03","— / 02","02 / 02","01 / 02","02 / 02"};
            require(s.current()==current[step]&&caption->property("text")==rows[current[step]].toMap()["name"]&&
                    count->property("text").toString()==counters.at(step),"file or counter");
            require(prev->isEnabled()==(s.current()>0)&&next->isEnabled()==(s.current()<2),"navigation limits");
            for(int i=0;i<3;++i)
                require(rows[i].toMap()["checked"].toBool()==(step<2||i!=1),"export checks changed");
            if(step==0||step==3){
                const auto name=step==0?"/studio-filmnav.png":"/studio-filmnav-filtered.png";
                require(win->grabWindow().save(out+name),"screenshot");
            }
            if(step==1){
                s.check(1,1,false);
                win->setProperty("filter",QStringLiteral("checked"));
                win->resize(1000,620);
            }else if(step==5){
                closeImage();
            }else {
                require(QMetaObject::invokeMethod(step==3?prev:next,"click"),"navigation click");
                require(s.revision()>0&&s.displayRevision()==s.revision()&&!s.details().isEmpty(),
                        "warm neighbour navigation did not use display cache");
            }
            if(step==3) require(QMetaObject::invokeMethod(item("filmGrip"),"click"),"fold filmstrip");
            ++step;
        }catch(const std::exception& e){
            std::fprintf(stderr,"FAIL filmnav %d: %s\n",step,e.what());
            timer->stop();QCoreApplication::exit(96);
        }
    });
    timer->start(350);
    QTimer::singleShot(60000,qApp,[]{std::fprintf(stderr,"FAIL filmnav timeout\n");QCoreApplication::exit(97);});
}

// No photos or device needed. Rename only this test's temporary directory
// to simulate losing a removable drive between hot-folder polls.
inline int verifyMacStudio(const QString& out) {
    using namespace softloaf::trichrome::desktop;
    const auto fail=[](const char* reason){ qCritical("Studio mac: %s",reason); return 10; };
    QTemporaryDir temp(QDir(out).absoluteFilePath("studio-mac-XXXXXX"));
    if(!temp.isValid())return fail("temporary directory");
    if(QSettings().format()!=QSettings::IniFormat ||
       !QSettings().fileName().startsWith(qEnvironmentVariable("TRICHROME_TEST_STATE")+"/"))
        return fail("settings isolation");
    const QString input=temp.filePath("原片 #1 %20");
    const QString alias=temp.filePath("alias");
    const QString offline=temp.filePath("unmounted");
    const QString state=temp.filePath("state");
    const QString source=input+"/测试_R.ARW";
    if(!QDir().mkdir(input))return fail("input directory");
    std::error_code error;
    std::filesystem::create_directory_symlink(PathFromQString(input),PathFromQString(alias),error);
    if(error)return fail("directory symlink");
    QFile file(source);
    if(!file.open(QIODevice::WriteOnly)||file.write("test")!=4)return fail("test exposure");
    file.close();
    TrichromeImageProvider images;
    Studio watcher(&images,state);
    watcher.set("interval",1);
    watcher.set("hot",QUrl::fromLocalFile(input).toString(QUrl::FullyEncoded));
    watcher.set("output",alias);
    watcher.watch(true);
    if(watcher.watching())return fail("aliased input and output accepted");
    watcher.set("output","");
    watcher.add({QUrl::fromLocalFile(source).toString(QUrl::FullyEncoded)});
    if(watcher.waiting()!=1||watcher.remaining())return fail("incomplete group");
    watcher.watch(true);
    if(!watcher.watching()||!QDir().rename(input,offline))return fail("monitor setup");
    auto waitForChange=[&]{
        QEventLoop loop;
        QTimer timeout;
        timeout.setSingleShot(true);
        QObject::connect(&timeout,&QTimer::timeout,&loop,&QEventLoop::quit);
        QObject::connect(&watcher,&Studio::changed,&loop,&QEventLoop::quit);
        timeout.start(4000);
        loop.exec();
        return timeout.isActive();
    };
    if(!waitForChange()||!watcher.watching()||!watcher.status().contains("offline"))
        return fail("monitor did not wait for volume");
    {
        Studio restored(&images,state);
        if(restored.waiting()!=1||restored.watching())return fail("restore while offline");
    }
    if(!QDir().rename(offline,input)||!waitForChange()||!watcher.watching()||
       !watcher.status().isEmpty()||watcher.waiting()!=1||watcher.remaining())
        return fail("reconnect and restart stability check");
    watcher.watch(false);
    return 0;
}

// Developer-only functional harness. Operates only on a separate test state.
inline void verifyImportAlerts(softloaf::trichrome::desktop::Studio& s, QQuickWindow* win,
                               const QString& out, const QString& white) {
    const auto empty = out + "/empty";
    s.set("zh",true);
    s.set("kind","white");
    win->resize(1150,760);
    auto* timer = new QTimer(win);
    QObject::connect(timer, &QTimer::timeout, win, [=,&s,step=0]() mutable {
        auto check=[](bool ok,const char* why){if(!ok)throw std::runtime_error(why);};
        try {
            QQuickItem* guide = nullptr;
            for(auto* i : win->findChildren<QQuickItem*>("errorGuide"))
                if(i->window()==win)guide=i;
            check(guide, "missing main guide");
            auto active=[&]{return guide->property("active").toBool();};
            if(step==0){
                check(!active() && QDir().mkpath(empty),"expected quiet launch");
                check(QCoreApplication::applicationName()=="Trichrome Lab" &&
                      QGuiApplication::applicationDisplayName()=="Trichrome Lab "+QCoreApplication::applicationVersion(),
                      "unexpected release name");
#ifdef Q_OS_WIN
                const auto expected = QFontDatabase::hasFamily("Microsoft YaHei UI")
                    ? QStringLiteral("Microsoft YaHei UI") : QApplication::font().family();
                for(auto name:{"appendFiles","captureHeading","exportSelected"}){
                    auto* item=win->findChild<QQuickItem*>(name);
                    check(item,"missing font probe");
                    const auto font=item->property("font").value<QFont>();
                    const auto family=QFontInfo(font).family();
                    std::fprintf(stderr,"Windows UI font %s: %s\n",name,qPrintable(family));
                    check(font.family()==expected && family==QFontInfo(QFont(expected)).family(),"unexpected Windows font");
                }
#endif
                s.add({empty});
            }else if(step==1 || step==2){
                auto* banner=guide->findChild<QQuickItem*>("errorBanner");
                auto* target=guide->property("subject").value<QQuickItem*>();
                check(active() && banner && banner->isVisible() && target &&
                      target->objectName()=="appendFolder","empty folder not highlighted");
                const auto rect=banner->mapRectToScene(banner->boundingRect());
                check(QRectF(0,0,win->width(),win->height()).contains(rect) &&
                      !rect.intersects(target->mapRectToScene(target->boundingRect())),"banner obscures recovery");
                const auto text=guide->property("message").toString();
                check(text.contains("RAW") && (step==1)==text.contains(QStringLiteral("未找到")),"wrong alert language");
                check(win->grabWindow().save(out+(step==1?"/studio-import-alert.png":"/studio-import-alert-en.png")),"alert screenshot");
                if(step==1){
                    auto* button=guide->findChild<QQuickItem*>("dismissError");
                    check(button && QMetaObject::invokeMethod(button,"click") && !active(),"dismiss error");
                    s.add({empty});
                    check(active(),"same error did not reappear");
                    s.set("zh",false);
                    win->resize(1000,620);
                    s.add({empty});
                }else{
                    s.set("zh",true);
                    s.set("kind","tri");s.set("auto",false);
                    const auto mix=QFileInfo(white).dir().filePath("Synthetic_10_2_RGB.dng");
                    QStringList files;
                    for(int i=10;i<=12;++i){
                        const auto path=empty+QString("/FUJI200_%1_2_RGB.dng").arg(i);
                        check(QFile::copy(mix,path),"copy mixed RAW sample");
                        files<<path;
                    }
                    s.add(files);
                }
            }else if(step==3){
                auto* target=guide->property("subject").value<QQuickItem*>();
                check(active()&&target&&target->objectName()=="captureMode"&&target->isEnabled()&&
                      guide->property("nextStep").toString().contains(QStringLiteral("RGB 混光"))&&
                      s.rows().isEmpty()&&!s.waiting()&&!s.remaining(),"three mixed RAWs must not form an RGB group");
                check(win->grabWindow().save(out+"/studio-mode-alert.png"),"capture mode screenshot");
                s.set("kind","mix");
                check(!active()&&s.cfg().value("kind")=="mix","mode switch should clear notice");
                s.set("kind","tri");s.set("zh",false);
                s.add({empty});
                check(active()&&guide->property("nextStep").toString().contains("Mixed RGB")&&!s.waiting(),
                      "mixed folder must explain the correct mode");
                const auto dir=QFileInfo(white).dir();
                s.add({dir.filePath("Synthetic_10_3_R.dng")});
                check(active()&&s.waiting()==1&&guide->property("message").toString().contains("unpaired"),
                      "incomplete group should be retained");
                s.add({dir.filePath("Synthetic_10_4_G.dng"),dir.filePath("Synthetic_10_5_B.dng")});
                check(!active()&&!s.waiting()&&s.rows().size()==1,"add missing channels");
                s.clear(-1);
                for(const auto& name:QStringList{"Synthetic_10_3_R.dng","Synthetic_10_4_G.dng","Synthetic_10_5_B.dng"})
                    check(QFile::copy(dir.filePath(name),empty+"/"+name),"copy RGB channel");
                s.add({empty});
                check(active()&&!s.waiting()&&s.rows().size()==1&&
                      guide->property("message").toString().contains("imported: 1")&&
                      guide->property("message").toString().contains("skipped: 3"),"mixed folder must keep valid groups");
                for(const auto& kind:QStringList{"white","mix"}){
                    s.clear(-1);s.set("kind",kind);
                    s.add({QUrl::fromLocalFile(empty).toString(QUrl::FullyEncoded)});
                    check(!active()&&!s.waiting()&&s.rows().size()==6,"single-shot folder filtered by name");
                    for(const auto& row:s.rows())
                        check(row.toMap()["kind"]==kind&&row.toMap()["files"].toStringList().size()==1,
                              "single-shot import changed mode or grouped frames");
                }
                s.clear(-1);s.set("kind","white");s.set("zh",true);
                const auto bad=empty+"/broken_RGB.ARW";
                QFile invalid(bad);
                check(invalid.open(QIODevice::WriteOnly|QIODevice::NewOnly)&&invalid.write("not a RAW")>0,"bad RAW fixture");
                invalid.close();
                s.add({bad});
            }else if(step==4){
                check(s.rows().size()==1,"bad RAW silently skipped by name");
                if(s.info().isEmpty()&&!s.revision())return;
                check(!s.revision()&&active()&&guide->property("message").toString().contains("broken_RGB.ARW")
                      &&!s.rows().first().toMap()["warning"].toString().isEmpty(),"missing decode error");
                check(win->grabWindow().save(out+"/studio-decode-alert.png"),"decode alert screenshot");
                s.clear(-1);
                s.add({QUrl::fromLocalFile(empty+"/FUJI200_10_2_RGB.dng").toString(QUrl::FullyEncoded)});
            }else if(step==5){
                if(!s.revision()&&s.info().isEmpty())return;
                check(s.revision(),"white mode did not preview RGB-named file");
                check(!active() && s.rows().size()==1,"import should clear prior error");
                s.startTether(empty + "/missing");
                const auto* target=guide->property("subject").value<QQuickItem*>();
                check(active()&&target&&target->objectName()=="watchChoose","wrong tether error target");
                // Show without openWindow(): do not initiate any device scan.
                s.set("zh",true);
                for(auto* w:QGuiApplication::allWindows())
                    if(w->objectName()=="rgbControlWindow")w->show();
                auto* ctl=qmlContext(win)->contextProperty("rgbLightController").value<QObject*>();
                check(ctl&&QMetaObject::invokeMethod(ctl,"saveSoftwarePreset",Q_ARG(QString,QString())),
                      "missing software preset controller");
            }else{
                QQuickWindow* device=nullptr;
                for(auto* w:QGuiApplication::allWindows())
                    if(w->objectName()=="rgbControlWindow")device=qobject_cast<QQuickWindow*>(w);
                auto* hint=device?device->findChild<QQuickItem*>("errorGuide"):nullptr;
                auto* field=hint?hint->property("subject").value<QQuickItem*>():nullptr;
                check(field&&field->objectName()=="devicePresetName"&&!hint->property("active").toBool(),
                      "expected a preset name highlight without a second banner");
                check(device->grabWindow().save(out+"/studio-device-alert.png"),"device screenshot");
                timer->stop();QCoreApplication::exit(0);
            }
            ++step;
        }catch(const std::exception& e){
            std::fprintf(stderr,"FAIL alerts %d: %s\n",step,e.what());
            QCoreApplication::exit(3);
        }
    });
    timer->start(420);
}

// Drive the actual preview toolbar. The Python harness independently reads
// 16-bit pixels from the exports and checks the resulting coordinate mapping.
// Deliver through the window, so a neighbouring control stealing a drag
// (in particular, the filmstrip grip below the image) fails the check.
inline void framePointer(QQuickWindow* win,QEvent::Type type,QPointF p,quint64 stamp) {
    QMouseEvent event(type,p,win->mapToGlobal(p),
                      type==QEvent::MouseMove?Qt::NoButton:Qt::LeftButton,
                      type==QEvent::MouseButtonRelease?Qt::NoButton:Qt::LeftButton,Qt::NoModifier);
    event.setTimestamp(stamp);
    QCoreApplication::sendEvent(win,&event);
}
inline void checkCropEdges(QQuickItem* overlay) {
    using profile_test::require;
    auto* win=overlay->window();
    const auto r=profile_test::visibleBounds(overlay);
    const double w=r.width(),h=r.height();
    const QRectF full(0,0,1,1);
    quint64 stamp=10000;
    auto drag=[&](QPointF p,QPointF delta,QRectF expected,const char* reason){
        overlay->setProperty("selection",full);
        p+=r.topLeft();
        framePointer(win,QEvent::MouseButtonPress,p,stamp);
        framePointer(win,QEvent::MouseMove,p+delta,stamp+50);
        framePointer(win,QEvent::MouseButtonRelease,p+delta,stamp+100);
        stamp+=1000;
        const auto actual=overlay->property("selection").toRectF();
        require(qAbs(actual.left()-expected.left())*w<1.5&&qAbs(actual.right()-expected.right())*w<1.5&&
                qAbs(actual.top()-expected.top())*h<1.5&&qAbs(actual.bottom()-expected.bottom())*h<1.5,reason);
    };
    drag({w*.24,h+5},{0,-32},{0,0,1,1-32/h},"bottom edge outside");
    drag({w*.77,h-2},{0,-32},{0,0,1,1-32/h},"bottom edge inside");
    drag({w*.72,-5},{0,32},{0,32/h,1,1-32/h},"top edge");
    drag({-5,h*.31},{32,0},{32/w,0,1-32/w,1},"left edge");
    drag({w+5,h*.65},{-32,0},{0,0,1-32/w,1},"right edge");
    drag({w+3,h+3},{-32,-32},{0,0,1-32/w,1-32/h},"bottom right corner");
    overlay->setProperty("selection",full);
}

inline void verifyFrameGeometry(softloaf::trichrome::desktop::Studio& s, QQuickWindow* win,
                                const QString& out, const QString& folder) {
    using profile_test::require;
    win->resize(1360,840);
    s.set("zh",true);s.set("auto",false);s.set("kind","white");
    s.set("output",out);s.set("suffix","_base");s.set("zip",false);
    s.add({folder+"/Synthetic_10_1_W.dng",folder+"/Synthetic_11_1_W.dng"});
    auto* timer=new QTimer(win);
    QObject::connect(timer,&QTimer::timeout,win,[=,&s,step=0]() mutable {
        if(s.busy()||(!s.paused()&&s.remaining()))return;
        auto row=[&](int i){return s.rows().value(i).toMap();};
        auto item=[&](const char* name){
            auto* control=win->findChild<QQuickItem*>(name);
            require(control&&control->isVisible()&&control->isEnabled(),name);
            return control;
        };
        auto press=[&](const char* name){profile_test::press(item(name));};
        try{
            for(const auto& entry:s.rows())
                require(entry.toMap().value("status")!="error",qPrintable(s.status()));
            if(!s.revision()){
                require(s.info().isEmpty(),qPrintable(s.info()));
                return;
            }
            switch(step){
            case 0:
                require(s.rows().size()==2&&s.current()==0,"two white frames");
                require(win->grabWindow().save(out+"/studio-geometry.png"),"toolbar screenshot");
                s.enqueue("selected");
                break;
            case 1: press("rotateRight");break;
            case 2: press("cropFrame");break;
            case 3:
                checkCropEdges(item("frameCropOverlay"));
                require(item("frameCropOverlay")->setProperty("selection",QRectF(.125,.125,.5,.5)),
                        "set crop overlay");
                break;
            case 4:
                require(win->grabWindow().save(out+"/studio-crop.png"),"crop screenshot");
                press("applyCrop");
                break;
            case 5: press("flipHorizontal");break;
            case 6: require(s.cropFrame(.25,.125,.5,.75),"nested crop");break;
            case 7:{
                const auto size=item("displayedPreview")->property("sourceSize").toSize();
                require(size.width()>0&&size.width()*9==size.height()*4,"preview aspect after nested crop");
                require(!row(1).contains("geometry"),"edit leaked into second frame");
                s.select(1);
                break;
            }
            case 8: press("flipVertical");break;
            case 9:{
                s.set("suffix","_edit");s.hold(true);s.enqueue("selected");
                require(s.remaining()==2,"paused batch");
                // Use the same Unicode path as Studio; the Windows environment can lose non-ASCII characters.
                QFile state(qApp->property("studioStatePath").toString()+"/studio05.json");
                require(state.open(QIODevice::ReadOnly),"open paused session");
                const auto jobs=QJsonDocument::fromJson(state.readAll()).toVariant().toMap().value("jobs").toList();
                require(jobs.size()==2,"saved batch");
                for(int i=0;i<2;++i){
                    const auto saved=jobs[i].toMap().value("row").toMap();
                    require(saved.contains("geometry")&&saved.value("geometry")==row(i).value("geometry"),
                            "queue lost per-frame edits");
                }
                press("resetFrame");
                require(!row(1).contains("geometry")&&row(0).contains("geometry"),"per-frame reset");
                s.hold(false);
                break;
            }
            case 10:
                s.clear(-1);s.set("kind","tri");s.set("format","dng");s.set("suffix","_base");
                s.add({folder+"/Synthetic_10_3_R.dng",folder+"/Synthetic_10_4_G.dng",folder+"/Synthetic_10_5_B.dng"});
                break;
            case 11: s.enqueue("current");break;
            case 12: press("rotateLeft");break;
            case 13: require(s.cropFrame(.25,.125,.625,.5),"DNG crop");break;
            case 14: s.set("suffix","_edit");s.enqueue("current");break;
            default:
                timer->stop();
                QCoreApplication::exit(0);
                return;
            }
            ++step;
        }catch(const std::exception& e){
            std::fprintf(stderr,"FAIL geometry step %d: %s\n",step,e.what());
            timer->stop();QCoreApplication::exit(3);
        }
    });
    timer->start(200);
    QTimer::singleShot(90000,win,[]{QCoreApplication::exit(4);});
}

// Four pictures on a fixed copy stand. Check both ways of syncing, including
// overwriting a different edit on a target without changing the source frame.
inline void verifyRollGeometry(softloaf::trichrome::desktop::Studio& s, QQuickWindow* win,
                               const QString& out, const QString& folder) {
    using profile_test::require;
    win->resize(1360,840);
    s.set("zh",true);s.set("auto",false);s.set("kind","white");
    s.set("output",out);s.set("suffix","_base");s.set("zip",false);
    s.add({folder+"/Synthetic_10_1_W.dng",folder+"/Synthetic_11_1_W.dng",
           folder+"/Synthetic_12_1_W.dng",folder+"/Synthetic_13_1_W.dng"});
    auto* timer=new QTimer(win);
    QObject::connect(timer,&QTimer::timeout,win,[=,&s,step=0]() mutable {
        if(s.busy()||s.remaining())return;
        auto row=[&](int i){return s.rows().value(i).toMap();};
        auto geom=[&](int i){return row(i).value("geometry").toMap();};
        auto press=[&](const char* name){
            auto* button=win->findChild<QQuickItem*>(name);
            require(button&&button->isVisible()&&button->isEnabled(),name);
            profile_test::press(button);
        };
        auto synced=[&]{
            require(!geom(0).isEmpty()&&geom(0)==geom(2)&&geom(0)==geom(3),"sync must replace checked edits");
            require(geom(1).isEmpty()&&!row(1).value("checked").toBool(),"unchecked frame changed");
        };
        auto knob=[&]{
            auto* handle=win->findChild<QQuickItem*>("angleHandle");
            require(handle&&handle->isVisible()&&handle->isEnabled(),"angle handle");
            return profile_test::visibleBounds(handle).center();
        };
        auto* progress=win->findChild<QQuickItem*>("exportProgress");
        try{
            for(const auto& entry:s.rows())
                require(entry.toMap().value("status")!="error",qPrintable(s.status()));
            if(!s.revision()){
                require(s.info().isEmpty(),qPrintable(s.info()));
                return;
            }
            const QRectF box(.0625,.125,.75,.75);
            auto* overlay=win->findChild<QQuickItem*>("frameCropOverlay");
            if((step==7||step==10)&&(!overlay||!overlay->isVisible()))return;
            switch(step){
            case 0:
                require(s.rows().size()==4&&s.current()==0,"four roll frames");
                s.check(1,1,false);
                s.enqueue("all");
                break;
            case 1: press("rotateRight");break;
            case 2: press("flipHorizontal");break;
            case 3: press("syncGeometry");break;
            case 4:
                synced();
                press("undoGeometrySync");
                break;
            case 5:
                require(!geom(0).isEmpty()&&geom(2).isEmpty()&&geom(3).isEmpty(),"undo toolbar sync");
                break;
            case 6: press("cropFrame");break;
            case 7:
                require(win->setProperty("cropAngle",2.5),"straighten angle");
                require(overlay->setProperty("selection",box),"set roll crop");
                break;
            case 8:
                require(win->grabWindow().save(out+"/studio-straighten.png"),"straighten screenshot");
                press("applyCropSelected");
                break;
            case 9:
                synced();
                require(geom(0).value("angle").toDouble()==2.5,"angle missing from edit");
                press("cropFrame");
                break;
            case 10:
                require(win->property("cropAngle").toDouble()==2.5&&overlay->property("selection").toRectF()==box,
                        "reopened crop must show saved angle and bounds");
                win->setProperty("cropAngle",-1.0);
                press("cancelCrop");
                break;
            case 11:
                synced();
                require(geom(0).value("angle").toDouble()==2.5,"cancel changed angle");
                s.select(2);
                break;
            case 12: press("flipVertical");break;
            case 13:
                require(geom(2)!=geom(0)&&geom(0)==geom(3),"per-frame edits must remain independent");
                s.check(0,0,false);  // the source does not have to be checked
                s.select(0);
                break;
            case 14: press("syncGeometry");break;
            case 15:
                synced();
                require(!row(0).value("checked").toBool(),"source check mark changed");
                press("syncGeometry"); // no double rotation or repeated crop
                synced();
                s.check(0,0,true);
                break;
            case 16:
                require(win->grabWindow().save(out+"/studio-roll.png"),"roll screenshot");
                s.set("suffix","_edit");s.hold(true);s.enqueue("all");
                require(s.remaining()==4&&s.batchTotal()==4,"new batch total");
                require(progress&&progress->isVisible()&&progress->height()>=5&&
                        progress->property("value").toDouble()==0,"export progress at start");
                press("undoGeometrySync");
                require(geom(2)!=geom(0)&&geom(3)==geom(0),"undo changed the wrong targets");
                s.hold(false); // export must use the synchronized, queued version
                break;
            case 17:
                require(progress&&progress->property("value").toDouble()==1,"export progress at completion");
                s.clear(-1);s.set("kind","tri");s.set("format","dng");s.set("suffix","_level");
                s.add({folder+"/Synthetic_10_3_R.dng",folder+"/Synthetic_10_4_G.dng",folder+"/Synthetic_10_5_B.dng"});
                break;
            case 18: press("cropFrame");break;
            case 19:
                press("angleLeft");
                require(win->property("cropAngle").toDouble()==-0.1,"angle step");
                press("resetAngle");
                require(win->property("cropAngle").toDouble()==0,"angle reset");
                {
                    const auto p=knob();
                    framePointer(win,QEvent::MouseButtonPress,p,20000);
                    auto* slider=win->findChild<QQuickItem*>("angleSlider");
                    require(slider&&slider->property("pressed").toBool(),"slider did not receive press");
                    framePointer(win,QEvent::MouseMove,p+QPointF(18,0),20030);
                    framePointer(win,QEvent::MouseMove,p+QPointF(42,0),20060);
                    require(slider->property("value").toDouble()>0,"slider did not move");
                    framePointer(win,QEvent::MouseButtonRelease,p+QPointF(42,0),20100);
                }
                break;
            case 20:{
                require(win->property("cropAngle").toDouble()>0,"angle handle drag");
                const auto p=knob();
                for(auto stamp:{21000,21100}){
                    framePointer(win,QEvent::MouseButtonPress,p,stamp);
                    framePointer(win,QEvent::MouseButtonRelease,p,stamp+40);
                }
                break;
            }
            case 21:
                require(win->property("cropAngle").toDouble()==0,"double tap angle reset");
                win->setProperty("cropAngle",-2.5);
                press("clearCrop");press("applyCrop");
                break;
            case 22:
                require(geom(0).value("angle").toDouble()==-2.5,"full frame lost angle");
                s.enqueue("current");
                break;
            default:
                timer->stop();QCoreApplication::exit(0);return;
            }
            ++step;
        }catch(const std::exception& e){
            std::fprintf(stderr,"FAIL roll step %d: %s\n",step,e.what());
            timer->stop();QCoreApplication::exit(3);
        }
    });
    timer->start(250);
    QTimer::singleShot(90000,win,[]{QCoreApplication::exit(4);});
}

inline void checkStudio(softloaf::trichrome::desktop::Studio& s,QQuickWindow* win,QString out,QString k,QString folder){
    if(!QStandardPaths::isTestModeEnabled()||!win||!QDir(out).exists()){QTimer::singleShot(0,qApp,[]{QCoreApplication::exit(2);});return;}
    auto snap=[=]{return win->grabWindow().save(out+"/studio-"+k+".png");};
    if(k=="ui"){QTimer::singleShot(1100,qApp,[=]{QCoreApplication::exit(snap()?0:5);});return;}
    if(k=="mac"){QTimer::singleShot(0,qApp,[out]{QCoreApplication::exit(verifyMacStudio(out));});return;}
    // Optional real-file smoke test. Inspect the screenshot and exported TIFF
    // for banding: a decoder can return success with corrupt pixel values.
    const bool whiteFile=k=="uncal"&&QFileInfo(folder).isFile();
    if(k=="fff"||whiteFile){
        const QFileInfo source(folder);
        const QDir target(out);
        if(!source.isAbsolute()||!source.isFile()||(!whiteFile&&source.suffix().toLower()!="fff")||
           target.canonicalPath()==source.canonicalPath()||target.exists("studio-"+k+".png")){
            std::fprintf(stderr,"Use a fresh output directory and an absolute path to a RAW file.\n");
            QTimer::singleShot(0,qApp,[]{QCoreApplication::exit(2);});return;
        }
        win->resize(1490,940);
        s.set("kind",whiteFile?"white":"mix");s.set("zh",true);s.set("format","tiff");
        s.set("output",target.absolutePath());s.set("suffix","_"+k);s.set("auto",false);
        s.add({source.absoluteFilePath()});
        auto* timer=new QTimer(win);
        QObject::connect(timer,&QTimer::timeout,win,[=,&s,queued=false]()mutable{
            const auto row=s.rows().value(0).toMap();
            if(s.rows().size()!=1||!row.value("warning").toString().isEmpty()){
                std::fprintf(stderr,"RAW import/preview failed: %s | %s\n",qPrintable(s.status()),qPrintable(s.info()));
                QCoreApplication::exit(3);return;
            }
            if(!queued){
                if(!s.revision()||!row.value("thumb").toInt())return;
                if(!snap()){QCoreApplication::exit(5);return;}
                // Keep full-size exports and preview decoding sequential for large sensors.
                queued=true;s.enqueue("current");return;
            }
            if(s.remaining()||s.busy())return;
            timer->stop();
            const QFileInfo file(row.value("output").toString());
            if(row.value("status")!="done"||file.size()<=0||file.canonicalPath()!=target.canonicalPath()){
                std::fprintf(stderr,"RAW export failed: %s\n",qPrintable(s.status()));
                QCoreApplication::exit(6);return;
            }
#ifdef Q_OS_WIN
            auto* raw=TIFFOpenW(softloaf::trichrome::desktop::TiffWidePath(file.absoluteFilePath()).c_str(),"r");
#else
            auto* raw=TIFFOpen(QFile::encodeName(file.absoluteFilePath()).constData(),"r");
#endif
            std::unique_ptr<TIFF,decltype(&TIFFClose)> tif(raw,TIFFClose);
            uint32_t width=0,height=0;
            uint16_t depth=0,channels=0;
            const bool ok=raw&&TIFFGetField(raw,TIFFTAG_IMAGEWIDTH,&width)&&width&&
                TIFFGetField(raw,TIFFTAG_IMAGELENGTH,&height)&&height&&
                TIFFGetField(raw,TIFFTAG_BITSPERSAMPLE,&depth)&&depth==16&&
                TIFFGetField(raw,TIFFTAG_SAMPLESPERPIXEL,&channels)&&channels==3;
            std::fprintf(stderr,"RAW TIFF: %ux%u, %u bits, %u channels: %s\n",
                         width,height,unsigned(depth),unsigned(channels),qPrintable(file.absoluteFilePath()));
            QCoreApplication::exit(ok?0:7);
        });
        timer->start(400);QTimer::singleShot(240000,win,[]{QCoreApplication::exit(4);});return;
    }
    // Explicit opt-in keeps these ramps separate from camera/CCM checks.
    const bool synthetic=k.startsWith("synthetic-");
    if(synthetic)k.remove(0,10);
    const QString prefix=synthetic?"Synthetic_":"FUJI200_";
    const QString ext=synthetic?".dng":".ARW";
    auto sample=[=](const QString& id){return folder+"/"+prefix+id+ext;};
    if(k=="titlebar"){verifyStudioTitlebar(s,win,out,sample("10_3_R"));return;}
    if(synthetic&&k=="geometry"){verifyFrameGeometry(s,win,out,folder);return;}
    if(synthetic&&k=="roll"){verifyRollGeometry(s,win,out,folder);return;}
    if(synthetic&&k=="profiles"){verifyInputProfiles(s,win,out,folder);return;}
    if(synthetic&&k=="alerts"){verifyImportAlerts(s,win,out,sample("10_1_W"));return;}
    if(k=="filmnav"){
        verifyStudioFilmNav(s,win,out,{sample("10_1_W"),sample("11_1_W"),sample("12_1_W")});
        return;
    }
    if(k=="flat"||k=="flattri"||k=="flatmix"||k=="flatbatch"||(synthetic&&k=="selectedbatch")||
       k=="rejectwhite"||k=="rejectflat"||k=="rejectmix"){
        verifyStudioFlat(s,win,out,k,folder,ext);
        return;
    }
    if(k=="chartview"){
        // Fixture: exercise the actual single-file QML view, not just the solver.
        s.set("zh",true);
        QQuickWindow *chart=nullptr;
        for(auto* w:QGuiApplication::allWindows())
            if(w->objectName()=="ccmWindow")chart=qobject_cast<QQuickWindow*>(w);
        auto* c=chart?chart->property("controller").value<QObject*>():nullptr;
        auto* files=chart?chart->findChild<QObject*>("chartFilesPopup"):nullptr;
        QTimer::singleShot(0,qApp,[=]{
            if(!c||!files){QCoreApplication::exit(91);return;}
            c->setProperty("inputKind","mix");
            QMetaObject::invokeMethod(chart,"openWindow");
            if(synthetic){
                auto* guide=chart->findChild<QQuickItem*>("errorGuide");
                for(int attempt=0;attempt<2;++attempt){
                    if(!guide||!QMetaObject::invokeMethod(c,"loadTriplet",Q_ARG(QStringList,QStringList()),
                            Q_ARG(bool,false),Q_ARG(QString,QString()))||!guide->property("active").toBool()||
                       !guide->property("subject").value<QQuickItem*>()||!QMetaObject::invokeMethod(guide,"clear")){
                        QCoreApplication::exit(97);return;
                    }
                }
            }
            const QStringList src{synthetic ? sample("10_2_RGB") : folder+"/色卡采样/000003_RGB.ARW"};
            if(!QMetaObject::invokeMethod(c,"loadTriplet",Q_ARG(QStringList,src),Q_ARG(bool,false),Q_ARG(QString,QString()))){
                QCoreApplication::exit(92);return;
            }
            auto* timer=new QTimer(qApp);
            QObject::connect(timer,&QTimer::timeout,qApp,[=,step=0]()mutable{
                if(c->property("busy").toBool())return;
                const auto rows=c->property("channelFiles").toList();
                if(!c->property("chartLoaded").toBool()||!c->property("allChannelsLoaded").toBool()||
                   rows.size()!=1||rows.first().toMap()["role"]!="mix"||
                   rows.first().toMap()["chart"]!=QFileInfo(src.first()).fileName()||
                   !rows.first().toMap()["flat"].toString().isEmpty()||
                   c->property("previewDataUrl").toString().isEmpty()){QCoreApplication::exit(93);return;}
                if(!step++){
                    if(!chart->grabWindow().save(out+"/studio-chartview.png")||
                       !QMetaObject::invokeMethod(files,"open")){QCoreApplication::exit(94);return;}
                }else{
                    timer->stop();
                    QCoreApplication::exit(files->property("visible").toBool()&&
                        chart->grabWindow().save(out+"/studio-chartfiles.png")?0:94);
                }
            });
            timer->start(600);
            QTimer::singleShot(60000,qApp,[]{QCoreApplication::exit(95);});
        });
        return;
    }
    if(k=="optics"){
        QTimer::singleShot(0,qApp,[]{
            using namespace softloaf::trichrome;
            auto require=[](bool pass,const char* message){if(!pass)throw std::runtime_error(message);};
            try{
                // Read actual embedded XML, not a mocked profile. No input files or device required.
                SourceCaptureMetadata ex;
                ex.available=true;ex.make="SONY";ex.model="ILCE-7RM5";
                ex.lens_make="SIGMA";ex.lens_model="105mm F2.8 DG DN MACRO | Art 020";
                ex.focal_length=105.;ex.aperture=5.6;
                const auto lens=ex.lens_model;
                const QString name="Sigma "+QString::fromStdString(lens);
                const QVariantMap enabled{{"dist",true},{"ca",true},{"vig",true}};
                QVariantMap cfg=enabled,info;
                const cv::Mat source(40,60,CV_32FC3,cv::Scalar(.22,.31,.47));
                cv::Mat image;
                auto run=[&](bool flat=false,bool preview=true,QString frame="A"){
                    image=source.clone();
                    desktop::optics::correct(image,ex,cfg,flat,&info,preview,frame);
                };
                auto applied=[&](bool d,bool c,bool v){
                    return info["dist"].toBool()==d&&info["ca"].toBool()==c&&info["vig"].toBool()==v;
                };
                run();
                require(info["match"]=="found"&&info["matchedName"]==name&&applied(true,true,true)
                    &&info.value("lensOptions").toList().empty(),"embedded Sigma profile");
                const auto corrected=image.clone();
                require(cv::norm(corrected,source,cv::NORM_INF)>.001,"no correction applied");
                cfg.clear();run();
                require(info["match"]=="found"&&info["matchedName"]==name&&applied(false,false,false)
                    &&cv::norm(image,source,cv::NORM_INF)==0,"switches off must retain identity only");
                cfg=enabled;run(true);
                require(info["flat"].toBool()&&info["vigAvailable"].toBool()&&applied(true,true,false)
                    &&cv::norm(image,source,cv::NORM_INF)<1.e-5,"measured flat must bypass vignette");
                ex.lens_model.clear();run();
                require(info["match"]=="unknown"&&applied(false,false,false),"empty lens guessed");
                QString id;
                for(const auto& option:info.value("lensOptions").toList()){
                    const auto item=option.toMap();
                    if(item["name"]==name)id=item["id"].toString();
                }
                require(!id.isEmpty(),"Sigma missing from compatible options");
                cfg["lens"]=id;cfg["lensFrame"]="A";run();
                require(info["match"]=="manual"&&info["lensId"]==id&&info["matchedName"]==name
                    &&cv::norm(image,corrected,cv::NORM_INF)==0,"manual preview differs from auto");
                run(false,false);
                require(info["match"]=="manual"&&!info.contains("lensOptions")
                    &&cv::norm(image,corrected,cv::NORM_INF)==0,"manual export mismatch");
                run(false,false,"B");
                require(info["match"]=="unknown"&&applied(false,false,false)
                    &&cv::norm(image,source,cv::NORM_INF)==0,"manual selection leaked to another frame");
                ex.model="ILCE-6400";run();
                require(info["match"]=="unknown"&&applied(false,false,false),"incompatible crop accepted");
                cfg.remove("lens");ex.model="Not in database";ex.lens_model=lens;run();
                require(info["match"]=="unknown"&&!info["lensOptions"].toList().isEmpty()&&
                        applied(false,false,false),"unknown body must require manual confirmation");
                ex.model="ILCE-7RM5";ex.lens_model=lens;cfg["lens"]="stale";run();
                require(info["match"]=="found"&&info["matchedName"]==name,"manual key overrides exact match");
                ex.lens_model="105mm F2.8 DG DN MACRO | Art 021";run();
                require(info["match"]=="unknown"&&applied(false,false,false),"similar lens guessed");
                std::fprintf(stderr,"PASS optics: embedded profiles, switches, flat and manual scope\n");
                QCoreApplication::exit(0);
            }catch(const std::exception& error){
                std::fprintf(stderr,"FAIL optics: %s\n",error.what());
                QCoreApplication::exit(75);
            }
        });
        return;
    }
    if(k=="layout"||k=="compact"){
        const bool tri=k=="layout";
        win->resize(tri?1490:1030,tri?928:705);
        s.set("zh",tri);s.set("kind",tri?"tri":"white");
        s.set("format","tiff");s.set("ccm",out+(tri?"/tri-1.ccm.json":"/white-1.ccm.json"));
        QStringList input;for(auto name:QDir(folder).entryList({prefix+"10_*"+ext},QDir::Files))input<<folder+"/"+name;
        s.add(input);
        auto timer=new QTimer(qApp);
        QObject::connect(timer,&QTimer::timeout,qApp,[=,&s]{
            static int step=0;
            if(!s.revision())return;
            auto detail=s.details();
            for(auto key:{"after","before"}){
                auto bins=detail[key].toList();
                if(bins.size()!=1024){QCoreApplication::exit(11);return;}
                for(int c=0;c<4;c++){
                    int count=0;for(int i=0;i<256;i++)count+=bins[256*c+i].toInt();
                    if(count!=detail["pixels"].toInt()){QCoreApplication::exit(12);return;}
                }
            }
            const bool opticsOk = synthetic
                ? !detail["dist"].toBool() && !detail["ca"].toBool() && !detail["vig"].toBool() && !detail["flat"].toBool()
                : detail["dist"].toBool() && detail["ca"].toBool() && detail["vig"].toBool()!=tri && detail["flat"].toBool()==tri;
            if(detail["before"]==detail["after"] || !opticsOk){QCoreApplication::exit(15);return;}
            if(!step){
                if(!snap()){QCoreApplication::exit(5);return;}
                std::fprintf(stderr,"Histogram 2x4 OK: %s | %s | %s\\n",detail["camera"].toString().toUtf8().constData(),detail["lens"].toString().toUtf8().constData(),detail["exposure"].toString().toUtf8().constData());
            }
            if(step==1){
                if(win->property("leftOn").toBool()||win->property("rightOn").toBool()||win->property("stripOn").toBool()){QCoreApplication::exit(16);return;}
                if(!win->grabWindow().save(out+"/fold-"+k+".png")){QCoreApplication::exit(5);return;}
            }
            if(step==2){
                if(!win->grabWindow().save(out+"/open-"+k+".png")){QCoreApplication::exit(5);return;}
                bool ok=win->property("leftOn").toBool()&&win->property("rightOn").toBool()&&win->property("stripOn").toBool();
                QCoreApplication::exit(ok?0:14);return;
            }
            for(auto name:{"leftGrip","rightGrip","filmGrip"}){
                auto* grip=win->findChild<QObject*>(name);
                if(!grip||!QMetaObject::invokeMethod(grip,"click")){QCoreApplication::exit(13);return;}
            }
            win->setProperty("compare",step==0?0:1);
            step++;
        });
        timer->start(800);QTimer::singleShot(50000,qApp,[]{QCoreApplication::exit(4);});return;
    }
    if(k=="resume"){
        using namespace softloaf::trichrome::desktop;
        auto d=out+"/recovery-"+QUuid::createUuid().toString();
        TrichromeImageProvider images;
        {
            Studio first(&images,d);
            first.set("kind","white");first.set("output",out);first.set("suffix","_resume");
            first.set("headroom",1);first.set("space","acescg_linear");
            first.recipe("AP1","save");first.hold(true);
            first.add({sample("10_1_W"),sample("11_1_W")});
            first.check(1,1,false);first.enqueue("selected");first.set("suffix","_changed");
        }
        auto provider=new TrichromeImageProvider;
        auto recovered=new Studio(provider,d);
        auto t=new QTimer(qApp);
        if(!recovered->paused()||recovered->remaining()!=1||!recovered->recipes().contains("AP1")){
            QTimer::singleShot(0,qApp,[]{QCoreApplication::exit(8);});return;
        }
        QObject::connect(t,&QTimer::timeout,qApp,[recovered,t,provider]{
            if(recovered->remaining())return;
            t->stop();auto m=recovered->rows().first().toMap();
            std::fprintf(stderr,"recovery: %s\\n",recovered->status().toUtf8().constData());
            delete recovered;delete provider;
            QCoreApplication::exit(m["output"].toString().contains("_resume")?0:9);
        });
        recovered->hold(false);t->start(900);
        QTimer::singleShot(100000,qApp,[]{QCoreApplication::exit(4);});return;
    }
    if(synthetic&&k=="tether"){
        const auto input=QDir(out).absoluteFilePath("联机 #"+QUuid::createUuid().toString(QUuid::WithoutBraces));
        const auto first=input+"/existing_R.dng", next=input+"/new_RGB.dng";
        s.set("kind","white");s.set("output",out);s.set("interval",1);s.hold(true);
        if(!QDir().mkpath(input)||!QFile::copy(sample("10_1_W"),first)){
            QTimer::singleShot(0,qApp,[]{QCoreApplication::exit(3);});return;
        }
        s.startTether(QUrl::fromLocalFile(input).toString(QUrl::FullyEncoded));
        s.startTether(out); // invalid replacement must preserve the running watcher
        if(!s.watching()||QDir(s.cfg()["hot"].toString())!=QDir(input)||!QFile::copy(sample("11_1_W"),next)){
            QTimer::singleShot(0,qApp,[]{QCoreApplication::exit(5);});return;
        }
        auto* t=new QTimer(qApp);
        QObject::connect(t,&QTimer::timeout,qApp,[&s,next,include=false]() mutable {
            const auto n=s.rows().size();
            if(s.remaining()||n>2){QCoreApplication::exit(3);return;}
            if(!n)return;
            if(!include){
                if(n!=1||s.rows().first().toMap()["files"].toStringList()!=QStringList{next}){
                    QCoreApplication::exit(3);return;
                }
                s.watch(false);s.set("include",true);s.watch(true);
                include=true;
            }else if(n==2){
                s.watch(false);QCoreApplication::exit(0);
            }
        });
        t->start(300);QTimer::singleShot(16000,qApp,[]{QCoreApplication::exit(4);});return;
    }
    if(k=="hot"){
        const auto input=out+"/hot-"+QUuid::createUuid().toString(QUuid::WithoutBraces);
        QDir().mkpath(input);
        auto copy=[=](QString id){auto f="/"+prefix+"10_"+id+ext;return QFile::copy(folder+f,input+f);};
        s.set("interval",1);s.set("hot",input);s.set("output",out);
        s.set("suffix","_hot");s.set("format","dng_dcp");s.hold(true);
        s.set("include",true);s.set("auto",true);
        copy("3_R");copy("5_B");s.watch(true);
        auto t=new QTimer(qApp);
        QObject::connect(t,&QTimer::timeout,qApp,[&s,copy,t]{
            static int step=0;
            if(!step&&s.waiting()==2&&!s.remaining()){
                std::fprintf(stderr,"missing G held\n");copy("4_G");++step;
            }else if(step==1&&s.remaining()==1&&!s.waiting()){
                std::fprintf(stderr,"queued once\n");s.set("suffix","_wrong");++step;s.hold(false);
            }else if(step>=2&&!s.remaining()){
                if(++step<7)return;
                auto m=s.rows().value(0).toMap();
                std::fprintf(stderr,"%s\n",s.status().toUtf8().constData());
                QCoreApplication::exit(s.rows().size()==1&&m["output"].toString().contains("_hot")?0:3);
            }
        });
        t->start(900);QTimer::singleShot(90000,qApp,[]{QCoreApplication::exit(4);});return;
    }
    s.set("kind",k=="uncal"?"white":k);
    s.set("zh",k!="mix");
    s.set("format","tiff");s.set("dist",true);s.set("vig",true);s.set("ca",true);
    s.set("space",k=="mix"?"display_p3":"prophoto_linear");
    s.set("curve",k=="mix"?"sRGB":k=="tri"?"1.8":"1.0");
    s.set("zip",k=="mix");
    s.set("suffix","_test_"+k);
    if(!synthetic&&k!="uncal")s.set("ccm",out+"/"+k+"-1.ccm.json");
    s.set("output",out);s.set("auto",true);
    auto t=new QTimer(qApp);
    QObject::connect(t,&QTimer::timeout,qApp,[&s,snap,t]{
        if(s.remaining()||s.busy())return;
        t->stop();if(!snap()){QCoreApplication::exit(5);return;}
        auto m=s.rows().value(0).toMap();
        auto text=s.info()+" | "+s.status()+" | "+m["status"].toString();
        std::fprintf(stderr,"%s\n",text.toUtf8().constData());
        QCoreApplication::exit(m["status"]=="done"&&s.revision()?0:1);
    });
    QStringList paths;for(auto name:QDir(folder).entryList({prefix+"10_*"+ext},QDir::Files))paths<<folder+"/"+name;
    s.add(paths);t->start(1200);
    QTimer::singleShot(150000,qApp,[]{QCoreApplication::exit(4);});
}
