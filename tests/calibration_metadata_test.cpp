#include <iostream>
#include <stdexcept>
#include <QCoreApplication>
#include <QFile>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QDir>
#include "ccm_calibration_controller.hpp"
#include <QThread>
#include "calibration_profile.hpp"
#include "source_metadata.hpp"
#include "export_writer.hpp"
#include "desktop_decoder.hpp"
#include <tiffio.h>
#include "softloaf_trichrome/dng_writer.hpp"
#include "softloaf_trichrome/trichrome_color_pipeline.hpp"

namespace tri = softloaf::trichrome;
namespace ccm = tri::ccm;
namespace desktop = tri::desktop;
namespace fs = std::filesystem;
void Require(bool value, const std::string& message) {
    if (!value) throw std::runtime_error(message);
}
QJsonArray Array(const auto& values) {
    QJsonArray a; for (double v : values) a.append(v); return a;
}
struct Fixture {
    ccm::ChartDefinition chart;
    std::array<ccm::ChannelSamples, 3> samples;
    QJsonObject json;
    cv::Mat image = cv::Mat(400, 600, CV_32FC3);
    Fixture() {
        chart.name = "Synthetic test only"; chart.rows = 4; chart.cols = 6;
        chart.white_patch_index = 0;
        QJsonArray patches;
        for (int i = 0; i < 24; ++i) {
            ccm::Vec3d rgb{.08 + (i * 7 % 13) * .04, .06 + (i * 3 % 11) * .05,
                          .07 + (i * 5 % 17) * .035};
            if (!i) rgb = {.7, .7, .7};
            ccm::ChartPatch p; p.name = std::to_string(i);
            p.xyz = ccm::MatMulVec(ccm::TargetToXyz(ccm::CcmTargetSpace::kLinearSrgbD65), rgb);
            chart.patches.push_back(p);
            patches.append(QJsonObject{{"name", QString::number(i)}, {"xyz", Array(p.xyz)}});
            const ccm::Vec3d native{.5*rgb[0]+.03*rgb[1], .7*rgb[1]+.04*rgb[2], .3*rgb[2]+.02*rgb[0]};
            for (int c=0;c<3;++c) { samples[c].ok=true; samples[c].values.push_back(native[c]); }
            image(cv::Rect((i%6)*100,(i/6)*100,100,100)).setTo(cv::Scalar(native[0],native[1],native[2]));
        }
        json = {{"name", "Synthetic test only"}, {"rows",4}, {"cols",6},
                {"white_patch_index",0}, {"reference_type","xyz"}, {"patches",patches}};
    }
};
void CoreRoundtrip() {
    Fixture f;
    auto r = ccm::SolveCcm(f.chart, f.samples[0], f.samples[1], f.samples[2], ccm::CcmTargetSpace::kLinearSrgbD65);
    Require(r.ok, r.reason);
    Require(r.delta_e_mean < 0.001, "synthetic fit should be exact");
    Require(r.delta_e_loo.size()==24 && r.delta_e_loo_mean<.001,"synthetic LOO must be exact");
    // Exercise the two film modes with a non-linear reference, independent
    // of the main camera fixture and its existing exact matrix assertions.
    auto chart=f.chart;
    for(int i=1;i<24;++i) {
        chart.patches[i].xyz[0]*=1+.04*(i%3);
        chart.patches[i].xyz[1]*=1-.02*(i%4);
    }
    auto solve=[&](ccm::FitMode mode){ return ccm::SolveCcm(chart,f.samples[0],f.samples[1],f.samples[2],r.target,mode); };
    const auto baseline=solve(ccm::FitMode::Standard);
    const auto neg=solve(ccm::FitMode::Negative);
    const auto slide=solve(ccm::FitMode::Positive);
    Require(baseline.ok && neg.ok && slide.ok && neg.delta_e_loo.size()==24 && slide.delta_e_loo.size()==24,"RPCC solves");
    const auto xyz=ccm::TargetToXyz(r.target);
    for(ccm::Vec3d v: {ccm::Vec3d{.3,.1,.05},ccm::Vec3d{0,.33,.4},ccm::Vec3d{.14,.25,.55}}) {
        const auto a=ccm::MatMulVec(xyz,ccm::MatMulVec(baseline.matrix,v));
        const auto b=ccm::MatMulVec(xyz,ccm::Evaluate(neg.matrix,neg.roots,v));
        Require(std::abs(a[1]-b[1])<1e-8,"negative mode changed standard luminance");
        const auto s=ccm::Evaluate(slide.matrix,slide.roots,v);
        for(auto& value:v) value*=.25;
        const auto t=ccm::Evaluate(slide.matrix,slide.roots,v);
        for(int c=0;c<3;c++) Require(std::abs(s[c]*.25-t[c])<1e-10,"RPCC exposure scaling");
    }
    auto refs = ccm::ChartReferenceInTarget(f.chart, r.target);
    for (int i=0;i<24;++i) {
        const auto out = ccm::MatMulVec(r.matrix, {f.samples[0].values[i],f.samples[1].values[i],f.samples[2].values[i]});
        for (int c=0;c<3;++c) Require(std::abs(out[c]-refs[i][c]/r.reference_white_scale)<1e-8,
                                     "matrix must accept UNNORMALIZED native data");
    }
    QJsonObject o{{"version",2}, {"pipeline",desktop::kCalibrationPipeline},
        {"matrix_input","trichrome_native_linear"}, {"target_color_space","linear_srgb_d65"},
        {"matrix_3x3_row_major",Array(r.matrix)}, {"normalized_matrix",Array(r.normalized_matrix)},
        {"fixed_channel_gains",Array(r.fixed_channel_gains)}};
    o = QJsonDocument::fromJson(QJsonDocument(o).toJson()).object();
    std::array<double,9> restored; QString error;
    Require(desktop::ReadCalibrationMatrix(o,&restored,&error),error.toStdString());
    Require(restored==r.matrix,"JSON roundtrip changed effective matrix");
    auto v3=o;
    v3["version"]=3;
    const QJsonArray roi{64,48,0,0,64,48,0,0,0,0,0,0,0,0};
    const QJsonObject capture{{"sensor_roi",roi}};
    const QJsonArray records{capture,capture,capture};
    v3["sources"]=records;
    v3["chart_flat_field"]=QJsonObject{{"used","measured"},{"scope","chart_and_film"},{"sources",records}};
    desktop::chartfield::Maps maps;
    for(int i=0;i<3;i++) maps[i]=cv::Mat(24,32,CV_32F,cv::Scalar(1.+i*.25));
    v3["film_flat"]=desktop::PackFilmFlat(maps,{64,48});
    desktop::FilmFlat decoded;
    Require(desktop::ReadCalibrationMatrix(v3,&restored,&error,&decoded),"measured map roundtrip");
    cv::Mat field(48,64,CV_32FC3,cv::Scalar(.25,.25,.25));
    Require(decoded.apply(field,false) && field.at<cv::Vec3f>(0,0)==cv::Vec3f(.25,.3125,.375),
            "measured map channel order");
    cv::Mat half(24,32,CV_32FC3,cv::Scalar(.25,.25,.25));
    Require(!decoded.apply(half,false) && decoded.apply(half,true),"preview/full dimensions");
    auto broken=v3["film_flat"].toObject();
    broken["sha256"]="corrupt";
    v3["film_flat"]=broken;
    Require(!desktop::ReadCalibrationMatrix(v3,&restored,&error),"corrupt flat accepted");
    auto invalid=o; invalid["version"]=1;
    Require(!desktop::ReadCalibrationMatrix(invalid,&restored,&error),"v1 must be rejected");
    invalid=o; invalid["fixed_channel_gains"]=QJsonArray{1,1,1};
    Require(!desktop::ReadCalibrationMatrix(invalid,&restored,&error),"inconsistent gains accepted");
    invalid=o; invalid["matrix_3x3_row_major"]=QJsonArray{"bad",0,0,0,1,0,0,0,1};
    Require(!desktop::ReadCalibrationMatrix(invalid,&restored,&error),"non-number accepted");
    auto bad=f.samples; bad[0].values[2]=1;
    Require(!ccm::SolveCcm(f.chart,bad[0],bad[1],bad[2],r.target).ok,"clipped patches accepted");
    bad=f.samples; bad[1]=bad[0]; bad[2]=bad[0];
    Require(!ccm::SolveCcm(f.chart,bad[0],bad[1],bad[2],r.target).ok,"rank deficient samples accepted");
    std::cout<<"PASS fixed-gain CCM roundtrip, clipping/rank/schema guards\n";
}
void SamplingGuards() {
    Fixture f;
    cv::Mat mono(400,600,CV_32FC1,cv::Scalar(.1));
    const std::array<cv::Point2d,4> corners={cv::Point2d(0,0),{600,0},{600,400},{0,400}};
    for(int i=0;i<24;++i) mono(cv::Rect(i%6*100+40,i/6*100+40,21,21)).setTo(.2);
    auto sample=ccm::SampleChannel(f.chart,mono,corners);
    Require(sample.ok && std::abs(sample.values[0]-.2)<1e-6,"20% centre mean");
    mono.at<float>(50,50)=.8;
    sample=ccm::SampleChannel(f.chart,mono,corners);
    Require(sample.ok&&std::abs(sample.values[0]-.2)<1e-6,"robust sampler must suppress isolated outlier");
    f.chart.sample_mean=true;
    sample=ccm::SampleChannel(f.chart,mono,corners);
    Require(std::abs(sample.values[0]-(.2+.6/441))<1e-6,"arithmetic mean must include all valid pixels");
    auto crossed=corners; std::swap(crossed[1],crossed[2]);
    Require(!ccm::SampleChannel(f.chart,mono,crossed).ok,"crossed corners accepted");
    auto outside=corners; for(auto& p:outside) p.x-=200;
    Require(!ccm::SampleChannel(f.chart,mono,outside).ok,"out of image accepted");
    mono(cv::Rect(40,40,21,21)).setTo(1);
    sample=ccm::SampleChannel(f.chart,mono,corners);
    Require(!sample.ok && sample.failed_patch==0,"clipped patch not identified");
    std::cout<<"PASS centre mean, geometry, clipped patch guards\n";
}
void It8Guards(const QString& root) {
    desktop::CcmCalibrationController controller;
    const QByteArray data="IT8.7/1\nILLUMINATION_NAME D50\nNUMBER_OF_SETS 4\nBEGIN_DATA_FORMAT\nSAMPLE_ID XYZ_X XYZ_Y XYZ_Z\nEND_DATA_FORMAT\nBEGIN_DATA\nA1 10 11 12\nA2 20 21 22\nB1 30 31 32\nB2 40 41 42\nEND_DATA\n";
    auto check=[&](QByteArray bytes,bool expected) {
        QFile f(root+"/reference.it8");Require(f.open(QIODevice::WriteOnly),"reference fixture"); f.write(bytes);f.close();
        Require(controller.loadChartDefinition(f.fileName())==expected,"IT8 validation");
    };
    check(data,true);
    auto invalid=data;invalid.replace("B2 40","A2 40");check(invalid,false);
    invalid=data;invalid.replace("20 21","bad 21");check(invalid,false);
    invalid=data;invalid.replace("D50","D55");check(invalid,false);
    invalid=data;invalid.replace("SETS 4","SETS 5");check(invalid,false);
    invalid=data;invalid.replace("\n","\r\n");check(invalid,true);
    std::cout<<"PASS IT8 duplicate/numeric/illuminant/count/CRLF guards\n";
}
void MetadataAndController(const QString& root) {
    Fixture f; QString error; std::string err;
    tri::ProjectTrichromeGroup group;
    const auto chartPath=root+"/target.json";
    QFile cf(chartPath); Require(cf.open(QIODevice::WriteOnly),"chart fixture open");
    cf.write(QJsonDocument(f.json).toJson()); cf.close();
    desktop::CcmCalibrationController controller;
    controller.setSensorMode("bayer");
    Require(controller.loadChartDefinition(chartPath),"chart load failed");
    for (int c=0;c<3;++c) {
        tri::dng::DngWriteOptions o;
        o.primaries=tri::dng::DngPrimaries::kSrgbD65;
        o.scale=1; o.storage_gamma=1; o.baseline_exposure=0;
        auto& m=o.source_metadata.representative;
        m.available=true; m.make="Test Camera"; m.model="Fixture Model";
        m.lens_make="Test Lens"; m.lens_model="Macro 100"; m.focal_length=100;
        m.shutter=.01*(c+1); m.iso=100; m.aperture=8;
        m.body_serial="BODY-TEST"; m.date_time_original="2026:10:19 12:34:56";
        const auto path=root+QString("/通道%1.dng").arg(c);
        Require(tri::dng::WriteLinearDng(f.image,fs::path(path.toStdU16String()),o,&err),err);
        tri::ProjectTrichromeSource source;
        source.role=std::array<std::string,3>{"red","green","blue"}[c];
        source.path=path.toStdString(); group.sources.push_back(source);
        const auto probed=desktop::ReadCaptureMetadata(fs::path(path.toStdU16String()));
        Require(probed.make==m.make && probed.model==m.model,"make/model not preserved through LibRaw");
        Require(std::abs(probed.shutter-m.shutter)<1e-6 && probed.aperture==8 && probed.iso==100,
                "EXIF exposure fields not readable");
        Require(probed.lens_model==m.lens_model && probed.body_serial==m.body_serial,"lens/body metadata lost");
        Require(probed.date_time_original==m.date_time_original,"EXIF wall-clock shifted");
        Require(controller.loadChannelImage(c,path),controller.statusText().toStdString());
    }
    const auto meta=desktop::MetadataForGroup(group,"bayer");
    Require(meta.representative.shutter>.019 && meta.representative.shutter<.021,"green EXIF representative");
    const auto provenance=QJsonDocument::fromJson(QByteArray::fromStdString(meta.provenance_json)).object();
    Require(provenance["sources"].toArray().size()==3,"all source captures must be embedded");
    auto reordered=group; std::reverse(reordered.sources.begin(),reordered.sources.end());
    Require(desktop::MetadataForGroup(reordered,"bayer").system_identity==meta.system_identity,"unstable identity");
    tri::ImageBuf native;
    native.data=f.image; native.state=tri::ColorState::kTrichromeNativeLinear;
    native.color_space=tri::kTrichromeNativeSpace;
    const auto output=root+"/merged.dng";
    Require(desktop::WriteNativeLinearExport(native,true,output,&error,meta),error.toStdString());
    const auto merged=desktop::ReadCaptureMetadata(fs::path(output.toStdU16String()));
    Require(merged.model==meta.representative.model && std::abs(merged.shutter-.02)<1e-6,
            "merged metadata not preserved");
    // Adding metadata must not transform/scale native stored samples.
    auto raw=std::make_unique<LibRaw>();
    Require(raw->open_file(output.toUtf8().constData())==LIBRAW_SUCCESS,"merged DNG open");
    const int unpack_result = raw->unpack();
    Require(unpack_result==LIBRAW_SUCCESS, std::string("merged DNG unpack: ")+libraw_strerror(unpack_result));
    Require(raw->imgdata.rawdata.color3_image || raw->imgdata.rawdata.color4_image,"merged DNG has no RGB buffer");
    for (int c=0;c<3;++c) {
        const auto v = raw->imgdata.rawdata.color3_image ? raw->imgdata.rawdata.color3_image[0][c]
                                                       : raw->imgdata.rawdata.color4_image[0][c];
        Require(std::abs(v/65535.-f.image.at<cv::Vec3f>(0,0)[c])<2./65535,
                "metadata changed native pixels");
    }
    Require(raw->unpack_thumb()==LIBRAW_SUCCESS,"LibRaw cannot unpack embedded thumbnail");
    Require(raw->imgdata.thumbnail.twidth > 0 && raw->imgdata.thumbnail.theight > 0 &&
            raw->imgdata.thumbnail.thumb && raw->imgdata.thumbnail.tlength > 0,
            "LibRaw thumbnail is missing");
    controller.setCorner(0,0,0); controller.setCorner(1,1,0);
    controller.setCorner(2,1,1); controller.setCorner(3,0,1);
    const auto uncalibrated=controller.previewDataUrl();
    Require(controller.solve(),controller.statusText().toStdString());
    Require(controller.beforePreviewDataUrl()==uncalibrated,"left side pre-applied calibration gains");
    const auto corrected=controller.previewDataUrl();
    Require(controller.afterPreviewDataUrl()==corrected,"right side does not show the applied preset");
    controller.setCorrectedPreview(false);
    Require(controller.previewDataUrl()!=corrected,"CCM preview switch unchanged");
    controller.setCorrectedPreview(true);
    Require(controller.previewDataUrl()==corrected,"CCM preview must be reversible");
    const auto quickSaved=controller.saveCalibration("name-only");
    Require(!quickSaved.isEmpty(),"name-only preset save failed: "+controller.statusText().toStdString());
    Require(QFileInfo(quickSaved).absoluteDir()==QDir(root+"/ccm"),"preset outside test directory");
    Require(controller.deleteCalibration(quickSaved),"temporary preset cleanup failed");
    controller.setProperty("setupNotes","synthetic light, R=20 G=30 B=40, fixed");
    const auto saved=controller.saveCalibration("roundtrip-test");
    Require(!saved.isEmpty(),controller.statusText().toStdString());
    QFile savedFile(saved); Require(savedFile.open(QIODevice::ReadOnly),"saved profile open");
    const auto profile=QJsonDocument::fromJson(savedFile.readAll()).object(); savedFile.close();
    Require(profile["version"]==4 && profile["film_mode"]=="negative","RPCC negative default");
    auto damaged=profile; damaged.remove("normalized_roots");
    ccm::Mat3d invalidMatrix{};
    Require(!desktop::ReadCalibrationMatrix(damaged,&invalidMatrix,&error),"incomplete RPCC preset");
    Require(profile["patch_diagnostics"].toArray().size()==24,"missing patch diagnostics");
    Require(profile["sample_estimator"].toString()=="median_3x3_smoothed","sampler not recorded");
    Require(profile["sample_corners_normalized"].toArray().size()==4,"portable geometry missing");
    const auto portable=root+"/portable.ccm.json";
    Require(controller.exportCalibration(saved,portable),"archive export");
    const auto imported=controller.importCalibration(portable);
    Require(!imported.isEmpty(),"archive import");
    Require(controller.deleteCalibration(imported),"archive test cleanup");
    std::array<double,9> matrix;
    Require(desktop::ReadCalibrationMatrix(profile,&matrix,&error),error.toStdString());
    Require(profile["sources"].toArray().size()==3 && !profile["reference_base64"].toString().isEmpty(),
            "source/reference context missing");
    Require(controller.validateCalibration(saved),controller.statusText().toStdString());
    auto captures=desktop::CapturesForGroup(group);
    Require(desktop::ValidateCalibrationCaptures(profile,captures,"bayer",&error),error.toStdString());
    auto changed=captures[1].toObject(); changed["exposure_seconds"]=.04; captures[1]=changed;
    Require(!desktop::ValidateCalibrationCaptures(profile,captures,"bayer",&error),"changed exposure accepted");
    Require(!desktop::ValidateCalibrationCaptures(profile,desktop::CapturesForGroup(group),"mono",&error),"changed sensor accepted");
    Require(QFile::remove(saved),"test profile cleanup failed");
    std::cout<<"PASS metadata EXIF/3 captures/identity/pixel roundtrip, controller save/load and condition guards\n";
}
void RealCapture(const QStringList& args) {
    // Optional: reference, R, G, B, new output directory. Does not install a
    // profile into the user's application; test application data is isolated.
    Require(args.size()==7,"sample arguments: reference R G B output-directory");
    const auto out=args[6];Require(!QFileInfo::exists(out),"use a NEW output directory");
    Require(QDir().mkpath(out),"output directory");
    desktop::CcmCalibrationController controller;
    Require(controller.loadChartDefinition(args[2]),controller.statusText().toStdString());
    for(int c=0;c<3;++c)Require(controller.loadChannelImage(c,args[3+c]),controller.statusText().toStdString());
    controller.flipHorizontal();
    // Visual alignment of this supplied No.000003 fixture, NOT autodetection.
    const std::array<cv::Point2d,4> corners={cv::Point2d(272.*8/9566,180.*8/6374),{922.*8/9566,180.*8/6374},{922.*8/9566,615.*8/6374},{272.*8/9566,615.*8/6374}};
    for(int i=0;i<4;++i)controller.setCorner(i,corners[i].x,corners[i].y);
    controller.setSampleRatio(.20);controller.setSampleMean(true);
    Require(controller.solve(),controller.statusText().toStdString());
    controller.setProperty("setupNotes","RGB PRO; blank-light adjusted; Sony A7R V + Sigma 105 Macro; ISO100 f/5.6 1/80. Actual R/G/B levels not provided. EXPERIMENTAL: training capture only.");
    const auto saved=controller.saveCalibration("000003 RGB PRO experimental");
    Require(!saved.isEmpty(),controller.statusText().toStdString());
    Require(controller.exportCalibration(saved,out+"/000003-experimental.ccm.json"),"sample archive");
    auto savePreview=[&](const QString& name) {
        const auto url=controller.previewDataUrl();QFile f(out+"/"+name);
        Require(f.open(QIODevice::WriteOnly),"preview open");
        f.write(QByteArray::fromBase64(url.mid(url.indexOf(',')+1).toLatin1()));
    };
    savePreview("ccm-on.jpg");controller.setCorrectedPreview(false);savePreview("ccm-off.jpg");
    std::cout<<"SAMPLE mean="<<controller.deltaEMean()<<" max="<<controller.deltaEMax()<<" LOO="<<controller.deltaELoo()<<"\n"<<controller.qualityWarning().toStdString()<<"\n";
    QFile profileFile(saved);Require(profileFile.open(QIODevice::ReadOnly),"profile read");
    const auto profile=QJsonDocument::fromJson(profileFile.readAll()).object();profileFile.close();
    desktop::CalibrationTransform preset;
    preset.context=profile;
    QString error;
    Require(desktop::ReadCalibrationMatrix(profile,&preset.matrix,&error,&preset.flat,&preset.roots),error.toStdString());
    Require(controller.deleteCalibration(saved),"temporary profile cleanup");
    controller.setSensorMode("mono"); // release the full-resolution calibration buffers
    std::array<cv::Mat,3> planes;
    tri::ProjectTrichromeGroup group;
    for(int c=0;c<3;++c) {
        desktop::DecodeOptions options;options.threads=6;
        auto image=desktop::DecodeLinear(fs::path(args[3+c].toStdU16String()),false,desktop::DecodeMode::kExport,options);
        Require(!image.empty(),"sample export decode");
        cv::Mat mono;cv::extractChannel(image.data,mono,c);
        cv::resize(mono,planes[c],cv::Size(2000,1333),0,0,cv::INTER_AREA);
        tri::ProjectTrichromeSource source;source.path=args[3+c].toStdString();
        source.role=std::array<std::string,3>{"red","green","blue"}[c];group.sources.push_back(source);
    }
    tri::ImageBuf native;cv::merge(planes.data(),3,native.data);
    native.state=tri::ColorState::kTrichromeNativeLinear;native.color_space=tri::kTrichromeNativeSpace;
    tri::TrichromeCalibration calibration;
    calibration.measured=true;calibration.id="sample-CCM-test-only";
    if(preset.highPrecision()) {
        preset.applyRpcc(native.data);
        calibration.native_to_xyz_d65=tri::color::RgbToXyzMatrix(tri::color::kSrgb);
    } else calibration.native_to_xyz_d65=tri::color::Mul(tri::color::RgbToXyzMatrix(tri::color::kSrgb),preset.matrix);
    const auto working=tri::PrepareTrichromeLinearOutput(native,calibration,false);
    const auto metadata=desktop::MetadataForGroup(group,"bayer");
    Require(desktop::WriteExportDng(working,out+"/CCM-2000px-verification.dng",&error,metadata),error.toStdString());
    Require(desktop::WriteExport(working,"prophoto_linear",16,out+"/CCM-2000px-linear-ProPhoto.tif",&error),error.toStdString());
    const auto reread=desktop::ReadCaptureMetadata(fs::path((out+"/CCM-2000px-verification.dng").toStdU16String()));
    Require(reread.model==metadata.representative.model && reread.lens_model==metadata.representative.lens_model &&
        std::abs(reread.shutter-metadata.representative.shutter)<1e-6 && reread.iso==100,"CCM DNG descriptive EXIF roundtrip");
    std::cout<<"PASS sample CCM DNG camera/lens/exposure roundtrip and linear TIFF write (2000x1333 verification files)\n";
}
static void StudioChart(const QStringList& a) {
    Require(a.size()==6,"--chart root 003.txt kind out");
    const QString kind=a[4];
    const QString folder=a[2]+"/色卡采样/";
    desktop::CcmCalibrationController c;
    c.setInputKind(kind);c.setSensorMode("bayer");
    Require(c.loadChartDefinition(a[3]),c.statusText().toStdString());
    for(bool flat:{false,true}) {
        const auto base=flat?QString("Flatfield"):QString("000003");
        QStringList files;
        if(kind=="tri") for(auto end:{"_1_R.ARW","_2_G.ARW","_3_B.ARW"}) files<<folder+"三合一/"+base+end;
        else files<<folder+base+(kind=="white"?"_White.ARW":"_RGB.ARW");
        c.loadTriplet(files,flat,kind=="tri"?"RGB":"");
        while(c.busy()) {QCoreApplication::processEvents();QThread::msleep(10);}
        if(!flat) {
            const auto count=kind=="tri"?3:1;
            Require(c.channelFiles().size()==count,"CCM physical file count");
            const auto data=c.beforePreviewDataUrl().section(',',1).toLatin1();
            auto image=QImage::fromData(QByteArray::fromBase64(data));
            Require(!image.isNull(),"No chart preview");
            // Only this 003 fixture has a blank patch left of the mask at 5%,50%.
            const auto white=image.pixelColor(image.width()/20,image.height()/2);
            std::cout<<"Uncalibrated panel sRGB: "<<white.red()<<" / "<<white.green()<<" / "<<white.blue()<<std::endl;
            if(kind!="tri"){
                const auto [lo,hi]=std::minmax({white.red(),white.green(),white.blue()});
                Require(lo>=230 && hi-lo<=12,"single-RAW panel is dark or tinted");
                const auto gray=image.pixelColor(image.width()*45/100,image.height()*29/100);
                const auto [low,high]=std::minmax({gray.red(),gray.green(),gray.blue()});
                Require(low>60 && high<240 && high-low<32,"gray patch not neutral in camera preview");
            }
            Require(image.save(a[5]+"/"+kind+"-uncalibrated.png"),"save preview");
        }
        if(flat&&!c.hasMeasuredFlat()) std::cout<<c.statusText().toStdString()<<std::endl;
        else Require(c.allChannelsLoaded(),c.statusText().toStdString());
    }
    c.setFlatMode(c.hasMeasuredFlat()?"measured_film":"off");c.flipHorizontal();
    c.setCorner(0,.22838,.22384);c.setCorner(1,.77036,.22727);
    c.setCorner(2,.76969,.77073);c.setCorner(3,.22921,.76772);
    for(int mode:{1,0,2}) {
        c.setCalibrationMode(mode);
        Require(c.solve(),c.statusText().toStdString());
        auto name=kind+"-"+QString::number(mode);
        auto path=c.saveCalibration(name);
        Require(!path.isEmpty(),c.statusText().toStdString());
        Require(c.exportCalibration(path,a[5]+"/"+name+".ccm.json"),"export archive");
        Require(c.validateCalibration(path),c.statusText().toStdString());
        std::cout<<name.toStdString()<<" dE="<<c.deltaEMean()<<" chroma="<<c.colorError()<<" L="<<c.meanDeltaL()<<" loo="<<c.deltaELoo()<<std::endl;
    }
}
int main(int argc,char**argv) {
    QCoreApplication app(argc,argv);
    QCoreApplication::setOrganizationName("TrichromeTests");
    QCoreApplication::setApplicationName("CalibrationMetadataTest");
    QStandardPaths::setTestModeEnabled(true);
    try {
        // On macOS Qt's default test location is still under the user's home.
        // Keep intermediate presets in this run's temporary directory, including
        // --chart and --sample. Explicit export destinations remain unchanged.
        QTemporaryDir temp; Require(temp.isValid(),"temp directory");
        Require(qputenv("TRICHROME_TEST_STATE",temp.path().toUtf8()),"test state directory");
        if(app.arguments().value(1)=="--chart") { StudioChart(app.arguments());return 0; }
        if(app.arguments().size()>1) { RealCapture(app.arguments()); return 0; }
        CoreRoundtrip();SamplingGuards();It8Guards(temp.path());MetadataAndController(temp.path());
    }
    catch (const std::exception& e) { std::cerr<<"FAIL "<<e.what()<<'\n'; return 1; }
    return 0;
}
