#pragma once
#include <algorithm>
#include <cmath>
#include <QXmlStreamReader>
#include <QDir>
#include <QFile>
#include <QRegularExpression>
#include <QVariantMap>
#include <opencv2/core.hpp>
#include "softloaf_trichrome/source_metadata.hpp"
namespace softloaf::trichrome::desktop::optics {
inline QString key(QString s){
    static const QRegularExpression punctuation("[^a-z0-9.+]");
    return s.toLower().remove(punctuation);
}
inline QString makerKey(QString s){
    static const QRegularExpression suffix("(corporation|corp|inc|coltd)\\.*$");
    return key(s).remove(suffix);
}
struct Entry {
    QString make,model,name,id;
    QStringList mounts,makers,names;
    double crop=0;
    QList<QVariantMap> samples;
    bool rect=true;
    void indexNames(){
        const auto maker=makerKey(make);
        makers<<maker;
        makers.removeAll(QString());
        makers.removeDuplicates();
        name=!maker.isEmpty()&&key(model).startsWith(maker)?model:(make+" "+model).trimmed();
        const auto alternates=names;
        names.clear();
        for(auto label:alternates){
            const auto normalized=key(label);
            if(normalized.isEmpty()||normalized=="fixedlens")continue;
            names<<normalized;
            for(const auto& brand:makers){
                if(normalized.startsWith(brand)){
                    if(normalized.size()>brand.size())names<<normalized.mid(brand.size());
                }else names<<(brand+normalized);
            }
        }
        names.removeDuplicates();
    }
};
struct Catalog {
    QList<Entry> cameras,lenses;
    void parse(const QString& file){
        QFile f(file);if(!f.open(QIODevice::ReadOnly))return;
        QXmlStreamReader xml(&f);
        if(!xml.readNextStartElement()||xml.name()!=u"lensdatabase")return;
        int ordinal=0;
        while(xml.readNextStartElement()){
            bool camera=xml.name()==u"camera";
            if(!camera&&xml.name()!=u"lens"){xml.skipCurrentElement();continue;}
            Entry e;
            while(xml.readNextStartElement()){
                auto name=xml.name().toString();
                const auto lang=xml.attributes().value("lang").toString();
                if(!lang.isEmpty()&&lang!="en")xml.skipCurrentElement();
                else if(name=="model"){
                    const auto text=xml.readElementText().trimmed();
                    if(lang.isEmpty())e.model=text;
                    e.names<<text;
                }
                else if(name=="maker"){
                    const auto text=xml.readElementText().trimmed();
                    if(lang.isEmpty())e.make=text;
                    e.makers<<makerKey(text);
                }
                else if(name=="type")e.rect=xml.readElementText()=="rectilinear";
                else if(name=="mount")e.mounts<<xml.readElementText();
                else if(name=="cropfactor")e.crop=xml.readElementText().toDouble();
                else if(name=="calibration"){
                    while(xml.readNextStartElement()){
                        QVariantMap m{{"kind",xml.name().toString()}};
                        for(auto a:xml.attributes())m[a.name().toString()]=a.value().toString();
                        e.samples<<m;
                        xml.skipCurrentElement();
                    }
                }else xml.skipCurrentElement();
            }
            if(e.model.isEmpty()||e.crop<=0||e.mounts.empty())continue;
            e.indexNames();
            if(camera)cameras<<e;
            else if(e.rect&&!e.samples.empty()){
                // Bind the selection to the catalogue entry, not a filtered row index.
                e.id=file.section('/',-1)+":"+QString::number(++ordinal)+":"+key(e.name)+":"+QString::number(e.crop);
                lenses<<e;
            }
        }
    }
    Catalog(){
        QDir d(":/lensdb");
        for(auto s:d.entryList({"*.xml"},QDir::Files))parse(d.filePath(s));
    }
    const Entry* cameraFor(const SourceCaptureMetadata& ex)const{
        const auto model=key(QString::fromStdString(ex.model)),make=makerKey(QString::fromStdString(ex.make));
        const Entry* camera=nullptr;
        for(const auto& e:cameras){
            if(!e.names.contains(model)||(!make.isEmpty()&&!e.makers.contains(make)))continue;
            // More than one camera name may normalize to this string.
            if(camera&&(camera->mounts!=e.mounts||camera->crop!=e.crop))return nullptr;
            camera=&e;
        }
        return camera;
    }
};
struct Samples {
    QVariantMap dist,ca,vig;
    bool empty()const{return dist.empty()&&ca.empty()&&vig.empty();}
};
inline Samples samplesFor(const Entry& lens,const SourceCaptureMetadata& ex){
    Samples out;
    if(!(ex.focal_length>0)||!std::isfinite(ex.focal_length))return out;
    for(const auto& m:lens.samples){
        if(std::abs(m["focal"].toDouble()-ex.focal_length)>.5)continue;
        const auto mod=m["model"].toString();
        if(m["kind"]=="distortion"&&(mod=="ptlens"||mod=="poly3"||mod=="poly5"))out.dist=m;
        if(m["kind"]=="tca"&&(mod=="poly3"||mod=="linear"))out.ca=m;
        if(m["kind"]=="vignetting"&&mod=="pa"&&ex.aperture>0&&
           std::abs(m["aperture"].toDouble()-ex.aperture)<.1&&
           (out.vig.empty()||m["distance"].toDouble()<out.vig.value("distance").toDouble()))out.vig=m;
    }
    return out;
}
inline QString correct(cv::Mat& pixels,const SourceCaptureMetadata& ex,const QVariantMap& options,
                       bool flat,QVariantMap* detail,bool includeCandidates=false,const QString& frameId={}){
    (*detail)["flat"]=flat;
    for(auto k:{"dist","ca","vig","distAvailable","caAvailable","vigAvailable"})(*detail)[k]=false;
    for(auto k:{"matchedName","lensId","lensOptions"})detail->remove(k);
    const bool dist=options.value("dist").toBool(),ca=options.value("ca").toBool();
    const bool vig=options.value("vig").toBool()&&!flat;
    const bool active=dist||ca||vig;

    static const Catalog db;
    const auto* camera=db.cameraFor(ex);
    const auto target=key(QString::fromStdString(ex.lens_model));
    const auto maker=makerKey(QString::fromStdString(ex.lens_make));
    const auto compatible=[camera](const Entry& e){
        if(!camera||std::abs(camera->crop-e.crop)>.06)return false;
        return std::any_of(camera->mounts.cbegin(),camera->mounts.cend(),
                           [&](const auto& mount){return e.mounts.contains(mount);});
    };
    // Identification is independent of correction switches. A unique exact
    // match always wins, even over an old manual selection or a saved recipe.
    const Entry* lens=nullptr;
    bool ambiguous=false;
    if(camera&&!target.isEmpty())for(const auto& e:db.lenses){
        if(!e.names.contains(target)||(!maker.isEmpty()&&!e.makers.contains(maker))||!compatible(e))continue;
        if(lens){ambiguous=true;lens=nullptr;break;}
        lens=&e;
    }
    (*detail)["match"]=lens?"found":ambiguous?"ambiguous":"unknown";
    (*detail)["knownBody"]=bool(camera);
    if(!lens){
        const auto manual=!frameId.isEmpty()&&options.value("lensFrame").toString()==frameId?
            options.value("lens").toString():QString();
        QVariantList candidates;
        if(includeCandidates||!manual.isEmpty())for(const auto& e:db.lenses){
            // If the body is absent from the catalogue, never auto-apply.
            // Offer explicit choices with crop and mount for manual verification.
            if((!includeCandidates&&manual!=e.id)||(camera&&!compatible(e)))continue;
            const auto sample=samplesFor(e,ex);
            if(sample.empty())continue;
            if(manual==e.id){
                lens=&e;
                (*detail)["match"]="manual";
                (*detail)["lensId"]=e.id;
                if(!includeCandidates)break;
            }
            // Recommendations only change ordering. Even a single possible
            // candidate requires an explicit selection when EXIF is unclear.
            const bool recommended=e.names.contains(target)||(!maker.isEmpty()&&e.makers.contains(maker));
            const auto label=camera?e.name:e.name+" · "+e.mounts.join("/")+" · "+QString::number(e.crop)+"×";
            candidates<<QVariantMap{{"id",e.id},{"name",label},{"recommended",recommended},
                {"dist",!sample.dist.empty()},{"ca",!sample.ca.empty()},{"vig",!sample.vig.empty()}};
        }
        if(includeCandidates){
            std::sort(candidates.begin(),candidates.end(),[](const QVariant& a,const QVariant& b){
                const auto left=a.toMap(),right=b.toMap();
                const bool l=left["recommended"].toBool(),r=right["recommended"].toBool();
                if(l!=r)return l;
                return QString::compare(left["name"].toString(),right["name"].toString(),Qt::CaseInsensitive)<0;
            });
            (*detail)["lensOptions"]=candidates;
        }
    }
    if(!lens){
        if(!active)return flat?"Flat":"";
        return ambiguous?"Lens: ambiguous / skipped":"Lens: no exact match / skipped";
    }
    (*detail)["matchedName"]=lens->name;
    const auto sample=samplesFor(*lens,ex);
    (*detail)["distAvailable"]=!sample.dist.empty();
    (*detail)["caAvailable"]=!sample.ca.empty();
    (*detail)["vigAvailable"]=!sample.vig.empty();
    if(!active)return flat?"Flat":"";
    QVariantMap d=dist?sample.dist:QVariantMap{},t=ca?sample.ca:QVariantMap{},v=vig?sample.vig:QVariantMap{};
    (*detail)["dist"]=!d.empty();
    (*detail)["vig"]=!v.empty();
    (*detail)["ca"]=!t.empty();
    auto label=lens->model+" · "+(d.empty()?"":"Dist ")+(t.empty()?"":"CA ")+(flat?"Flat":v.empty()?"":"Vig");
    if((dist&&d.empty())||(ca&&t.empty())||(vig&&v.empty()))label+=" [partial / skipped]";
    if(d.empty()&&t.empty()&&v.empty())return label;
    const float cx=(pixels.cols-1)*.5f,cy=(pixels.rows-1)*.5f,unit=std::min(cx,cy);
    if(unit<=0)return "Lens: invalid size";
    if(!v.empty()){
        const float a=v["k1"].toFloat(),b=v["k2"].toFloat(),c=v["k3"].toFloat();
        cv::parallel_for_(cv::Range(0,pixels.rows),[&](cv::Range span){
            for(int y=span.start;y<span.end;y++){
                auto* p=pixels.ptr<cv::Vec3f>(y);
                for(int x=0;x<pixels.cols;x++){
                    float r=((x-cx)*(x-cx)+(y-cy)*(y-cy))/(cx*cx+cy*cy);
                    p[x]*=1.f/std::max(.2f,1+r*(a+r*(b+r*c)));
                }
            }
        });
    }
    if(d.empty()&&t.empty())return label;
    float a=d["a"].toFloat(),b=d["b"].toFloat(),c=d["c"].toFloat(),base=1-a-b-c,f=0;
    if(d["model"]=="poly3"){b=d["k1"].toFloat();base=1-b;}
    if(d["model"]=="poly5"){b=d["k1"].toFloat();f=d["k2"].toFloat();}
    float k[]={t.value("vr",t.value("kr",1)).toFloat(),1,t.value("vb",t.value("kb",1)).toFloat()};
    float u[]={t["cr"].toFloat(),0,t["cb"].toFloat()},w[]={t["br"].toFloat(),0,t["bb"].toFloat()};
    cv::Mat dest(pixels.size(),pixels.type());
    cv::parallel_for_(cv::Range(0,pixels.rows),[&](cv::Range span){
        for(int y=span.start;y<span.end;y++){
            auto* out=dest.ptr<cv::Vec3f>(y);
            for(int x=0;x<pixels.cols;x++){
                float dx=x-cx,dy=y-cy,r=std::sqrt(dx*dx+dy*dy)/unit;
                float scale=base+r*(c+r*(b+r*(a+r*f)));
                r*=scale;
                for(int i=0;i<3;i++){
                    float s=scale*(k[i]+r*(u[i]+r*w[i]));
                    float xx=std::clamp(cx+s*dx,0.f,2*cx),yy=std::clamp(cy+s*dy,0.f,2*cy);
                    int l=std::min(int(xx),pixels.cols-2),j=std::min(int(yy),pixels.rows-2);
                    float h=xx-l,q=yy-j;
                    auto p=pixels.ptr<cv::Vec3f>(j)+l,z=pixels.ptr<cv::Vec3f>(j+1)+l;
                    out[x][i]=(p[0][i]*(1-h)+p[1][i]*h)*(1-q)+(z[0][i]*(1-h)+z[1][i]*h)*q;
                }
            }
        }
    });
    pixels=dest;
    return label;
}
}
