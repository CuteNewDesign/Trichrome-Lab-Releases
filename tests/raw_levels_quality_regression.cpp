// Standalone regression harness: includes the real production decoder so its
// private LibRaw configuration is exercised, not a copied approximation.
#include "../src/desktop_decoder.cpp"
#include "../src/raw_quality_report.hpp"
#include "softloaf_trichrome/composer.hpp"
#include <QCoreApplication>
#include <QTemporaryDir>
#include <iostream>
#include <stdexcept>

using namespace softloaf::trichrome;
using namespace softloaf::trichrome::desktop;
void Require(bool ok, const char* message) { if (!ok) throw std::runtime_error(message); }

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    try {
        auto raw = std::make_unique<LibRaw>();
        auto& d = raw->imgdata;
        std::vector<ushort> storage(80, 65535); // saturated padding must be ignored
        d.rawdata.raw_image = storage.data();
        d.idata.filters = 9; d.idata.colors = 3;
        d.sizes.width = d.sizes.height = 6;
        d.sizes.raw_width = d.sizes.raw_height = 8;
        d.sizes.raw_pitch = 20; d.sizes.left_margin = 2; d.sizes.top_margin = 1;
        for (int y=0;y<6;++y) for(int x=0;x<6;++x) {
            d.idata.xtrans[y][x] = (y+x)%3;
            storage[(y+1)*10+x+2] = 1000;
        }
        storage[12] = 16383; storage[13] = 16384;
        d.color.maximum = d.rawdata.color.maximum = 16383;
        d.color.black = d.rawdata.color.black = 1023;
        ConfigureRawDecodeParams(raw.get(), DecodeMode::kExport);
        Require(d.params.user_sat == 0 && d.params.adjust_maximum_thr == 0,
            "post-black override or automatic maximum remains enabled");
        Require(d.color.maximum == 16383 && d.rawdata.color.maximum == 16383,
            "pre-black white metadata mismatch");
        auto quality = InspectRawSaturation(*raw);
        Require(quality.checked && quality.samples[0]==12 && quality.samples[1]==12 && quality.samples[2]==12,
            "CFA/pitch/margin counting failed");
        Require(quality.clipped[0]==1 && quality.clipped[1]==1 && quality.clipped[2]==0,
            "saturation threshold or padding exclusion failed");
        d.color.maximum = 0; d.color.data_maximum = 1000;
        Require(!InspectRawSaturation(*raw).checked, "observed maximum falsely treated as sensor white");
        d.color.maximum = 16383; d.sizes.raw_pitch = 4;
        Require(!InspectRawSaturation(*raw).checked, "invalid pitch accepted");
        d.rawdata.raw_image = nullptr;
        ImageBuf image;
        image.data = cv::Mat(2, 2, CV_32FC3, cv::Scalar(.2,.3,.4));
        quality.source="sample.RAF"; quality.role="red";
        image.raw_quality.push_back(quality);
        auto r=ExtractRgbChannel(image,0), g=ExtractRgbChannel(image,1), b=ExtractRgbChannel(image,2);
        auto composed=ComposeMonoRgb(r,g,b);
        Require(composed.ok && composed.rgb.raw_quality.size()==3, "composition lost quality metadata");
        Require(composed.rgb.raw_quality[2].selectedClipped()==0, "wrong selected channel");
        QTemporaryDir dir;
        Require(dir.isValid(), "temporary report directory failed");
        const auto path=dir.path()+"/test.dng";
        const auto warning=FormatRawQualityWarning(composed.rgb,path);
        Require(warning.startsWith("test.dng\n") && warning.contains("1/12 RAW sensels"), "missing saturation warning");
        Require(FormatRawQualityWarning(b,path).isEmpty(), "unexpected warning on clean channel");
        b.raw_quality[0].checked=false;
        Require(FormatRawQualityWarning(b,path).contains("RAW check unavailable"), "missing unchecked warning");
        Require(!QFileInfo::exists(path+".raw-quality.json"), "quality sidecar created");
        std::cout<<"PASS synthetic: scale policy, X-Trans counts, padding, unknown white, warnings and propagation\n";
        for (int i=1;i<argc;++i) {
            DecodeOptions options; options.threads=8;
            auto result=DecodeLinear(std::filesystem::path(argv[i]),false,DecodeMode::kExport,options);
            Require(!result.empty() && result.raw_quality.size()==1 && result.raw_quality[0].checked,
                "fixture decode/check failed");
            const auto& q=result.raw_quality[0];
            std::cout<<q.source<<" white="<<q.white<<" counts=";
            for(int c=0;c<3;++c) std::cout<<q.clipped[c]<<'/'<<q.samples[c]<<' ';
            const auto roi=result.data(cv::Rect(int(result.width()*.08)-25,result.height()/2-25,50,50));
            auto means=cv::mean(roi);
            std::cout<<"left_RGB="<<means[0]<<','<<means[1]<<','<<means[2]<<'\n'<<std::flush;
            if(q.source=="DSCF0964.RAF") {
                Require(q.clipped[1]==8502174 && q.samples[1]==22299920, "Fuji original saturation mismatch");
                Require(means[1]>.99999, "Fuji saturated green failed to reach normalized white");
            }
            if(q.source=="DSCF0967.RAF") Require(q.clipped[1]==22293845, "Fuji flatfield saturation mismatch");
            if(q.source=="DSCF0968.RAF") Require(q.clipped[2]==6956775, "Fuji blue flatfield mismatch");
        }
        return 0;
    } catch(const std::exception& e) { std::cerr<<"FAIL: "<<e.what()<<'\n'; return 1; }
}
