#include "light_delivery.hpp"
#include <QCryptographicHash>
#include <cstdio>
#include <cstdlib>
#include <limits>

using softloaf::trichrome::desktop::CheckLightDelivery;

namespace {
void require(bool ok,const char* reason){
    if(!ok){std::fprintf(stderr,"FAIL %s\n",reason);std::exit(1);}
}
QVariantMap file(QString role,int seconds,double exposure,const QVariantList& wb){
    QVariantMap capture{{"available",true},{"model","Camera"},{"body_serial","1234"},
        {"iso",100},{"f_number",5.6},{"focal_length_mm",105.0},{"exposure_seconds",exposure},
        {"date_time_original",QString("2026:12:13 11:18:%1").arg(seconds,2,10,QChar('0'))}};
    QVariantList planes;
    for(auto name:{"R","G1","G2","B"})
        planes.append(QVariantMap{{"name",name},{"mean",.42},{"p999",.55},{"scanP999",.75},
                                  {"clip",0},{"scanClip",0},{"count",10000}});
    return {{"capture",capture},{"path",role+".arw"},{"wb",wb},{"planes",planes},
            {"hash",QString::fromLatin1(QCryptographicHash::hash(role.toUtf8(),QCryptographicHash::Sha256).toHex())}};
}
QVariantMap change(QVariantMap group,QString key,QString field,QVariant value){
    auto frame=group.value(key).toMap();
    if(field=="wb"||field=="hash"||field=="path"||field=="planes"||field=="orderConfirmed")frame[field]=value;
    else{
        auto capture=frame["capture"].toMap();
        capture[field]=value;
        frame["capture"]=capture;
    }
    group[key]=frame;
    return group;
}
void rejected(const QString& model,const QVariantMap& files,const char* why){
    auto status=CheckLightDelivery(model,files);
    require(!status["ok"].toBool()&&status["submission"].toStringList().isEmpty()&&
            !status["message"].toString().isEmpty()&&!status["messageZh"].toString().isEmpty(),why);
}
}
int main(){
    QVariantMap air{{"wbMix",file("wbMix",10,1./500,{1.,1.,1.,1.})},
                    {"chartMix",file("chartMix",12,1./80,{2.,1.,1.5,0.})},
                    {"flatMix",file("flatMix",12,1./80,{4.,2.,3.,0.})}};
    auto ok=CheckLightDelivery("AIR",air);
    require(ok["ok"].toBool()&&ok["submission"].toStringList()==QStringList{"chartMix.arw","flatMix.arw"},
            "AIR: equal timestamps and scaled WB; local WB reference excluded");
    auto pro=air;
    pro["wbWhite"]=file("wbWhite",20,1./500,{1.,1.,1.,1.});
    pro["chartWhite"]=file("chartWhite",21,1./160,{1.7,1.,1.3,1.});
    pro["flatWhite"]=file("flatWhite",22,1./160,{1.7,1.,1.3,1.});
    ok=CheckLightDelivery("PRO",pro);
    require(ok["ok"].toBool()&&ok["submission"].toStringList()==QStringList{
           "chartMix.arw","flatMix.arw","chartWhite.arw","flatWhite.arw"},
            "PRO: different exposures and WB by group, two pairs only");
    rejected("PRO",air,"PRO cannot omit dedicated white");
    rejected("AIR",pro,"AIR cannot mix white and mixed");
    rejected("OTHER",air,"unknown model");
    rejected("AIR",change(air,"flatMix","hash",air["wbMix"].toMap()["hash"]),"renamed WB rejected");
    rejected("PRO",change(pro,"flatWhite","hash",air["flatMix"].toMap()["hash"]),"cross-setup duplicate");
    rejected("AIR",change(air,"flatMix","path","./chartMix.arw"),"reused path");
    rejected("AIR",change(air,"flatMix","date_time_original","2026:12:13 11:18:11"),"flat before chart");
    auto noDate=change(air,"flatMix","date_time_original","");
    rejected("AIR",noDate,"missing time requires manual review");
    require(CheckLightDelivery("AIR",noDate)["needsReview"].toBool(),"review flag");
    require(CheckLightDelivery("AIR",change(noDate,"flatMix","orderConfirmed",true))["ok"].toBool(),
            "explicit confirmation if no timestamp");
    rejected("PRO",change(pro,"chartWhite","exposure_seconds",1./80),"exposure mismatch");
    rejected("PRO",change(pro,"flatWhite","iso",0),"missing ISO");
    rejected("AIR",change(air,"chartMix","wb",QVariantList{1.,1.,1.,0.}),"WB changed");
    rejected("AIR",change(air,"flatMix","wb",QVariantList{}),"WB unavailable");
    rejected("PRO",change(pro,"wbWhite","body_serial","5678"),"different camera body");
    auto planes=air["flatMix"].toMap()["planes"].toList();
    auto green=planes[2].toMap();
    green["scanClip"]=.001;
    planes[2]=green;
    rejected("AIR",change(air,"flatMix","planes",planes),"G2 scan clipping");
    green["scanClip"]=std::numeric_limits<double>::quiet_NaN();
    planes[2]=green;
    rejected("PRO",change(pro,"flatWhite","planes",planes),"bad metrics");
    std::puts("PASS T09 delivery checks: AIR, PRO, duplicates, chronology, metadata, clipping and WB");
    return 0;
}
