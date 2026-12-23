#include "light_meter.hpp"
#include "light_advice.hpp"
#include "light_fixture.hpp"
#include <QCoreApplication>
#include <QFileInfo>
#include <cmath>
#include <iomanip>
#include <iostream>

namespace meter = softloaf::trichrome::desktop;
namespace {
using light_fixture::require;
using light_fixture::fixture;
using light_fixture::ScannerPattern;

QVariantList read(QString path,bool mono=false,QRectF roi={},QRectF scan={}) {
    auto r=meter::MeasureLightRaw(path,mono,roi,scan);
    const auto error=r.data["error"].toString();
    require(error.isEmpty(),(QFileInfo(path).fileName()+": "+error).toStdString());
    require(!r.preview.isNull(),"no preview");
    auto planes=r.data["planes"].toList();
    require(planes.size()==(mono?1:4),"plane count");
    return planes;
}
void check(const QVariant& plane,const char* key,double expected) {
    auto m=plane.toMap();
    double value=m[key].toDouble();
    require(m.contains(key)&&std::abs(value-expected)<1e-8,
        m["name"].toString().toStdString()+" "+key+" expected "+std::to_string(expected)+" got "+std::to_string(value));
}

void monoPanel(const QTemporaryDir& tmp) {
    namespace advice=meter::light_advice;
    const auto raw=fixture(tmp,"monoHot",{8000,0,0,0},true,false,false,false,15872,false,true);
    const auto hot=advice::highlights(meter::MeasureLightRaw(raw,true).data,true,1);
    require(hot.code(1)==124&&hot.guard>.93&&!hot.clipped,
            "mono RAW: isolated maximum is a safety guard, not the panel level");
    const auto border=light_fixture::monoTiff(tmp,"border",32000,16,1,320,ScannerPattern::BrightBorder);
    const auto panel=meter::MeasureLightRaw(border,true).data;
    const auto signal=advice::highlights(panel,true,0);
    advice::Exposure exposure;
    advice::Feedback feedback;
    require(signal.code(0)==125&&signal.guard>.999&&!signal.clipped&&
            advice::read("R",panel,true,exposure,feedback),"near-white border is not clipping");
    const std::array<uint16_t,3> levels{55456,11184,26960};
    const std::array<int,3> codes{216,44,105};
    const QStringList lamps{"R","G","B"};
    QVariantMap charts;
    for(int i=0;i<3;++i){
        const auto file=light_fixture::monoTiff(tmp,"chart_"+lamps[i],levels[i],16,1,320,ScannerPattern::Chart);
        const auto data=meter::MeasureLightRaw(file,true).data;
        charts[lamps[i]]=data;
        const auto stats=advice::highlights(data,true,i);
        advice::Exposure e;
        advice::Feedback diagnosis;
        require(stats.code(i)==codes[i]&&stats.guard>.999&&!stats.clipped&&
                !advice::read(lamps[i],data,true,e,diagnosis)&&e.unevenPanel,
                "near-white borders on a chart must yield diagnostic levels, not three 255s");
    }
    const auto result=meter::AdviseLight("tri",true,charts,{.5,.5,.5},{50,100,50},{},false,true);
    require(!result.value("ok").toBool()&&result.value("messageZh").toString().contains("空白灯板"),
            "a chart cannot confirm a bare panel calibration");
}

void synthetic() {
    QTemporaryDir tmp;
    require(tmp.isValid(),"temporary folder");
    monoPanel(tmp);
    const std::array<uint16_t,4> values={8000,8192,15872,256};
    auto reference=fixture(tmp,"rggb",values);
    auto base=read(reference);
    check(base[0],"black",512);check(base[0],"white",15872);
    check(base[0],"mean",.4875);check(base[0],"median",.4875);
    check(base[0],"p999",.4875);check(base[0],"headroom",-std::log2(.4875));
    check(base[0],"count",640);check(base[0],"scanCount",16000);
    check(base[0],"uniformity",0);
    check(base[1],"mean",.5);check(base[1],"clip",0);
    check(base[2],"mean",1);check(base[2],"clip",1);check(base[2],"headroom",-1);
    check(base[3],"mean",-256./15360.);check(base[3],"headroom",-1);
    require(base==read(fixture(tmp,"wb",values,false,false,true)),"WB/rotation altered raw statistics");
    auto inverted=read(fixture(tmp,"bggr",values,false,true));
    for(int j=0;j<4;++j) check(inverted[j],"mean",base[j].toMap()["mean"].toDouble());
    auto edge=fixture(tmp,"scan",{8000,8000,8000,8000},false,false,false,true);
    auto full=read(edge);
    check(full[2],"clip",0);check(full[2],"scanClip",.05);check(full[2],"scanP999",1);
    check(full[2],"max",.4875);check(full[2],"scanMax",1);
    auto inner=read(edge,false,{},QRectF(.2,.2,.6,.6));
    check(inner[2],"scanClip",0);check(inner[2],"scanP999",.4875);
    check(inner[2],"scanMax",.4875);
    const auto point=fixture(tmp,"single",{8000,8000,8000,8000},false,false,false,false,15872,false,true);
    const auto spot=read(point,false,QRectF(.2,.2,.6,.6));
    check(spot[0],"p999",.4875);check(spot[0],"scanP999",.4875);
    check(spot[0],"max",14./15.);check(spot[0],"scanMax",14./15.);
    check(spot[1],"scanMax",.4875);
    const auto balance=meter::MeasureLightRaw(point,false).data;
    require(balance["balancePeaks"].toList()==QVariantList{124/255.,124/255.,124/255.},
            "one isolated point must not steer the balance");
    const auto bins=balance["balanceHistogram"].toList();
    require(bins.size()==3 && bins[0].toList().at(124).toInt()==15999 &&
            bins[1].toList().at(124).toInt()==32000,"pool the two green phases and count scan pixels");
    // Neutral after gains (4, 1, 4/3). The sensor planes remain unequal.
    const auto neutral=meter::MeasureLightRaw(fixture(tmp,"neutral",{3392,12032,12032,9152},false,false,true),false);
    require(neutral.preview.size()==QSize(320,200)&&neutral.preview.pixel(160,100)==qRgb(221,221,221),
            "as-shot preview should be neutral at its original sensor orientation and brightness");
    require(neutral.data["balancePeaks"].toList()==QVariantList{191/255.,191/255.,191/255.},
            "linear peaks should not inherit the preview gamma");
    check(neutral.data["planes"].toList().at(0),"mean",.1875);
    check(neutral.data["planes"].toList().at(3),"mean",.5625);
    const auto tinted=meter::MeasureLightRaw(fixture(tmp,"wbPeaks",{5000,5500,5500,2400},false,true,true),false);
    require(tinted.preview.pixel(160,100)==qRgb(255,145,103),
            "preserve real tint and clip only the displayed highlight in BGGR");
    const auto& wb=tinted.data;
    require(wb["balanceAsShot"].toBool() && wb["balancePeaks"].toList()==QVariantList{298/255.,83/255.,42/255.},
            "as-shot balance must retain over-range peaks in BGGR");
    require(wb["balanceGuard"].toDouble()>1 && wb["planes"].toList()[0].toMap()["scanClip"].toDouble()==0,
            "WB range is not sensor clipping");
    const auto corner=read(point,false,QRectF(.1,.1,.2,.2),QRectF(0.,0.,.4,.4));
    check(corner[0],"scanMax",.4875);
    auto mono=fixture(tmp,"mono",{8000,0,0,0},true);
    auto y=read(mono,true);check(y[0],"mean",.4875);check(y[0],"count",2560);
    const auto grayscale=meter::MeasureLightRaw(mono,true);
    require(!grayscale.data.contains("balancePeaks")&&grayscale.preview.pixel(160,100)==qRgb(178,178,178),
            "mono retains the original grayscale preview without an RGB histogram");
    check(y[0],"max",.4875);check(y[0],"scanMax",.4875);
    auto invalid=[&](const QString& f,bool isMono,QRectF roi={},QRectF scan={}){
        auto result=meter::MeasureLightRaw(f,isMono,roi,scan);
        require(!result.data["error"].toString().isEmpty() && result.data["planes"].toList().empty(),
                ("invalid sample was accepted: "+QFileInfo(f).fileName()).toStdString());
    };
    invalid(reference,true);invalid(mono,false);
    invalid(reference,false,{.1,.1,.001,.001});
    invalid(reference,false,{.1,.1,.2,.2},{.35,.35,.3,.3});
    invalid(fixture(tmp,"bad_levels",values,false,false,false,false,512),false);
    const auto scanner=light_fixture::monoTiff(tmp,"测试_1R",12345,16,1,320,ScannerPattern::ClippedSpot);
    const auto clipped=meter::light_advice::highlights(meter::MeasureLightRaw(scanner,true).data,true,0);
    require(clipped.code(0)==48&&clipped.clipped&&clipped.guard==1.,
            "a robust panel reading must not hide a clipped site");
    auto area=QRectF(156./320.,96./200.,8./320.,8./200.);
    auto tiff=read(scanner,true,area,area);
    check(tiff[0],"white",65535);check(tiff[0],"count",64);
    check(tiff[0],"mean",(12345.*63.+65535.)/(64.*65535.));check(tiff[0],"clip",1./64.);
    check(tiff[0],"median",12345./65535.);
    auto gray=light_fixture::monoTiff(tmp,"eight",80,8);
    const auto shortName=tmp.filePath("eight.TIF");
    require(QFile::rename(gray,shortName),"rename test TIFF");
    auto eight=read(shortName,true);
    check(eight[0],"mean",80./255.);check(eight[0],"white",255);
    invalid(scanner,false);
    invalid(light_fixture::monoTiff(tmp,"rgb",10000,16,3),true);
    require(QFile::resize(scanner,150),"truncate test TIFF");
    invalid(scanner,true);
    std::cout<<"PASS mono TIFF: 8/16 bit, Unicode, 8x8 integer mean, clip, mismatched sensor, color and incomplete rejected\n";
    std::cout<<"PASS light metering: RGGB, BGGR, true monochrome, WB, orientation, black/white, G2 clipping, isolated peak, ROI and scan guards\n";
}

bool probe(const QString& file,bool mono){
    auto result=meter::MeasureLightRaw(file,mono);
    auto& d=result.data;
    std::cout<<QFileInfo(file).fileName().toStdString()<<" "<<d["cfa"].toString().toStdString()
             <<" "<<d["rawBits"].toInt()<<" bit";
    if(!d["error"].toString().isEmpty()){
        std::cout<<"  "<<d["error"].toString().toStdString()<<"\n";return false;
    }
    require(!result.preview.isNull(),"no preview");
    const auto center=result.preview.pixel(result.preview.width()/2,result.preview.height()/2);
    std::cout<<"  preview center RGB "<<qRed(center)<<" "<<qGreen(center)<<" "<<qBlue(center)<<"\n";
    if(mono){
        const auto panel=meter::light_advice::highlights(d,true,0);
        meter::light_advice::Exposure e;
        meter::light_advice::Feedback diagnostic;
        const auto valid=meter::light_advice::read("R",d,true,e,diagnostic);
        std::cout<<"  mono panel code "<<panel.code(0)<<" uneven "<<e.unevenPanel
                 <<" clipped "<<panel.clipped<<" blackClip "<<e.blackClipped<<" signalValid "<<valid<<"\n";
    }
    std::cout<<"  mean median p999 max headroomEV clip% scanP999 scanMax scanClip% uniformity\n";
    for(auto key:{"balanceGains","balancePeaks"}){
        std::cout<<key;
        for(auto value:d[key].toList())std::cout<<" "<<(QString(key)=="balancePeaks"?255.:1.)*value.toDouble();
        std::cout<<"\n";
    }
    for(const auto& record:d["planes"].toList()){
        auto m=record.toMap();
        std::cout<<"  "<<m["name"].toString().toStdString()<<" ["<<m["black"].toInt()<<","<<m["white"].toInt()<<"]";
        for(auto key:{"mean","median","p999","max","headroom","clip","scanP999","scanMax","scanClip","uniformity"}){
            double scale=QString(key).endsWith("clip",Qt::CaseInsensitive)?100.:1.;
            std::cout<<" "<<std::fixed<<std::setprecision(6)<<m[key].toDouble()*scale;
        }
        std::cout<<"\n";
    }
    return true;
}
} // namespace

int main(int argc,char** argv){
    QCoreApplication app(argc,argv);
    try{
        if(argc==1){synthetic();return 0;}
        bool mono=false,ok=true;
        for(const auto& arg:app.arguments().mid(1)){
            if(arg=="--mono")mono=true;
            else if(arg=="--bayer")mono=false;
            else if(!probe(arg,mono))ok=false;
        }
        return ok?0:1;
    }catch(const std::exception& e){std::cerr<<"FAIL light meter: "<<e.what()<<"\n";return 1;}
}
