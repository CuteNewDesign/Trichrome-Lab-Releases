#include "light_advice.hpp"
#include "light_exposure_guide.hpp"
#include <cstdio>
#include <cstdlib>
#include <limits>

using namespace softloaf::trichrome::desktop;
using light_advice::Triple;
namespace {
void require(bool ok,const char* why){
    if(!ok){std::fprintf(stderr,"FAIL %s\n",why);std::exit(1);}
}
void checkValues(const QVariant& values,const Triple& expected,const char* why){
    auto v=values.toList();
    require(v.size()==3,why);
    for(int i=0;i<3;++i)require(std::abs(v[i].toDouble()-expected[i])<1e-10,why);
}
QVariantMap plane(QString name,double value){
    return {{"name",name},{"mean",value},{"median",value},{"p999",value},
            {"clip",0},{"scanClip",0},{"scanP999",value},{"scanMax",value},{"count",500},
            {"uniformity",.03},{"black",512},{"white",15872}};
}
QVariantMap frame(double r,double g,double b){
    return {{"planes",QVariantList{plane("R",r),plane("G1",g),plane("G2",g),plane("B",b)}}};
}
QVariantMap change(QVariantMap in,const QString& role,int site,QString field,QVariant value){
    auto image=in.value(role).toMap();
    auto ps=image["planes"].toList();
    auto p=ps[site].toMap();
    p[field]=value;
    ps[site]=p;
    image["planes"]=ps;
    in[role]=image;
    return in;
}
const QVariantList knobs={40,50,60};
const QVariantMap sample={{"R",frame(.50,.04,.01)},{"G",frame(.14,.50,.07)},
                          {"B",frame(.02,.08,.50)},{"MIX",frame(.66,.62,.58)}};

void exposureGuideTests(){
    const QVariantMap panel={{"mode","tri"},{"ref","panel"},{"knobs",QVariantList{50,100,15}}};
    const QVariantMap base={{"mode","tri"},{"ref","base"},{"knobs",QVariantList{50,50,100}}};
    const QVariantMap mix={{"mode","quick"},{"ref","panel"},{"knobs",QVariantList{50,100,15}}};
    const QVariantMap capture={{"exposure_seconds",1./125},{"iso",100},{"f_number",5.6}};
    auto shot=[&](double r,double g,double b){
        auto data=frame(r,g,b);
        data["capture"]=capture;
        return data;
    };
    auto update=[](QVariantMap data,int site,const QString& key,QVariant value){
        return change({{"raw",data}},"raw",site,key,value)["raw"].toMap();
    };
    auto raw=[&](double r,double g,double b){return shot(r/255.,g/255.,b/255.);};
    auto direction=[](const QVariantMap& a,const QString& lamp,int sign,int step){
        require(a["state"]=="lamp"&&a["lamp"]==lamp&&a["direction"].toInt()==sign&&
                a["step"].toInt()==step&&a["nextLevel"].toInt()>=1&&a["nextLevel"].toInt()<=100&&
                !a["allReady"].toBool()&&a["nextShutter"].toString().isEmpty(),
                "lamp guidance gives a bounded trial and holds exposure");
    };
    const auto green=raw(15,245,10),blue=raw(12,9,125),red=raw(125,10,5);
    auto a=GuideExposure(mix,"MIX",raw(105,120,90),{},false);
    direction(a,"B",1,10);
    require(a["shutter"]=="1/125 s"&&a["nextLevel"]==25&&a["target"]==105&&
            !a["canLock"].toBool()&&!a["autoLock"].toBool()&&a["anchorCode"]==120,
            "guide MIX without imposing a reference brightness");
    checkValues(a["codes"],{105,120,90},"all three MIX codes");
    a=GuideExposure(base,"B",raw(5,7,164),{},false);
    require(a["state"]=="ready"&&a["target"]==164&&a["autoLock"].toBool()&&!a["allReady"].toBool(),
            "safe blue reference is accepted but cannot finish the set");
    a=GuideExposure(panel,"G",frame(.01,.35,.02),{},false);
    require(a["state"]=="check"&&a["shutter"].toString().isEmpty()&&!a["canLock"].toBool()&&
            a["nextShutter"].toString().isEmpty(),"RAW missing exposure metadata");
    auto histogram=[&](double r,double g,double b,double guard,double denominator){
        auto data=raw(r/2,g,b/2);
        auto camera=capture;
        camera["exposure_seconds"]=1./denominator;
        data["capture"]=camera;
        data["balanceGains"]=QVariantList{2.,1.,2.};
        data["balancePeaks"]=QVariantList{r/255.,g/255.,b/255.};
        data["balanceGuard"]=guard/255.;
        return data;
    };
    const auto firstMix=update(histogram(135,73,50,135,400),3,"scanMax",254./255);
    a=GuideExposure(mix,"MIX",firstMix,{},false);
    checkValues(a["codes"],{135,73,50},"use as-shot peaks despite one bright blue pixel");
    direction(a,"R",-1,-20);
    direction(GuideExposure(mix,"MIX",histogram(105,117,80,117,250),{},false),"B",1,20);
    direction(GuideExposure(mix,"MIX",histogram(106,100,100,110,250),{},false),"R",-1,-2);
    direction(GuideExposure(mix,"MIX",histogram(96,102,100,115,250),{},false),"R",1,2);
    direction(GuideExposure(mix,"MIX",histogram(298,83,42,298,125),{},false),"R",-1,-10);
    a=GuideExposure(mix,"MIX",update(firstMix,3,"scanClip",.0001),{},false);
    direction(a,"B",-1,-10);
    require(a["clipped"].toBool(),"RAW clipping overrides channel balance");
    auto mixBase=mix;
    mixBase["ref"]="base";
    mixBase["knobs"]=QVariantList{50,50,100};
    direction(GuideExposure(mixBase,"MIX",raw(145,125,125),{},false),"R",-1,-10);
    auto pair=[](const QVariantMap& guide,const QStringList& lamps,const QVariantList& steps,
                 const QVariantList& levels){
        require(guide["state"]=="lamp"&&!guide["allReady"].toBool()&&
                guide["lamps"].toStringList()==lamps&&guide["steps"].toList()==steps&&
                guide["nextLevels"].toList()==levels&&guide["lamp"]==lamps.first()&&
                guide["step"]==steps.first()&&guide["nextLevel"]==levels.first()&&
                guide["detailZh"].toString().contains("同时")&&guide["nextShutter"].toString().isEmpty(),
                "adjust two film-base lights together without changing exposure");
    };
    const auto tinted=raw(98,50,30);
    a=GuideExposure(mixBase,"MIX",tinted,{},false);
    pair(a,{"R","G"},{-20,-10},{30,40});
    require(a["detailZh"].toString().contains("重拍混光")&&a["titleZh"].toString().contains("绿灯 -10"),
            "when blue is at 100 reduce red and green and retake MIX");
    auto flexible=mixBase;
    flexible["knobs"]=QVariantList{50,50,50};
    pair(GuideExposure(flexible,"MIX",tinted,{},false),{"R","B"},{-20,10},{30,60});
    pair(GuideExposure(flexible,"MIX",raw(55,50,45),{},false),{"R","B"},{-2,2},{48,52});
    flexible["knobs"]=QVariantList{2,50,99};
    pair(GuideExposure(flexible,"MIX",tinted,{},false),{"R","B"},{-1,1},{1,100});
    flexible["knobs"]=QVariantList{1,50,50};
    pair(GuideExposure(flexible,"MIX",tinted,{},false),{"G","B"},{20,20},{70,70});
    flexible["knobs"]=QVariantList{1,50,100};
    for(const auto& blocked:{GuideExposure(flexible,"MIX",tinted,{},false),
                             GuideExposure(mixBase,"MIX",tinted,{},true),
                             GuideExposure(mixBase,"MIX",update(tinted,3,"blackClip",.01),{},false)})
        require(!blocked["allReady"].toBool()&&!blocked.contains("steps")&&!blocked.contains("nextLevel"),
                "no simultaneous adjustments when impossible, verifying or black clipped");
    a=GuideExposure(mixBase,"MIX",update(tinted,0,"scanClip",.01),{},false);
    require(a["clipped"].toBool()&&a["lamps"].toStringList()==QStringList{"R"}&&a["step"]==-10,
            "resolve clipping before proposing other light changes");
    auto off=mixBase;
    off["knobs"]=QVariantList{50,100,0};
    require(GuideExposure(off,"MIX",raw(200,200,200),{},false)["state"]=="check","MIX with a lamp off");
    auto atLimit=mix;
    atLimit["knobs"]=QVariantList{100,1,10};
    require(GuideExposure(atLimit,"MIX",raw(169,200,193),{},false)["state"]=="check",
            "never continue with a mismatch at the dial limit");
    atLimit["knobs"]=QVariantList{99,80,50};
    direction(GuideExposure(atLimit,"MIX",raw(140,200,193),{},false),"R",1,1);
    atLimit["knobs"]=QVariantList{2,80,50};
    direction(GuideExposure(atLimit,"MIX",raw(240,200,193),{},false),"R",-1,-1);

    auto fixed=mix;
    fixed["lockedTarget"]=245;
    fixed["lockedCapture"]=capture;
    fixed["lockedLevel"]=100;
    a=GuideExposure(fixed,"MIX",histogram(201,199,201,265,125),{},false);
    require(a["state"]=="lamp"&&!a["pointAligned"].toBool(),"WB guard precludes false alignment");

    // Compare the live and final decisions, including old saved lock values.
    auto checkMix=[&](QVariantMap cfg,QVariantMap data,int center,int span,bool accepted){
        const auto guide=GuideExposure(cfg,"MIX",data,{},false);
        const auto report=AdviseLight("quick",false,{{"MIX",data}},{},cfg.value("knobs").toList(),{},
                                      cfg.value("ref")=="base",true,cfg.value("lockedTarget").toInt());
        for(const auto& map:{guide,report})
            require(map["pointTarget"]==center&&map["pointSpan"]==span&&map["pointTolerance"]==2&&
                    map["channelsAligned"].toBool()==(span<=4)&&map["pointAligned"].toBool()==accepted&&
                    !map.contains("nominal"),
                    "live and final shared center, span and acceptance");
        require(guide["target"]==center&&guide["allReady"].toBool()==accepted&&((guide["state"]=="ready")==accepted)&&
                guide["exposureOk"]==report["exposureOk"]&&report["ok"].toBool()==accepted&&
                !guide["canLock"].toBool()&&!guide["autoLock"].toBool(),
                "only a valid, safe, aligned frame can continue");
        if(accepted)require(guide["nextShutter"].toString().isEmpty()&&guide["lamp"].toString().isEmpty()&&
                            guide["titleZh"].toString().contains("校准通过")&&
                            guide["detailZh"].toString().contains("正常范围")&&
                            !guide["titleZh"].toString().contains("±"),
                            "never chase 200 on a safe aligned frame");
    };
    auto gfx=histogram(185,186,189,.767*255,160);
    gfx["capture"]=QVariantMap{{"exposure_seconds",1./160},{"iso",80},{"f_number",1.}};
    for(const auto& cfg:{mix,mixBase,fixed}){
        checkMix(cfg,gfx,187,4,true);
        checkMix(cfg,raw(201,199,201),200,2,true);
        checkMix(cfg,raw(198,200,202),200,4,true);
        checkMix(cfg,raw(198,199,201),200,3,true);
        checkMix(cfg,raw(198,200,203),201,5,false);
        checkMix(cfg,histogram(63,64,66,.2801*255,320),65,3,true);
        checkMix(cfg,raw(120,121,123),122,3,true);
        checkMix(cfg,raw(125,125,125),125,0,true);
        checkMix(cfg,raw(240,240,240),240,0,true);
        checkMix(cfg,raw(246,245,247),246,2,true);
        checkMix(cfg,histogram(243,245,247,254,125),245,4,true);
        checkMix(cfg,histogram(240,240,240,255,125),240,0,false);
        checkMix(cfg,update(histogram(240,240,240,244,125),2,"scanMax",1.),240,0,false);
        checkMix(cfg,update(histogram(240,240,240,244,125),2,"mean",.75),240,0,false);
        checkMix(cfg,histogram(200,200,200,256,160),200,0,false);
        checkMix(cfg,update(gfx,3,"scanMax",1.),187,4,false);
    }
    checkMix(off,raw(201,199,201),200,2,false);
    for (auto field:{"blackClip","scanBlackClip"}) {
        const auto partial=update(raw(63,64,66),2,field,.0001);
        const auto fail=GuideExposure(mix,"MIX",partial,{},false);
        require(fail["blackClipped"].toBool()&&!fail["allReady"].toBool()&&!fail["exposureOk"].toBool()&&
                !AdviseLight("quick",false,{{"MIX",partial}},{},knobs,{},false,true)["ok"].toBool(),
                "even partial black clipping in MIX prevents a save");
        require(GuideExposure(panel,"G",update(green,3,field,.75),{},false)["state"]=="ready"&&
                GuideExposure(panel,"G",update(green,1,field,.001),{},false)["state"]=="check",
                "only illuminated planes require a positive black margin");
    }

    a=GuideExposure(panel,"G",update(raw(10,130,253),2,"scanMax",244.6/255),{},false);
    require(a["state"]=="ready"&&a["target"]==245&&std::abs(a["peak"].toDouble()-244.6/255)<1e-9,
            "G2 scan maximum wins over percentile and mean");
    checkValues(a["codes"],{-1,245,-1},"only green code assigned");
    a=GuideExposure(panel,"G",update(green,0,"scanMax",1.),{},false);
    direction(a,"G",-1,-10);
    require(a["clipped"].toBool()&&!a["canLock"].toBool(),"any sensor clipping blocks locking");
    direction(GuideExposure(fixed,"MIX",raw(255,245,230),{},false),"R",-1,-10);
    a=GuideExposure(panel,"G",raw(12,125,10),{},false);
    require(a["state"]=="ready"&&a["target"]==125&&a["nextShutter"].toString().isEmpty(),
            "use measured anchor with no shutter target");
    require(GuideExposure(panel,"R",red,{},false)["state"]=="check","missing first exposure");
    a=GuideExposure(panel,"R",red,green,false);
    direction(a,"R",1,20);
    require(a["target"]==245&&a["anchorCode"]==245,"later lamp follows measured green");
    direction(GuideExposure(base,"G",update(green,3,"scanClip",.001),blue,false),"G",-1,-10);
    auto preset=panel;
    preset["knobs"]=QVariantList{100,100,15};
    a=GuideExposure(preset,"R",red,green,false);
    require(a["state"]=="check"&&!a.contains("nextLevel")&&a["nextShutter"].toString().isEmpty()&&
            a["detailZh"].toString().contains("整组"),"at maximum: never change one shutter");
    for(auto key:{"exposure_seconds","iso","f_number"}){
        auto altered=red;
        auto meta=capture;
        meta[key]=capture.value(key).toDouble()*2;
        altered["capture"]=meta;
        for(const auto& g:{GuideExposure(panel,"R",altered,green,false),GuideExposure(fixed,"MIX",altered,{},true)})
            require(g["state"]=="check"&&!g.contains("nextLevel")&&g["detailZh"].toString().contains("1/125 s"),
                    "restore the first exposure");
    }
    for(const auto& bad:{shot(.01,.001,.01),update(green,1,"mean",.58),
                         update(green,2,"p10",0.),update(green,2,"uniformity",.5),update(green,0,"white",512),
                         update(green,0,"scanMax",QVariant()),
                         update(green,3,"p999",std::numeric_limits<double>::quiet_NaN())}){
        a=GuideExposure(panel,"G",bad,{},false);
        require(a["state"]=="check"&&!a["canLock"].toBool()&&a["nextShutter"].toString().isEmpty()&&!a.contains("nextLevel"),
                "suppress estimates for weak, split, uneven or invalid data");
    }
    auto mono=panel;
    mono["mono"]=true;
    auto gray=[&](int v){return QVariantMap{{"capture",capture},{"planes",QVariantList{plane("Y",v/255.)}}};};
    a=GuideExposure(mono,"G",gray(245),{},false);
    require(a["state"]=="ready"&&a["target"]==245&&a["autoLock"].toBool(),"mono Y reference");
    checkValues(a["codes"],{-1,245,-1},"assign Y to one lamp only");
    direction(GuideExposure(mono,"B",gray(165),gray(245),false),"B",1,20);
    auto monoTiff=[&](int code){
        auto v=gray(code);
        v["format"]="mono_tiff";
        v["capture"]=QVariantMap{{"available",false},{"format","mono_tiff"}};
        return v;
    };
    auto monoSet=QVariantMap{{"R",monoTiff(120)},{"G",monoTiff(121)},{"B",monoTiff(123)}};
    mono["guideReadings"]=monoSet;
    for(const auto& role:monoSet.keys()){
        a=GuideExposure(mono,role,monoSet[role].toMap(),{},false);
        require(a["allReady"].toBool()&&a["state"]=="ready"&&a["target"]==122,
                "all mono TIFF channels aligned even without EXIF");
    }
    monoSet=change(monoSet,"B",0,"scanMax",212./255);
    mono["guideReadings"]=monoSet;
    require(GuideExposure(mono,"G",monoSet["G"].toMap(),{},false)["allReady"].toBool(),
            "one brighter pixel does not move the mono panel reading");
    auto chart=monoSet;
    for(const auto& key:chart.keys()){
        chart=change(chart,key,0,"scanMax",1.);
        chart=change(chart,key,0,"uniformity",.7);
    }
    mono["guideReadings"]=chart;
    for(const auto& key:chart.keys()){
        a=GuideExposure(mono,key,chart[key].toMap(),{},false);
        checkValues(a["codes"],{120,121,123},"chart displays representative codes, not three white peaks");
        require(a["state"]=="check"&&!a["allReady"].toBool()&&!a["exposureOk"].toBool()&&
                !a.contains("steps")&&a["titleZh"].toString().contains("空白灯板")&&
                a["detailZh"].toString().contains("片基"),
                "an uneven chart is not a corrupt channel or a valid blank panel");
    }
    monoSet=change(monoSet,"B",0,"median",212./255);
    mono["guideReadings"]=monoSet;
    direction(GuideExposure(mono,"G",monoSet["G"].toMap(),{},false),"B",-1,-14);
    mono["ref"]="base";
    a=GuideExposure(mono,"G",monoSet["G"].toMap(),{},false);
    const auto report=AdviseLight("tri",true,monoSet,{.5,.5,.5},knobs,{},true,true);
    require(a["allReady"].toBool()&&report["pointAligned"].toBool()&&report["pointTarget"]==122,
            "film uses sample means in both live and final decisions");
    checkValues(a["codes"],{120,121,123},"mono film means");
    auto triBase=base;
    triBase["mono"]=true;
    auto triSet=QVariantMap{{"R",monoTiff(98)},{"G",monoTiff(50)},{"B",monoTiff(30)}};
    triBase["guideReadings"]=triSet;
    for(const auto& key:triSet.keys()){
        a=GuideExposure(triBase,key,triSet[key].toMap(),{},false);
        pair(a,{"R","G"},{-20,-10},{30,40});
        require(a["detailZh"].toString().contains("分别重拍 R、G")&&
                a["detail"].toString().contains("Retake R and G separately"),
                "each mono tab lists both retakes");
    }
    auto retaken=triSet["B"].toMap();
    retaken["knobs"]=QVariantList{50,50,50};
    triBase["guideReadings"]=QVariantMap{{"R",triSet["R"]},{"G",triSet["G"]},{"B",retaken}};
    pair(GuideExposure(triBase,"G",triSet["G"].toMap(),{},false),{"R","B"},{-20,10},{30,60});
    triBase["guideReadings"]=QVariantMap{{"R",triSet["R"]},{"B",retaken}};
    a=GuideExposure(triBase,"R",triSet["R"].toMap(),{},false);
    require(!a["allReady"].toBool()&&!a.contains("steps"),"collect all three before balancing film base");
    monoSet["R"]=monoTiff(117);
    mono["guideReadings"]=monoSet;
    direction(GuideExposure(mono,"G",monoSet["G"].toMap(),{},false),"R",1,2);
    monoSet["R"]=monoTiff(255);
    mono["guideReadings"]=monoSet;
    require(!GuideExposure(mono,"B",monoSet["B"].toMap(),{},false)["allReady"].toBool(),
            "clipping in another channel blocks completion");
    mono.remove("guideReadings");
    require(GuideExposure(mono,"G",green,{},false)["state"]=="check","reject Bayer as Y");
    a=GuideExposure(panel,"R",raw(230,10,5),green,true);
    require(a["state"]=="limit"&&a["nextShutter"].toString().isEmpty()&&!a.contains("nextLevel"),
            "verification holds exposure and reports drift");
    require(GuideExposure(fixed,"MIX",raw(201,199,201),{},true)["state"]=="ready","on-target verification");
    a=GuideExposure(panel,"G",update(green,0,"scanClip",.001),{},true);
    require(a["state"]=="check"&&a["nextShutter"].toString().isEmpty()&&!a.contains("nextLevel"),
            "clipped verification must not mix settings");
}

void responseTests(){
    auto fine=AdviseLight("fine",false,sample,{},knobs);
    require(fine["ok"].toBool(),"T02 additivity");
    checkValues(fine["predicted"],{.66,.62,.58},"T02 cross-responses");
    checkValues(fine["matrix"].toList().value(1),{.04,.50,.08},"T02 green averaging");
    require(fine["matrix4"].toList().size()==4,"T02 four rows");
    light_advice::Response a{};
    for(int i=0;i<4;++i){
        auto row=fine["matrix4"].toList()[i].toList();
        for(int j=0;j<3;++j)a[i][j]=row[j].toDouble();
    }
    const auto high=light_advice::predict(a,{},{1.6,1.6,1.6});
    require(high[0]>1 && std::abs(high[0]-1.056)<1e-10,"T02 scaled mix exceeds range");
    auto background=sample;
    background["ambient"]=frame(.01,.01,.01);
    background["MIX"]=frame(.64,.60,.56);
    fine=AdviseLight("fine",false,background,{},knobs);
    require(fine["ok"].toBool(),"ambient adjustment");
    checkValues(fine["predicted"],{.64,.60,.56},"ambient added back exactly once");

    auto weak=sample;
    weak["B"]=frame(.02,.08,.40);
    weak["MIX"]=frame(.66,.62,.48);
    fine=AdviseLight("fine",false,weak,{},knobs);
    checkValues(fine["ratios"],{1,1,1.10},"relative output, capped first step");
    require(!AdviseLight("fine",false,weak,{},{40,50,100}).contains("ratios"),"maximum lamp");
    weak["MIX"]=frame(.66,.62,.43);
    fine=AdviseLight("fine",false,weak,{},knobs);
    require(!fine["ok"].toBool()&&!fine.contains("ratios"),"unexpected shared power loss");

    auto quick=AdviseLight("quick",false,sample,{},knobs);
    require(quick["ok"].toBool()&&!quick.contains("ratios")&&!quick.contains("gains")&&
            !quick.contains("spread"),"MIX alone not a white balance or response matrix");
    auto split=change(change(sample,"MIX",1,"mean",.7),"MIX",2,"mean",.54);
    fine=AdviseLight("fine",false,split,{},knobs);
    require(!fine["ok"].toBool()&&fine["greenWarning"].toBool(),"T03 green discrepancy");
    checkValues(fine["residual"],{0,0,0},"T03 merged green alone conceals mismatch");
    require(fine["residual4"].toList()[1].toDouble()>.03,"T03 retain green site error");
    require(!AdviseLight("quick",false,change(sample,"MIX",2,"clip",.001),{},knobs)["ok"].toBool(),
            "T03 G2 clipped");
    require(!AdviseLight("tri",false,change(sample,"R",2,"scanClip",.001),{.5,.4,.32},knobs)["ok"].toBool(),
            "T03 weak cross-response clipped in scan");
    require(!AdviseLight("quick",true,sample,{},knobs)["ok"].toBool(),"T05 no MIX for mono");
    require(!AdviseLight("quick",false,change(sample,"MIX",0,"uniformity",.5),{},knobs)["ok"].toBool(),
            "T06 non-uniform ROI");
    require(!AdviseLight("quick",false,change(sample,"MIX",0,"white",512),{},knobs)["ok"].toBool(),
            "T06 invalid range");
    require(!AdviseLight("quick",false,change(sample,"MIX",3,"mean",0),{},knobs)["ok"].toBool(),
            "T06 no signal");
    require(!AdviseLight("quick",false,change(sample,"MIX",3,"p999",std::numeric_limits<double>::quiet_NaN()),{},knobs)["ok"].toBool(),
            "T06 non-finite statistics");
    require(AdviseLight("quick",false,change(sample,"MIX",3,"scanP999",.95),{},knobs)["highlightWarning"].toBool(),
            "scan headroom warning");
}

void singleMixTests(){
    auto filmFrame=frame(65./255,200./255,72./255);
    filmFrame["balancePeaks"]=QVariantList{198./255,200./255,202./255};
    filmFrame["balanceGuard"]=210./255;
    auto filmReport=AdviseLight("quick",false,{{"MIX",filmFrame}},{},knobs,{},true,true);
    require(filmReport["pointTarget"]==200&&filmReport["pointAligned"].toBool()&&
            !filmReport["highlightWarning"].toBool()&&filmReport["highlights"].toList()==QVariantList{198,200,202}&&
            filmReport["messageZh"].toString().contains("保存参数")&&
            filmReport["message"].toString().contains("save these settings")&&
            !filmReport["messageZh"].toString().contains("复测")&&
            filmReport["messageZh"].toString().contains("不适合制作 DCP 或 ICC"),
            "use MIX peaks, finish directly and keep the film-base warning");
    filmFrame["balancePeaks"]=QVariantList{1.1,1.2,1.3};
    const auto over=AdviseLight("quick",false,{{"MIX",filmFrame}},{},knobs,{},false,true);
    require(!over["ok"].toBool()&&!over["pointAligned"].toBool(),"over-range peaks cannot pass as matched 255s");
    // Legacy callers still use the original average-based checks.
    // One MIX, no separate lamp measurements. Green is the mean of both sites.
    const QVariantMap mix={{"MIX",frame(.6,.4,.3)}};
    const auto greens=change(change(mix,"MIX",1,"mean",.395),"MIX",2,"mean",.405);
    auto panel=AdviseLight("quick",false,greens,{},knobs);
    checkValues(panel["mix"],{.6,.4,.3},"MIX reports sensor means in RGB order");
    require(panel["ok"].toBool()&&panel["messageZh"].toString().contains("略调高 B 灯")&&
            panel["message"].toString().contains("raising the B light")&&
            panel["message"].toString().contains("DCP, ICC or CCM")&&
            !panel.contains("matrix4")&&!panel.contains("trialMix"),"panel: directional advice and separate chart shot");

    auto base=AdviseLight("quick",false,mix,{},{50,100,100},{},true);
    require(base["ok"].toBool()&&base["message"].toString().contains("lowering the R light")&&
            base["messageZh"].toString().contains("不适合制作 DCP 或 ICC")&&
            !base.contains("ratios")&&!base.contains("gains"),"film base: maxed weak lamp and profiling warning");
    auto balanced=AdviseLight("quick",false,{{"MIX",frame(.2,.2,.2)}},{},knobs,{},true);
    require(!balanced["message"].toString().contains("longer exposure")&&
            !balanced["message"].toString().contains("custom WB"),"low, balanced film-base exposure");

    auto high=AdviseLight("quick",false,change(mix,"MIX",1,"scanP999",.9),{},knobs);
    auto split=AdviseLight("quick",false,change(mix,"MIX",1,"mean",.49),{},knobs);
    auto off=AdviseLight("quick",false,mix,{},{50,100,0});
    require(high["highlightWarning"].toBool()&&split["greenWarning"].toBool()&&
            off["messageZh"].toString().contains("开启三色灯"),"MIX warnings");
    for(const auto& warning:{high,split,off})
        require(!warning["message"].toString().contains("raising the")&&
                !warning["messageZh"].toString().contains("略调高"),"do not raise lights when readings are suspect");
}

void balanceTests(){
    auto fit=AdviseLight("tri",false,sample,{.50,.40,.32},knobs);
    require(fit["ok"].toBool()&&!fit.contains("spread"),"T04 initial fit not a verification");
    checkValues(fit["gains"],{.64,.80,1},"T04 use actual composite, not diagonal");
    checkValues(fit["balanced"],{.32,.32,.32},"T04 balance");
    auto gains=fit["gains"].toList();
    auto repeat=AdviseLight("tri",false,sample,{.501,.401,.321},knobs,gains);
    require(repeat["ok"].toBool()&&repeat["spread"].toDouble()<.02,"T04 held gains");
    repeat=AdviseLight("tri",false,sample,{.45,.40,.32},knobs,gains);
    require(!repeat["ok"].toBool()&&repeat["spread"].toDouble()>.02,"T04 reject drift, never refit");
    checkValues(repeat["gains"],{.64,.80,1},"T04 original gains");
    require(!AdviseLight("tri",false,sample,{.5,.4,0},knobs)["ok"].toBool(),"T06 reject near-zero gain fit");
    const QVariantMap gray{{"planes",QVariantList{plane("Y",.5)}}};
    require(AdviseLight("tri",true,{{"R",gray},{"G",gray},{"B",gray}},{.5,.5,.5},knobs)["ok"].toBool(),
            "T05 accept assigned mono exposures");
    require(!AdviseLight("tri",true,{{"R",gray},{"B",gray}},{.5,.5,.5},knobs)["ok"].toBool(),
            "T07 missing role");
}

void matrixTest(){
    const std::array<Triple,3> matrix={{{1.1,-.1,0},{0,1,0},{0,.1,.9}}};
    const Triple d={2,.8,.5};
    bool diverged=false;
    for(double gray:{.02,.2,.5,.8})for(auto row:matrix){
        double baseline=0,linear=0,clamped=0;
        for(int i=0;i<3;++i){
            baseline+=row[i]*gray;
            linear+=row[i]/d[i]*(gray*d[i]);
            clamped+=row[i]/d[i]*std::min(1.,gray*d[i]);
        }
        require(std::abs(baseline-linear)<1e-10,"T10 equivalent in linear domain");
        diverged|=std::abs(baseline-clamped)>.01;
    }
    require(diverged,"T10 clipping breaks matrix equivalence");
}
}
int main(){
    exposureGuideTests();responseTests();singleMixTests();balanceTests();matrixTest();
    std::puts("PASS light advice: exposure guide, MIX, dual green, ambient, held gains, monochrome, invalid input and matrix guards");
    return 0;
}
