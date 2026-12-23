#include "light_meter.hpp"
#include "qt_path_utils.hpp"
#include "softloaf_trichrome/raw_decode_hints.hpp"
#include "softloaf_trichrome/raw_levels.hpp"

#include <QFile>
#include <QBuffer>
#include <QImageReader>
#include <QRegion>
#include <libraw/libraw.h>
#include <tiffio.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <memory>
#include <vector>

namespace softloaf::trichrome::desktop {
namespace {

// Per phase in the visible area. Inputs come straight from unpack(), not
// raw2image/dcraw_process. In particular, clamp only for the screen image.
struct Plane {
    int x = 0, y = 0, channel = 0;
    unsigned black = 0, white = 0;
    double normalize(double dn) const {
        return (dn - double(black)) / (double(white) - double(black));
    }
};

struct Distribution {
    std::vector<uint32_t> bins = std::vector<uint32_t>(65536);
    uint64_t count = 0, sum = 0;
    void add(unsigned n) { ++bins[n]; sum += n; ++count; }
    unsigned at(uint64_t rank) const {
        for(unsigned i=0; i<bins.size(); ++i) {
            if(rank < bins[i]) return i;
            rank -= bins[i];
        }
        return 65535;
    }
    double median() const { return .5*(at((count-1)/2)+at(count/2)); }
    unsigned quantile(double fraction) const {
        return at(uint64_t(std::ceil(fraction*double(count)))-1);
    }
    double clipped(unsigned white) const {
        uint64_t n=0;
        for(unsigned i=white; i<bins.size(); ++i)n+=bins[i];
        return double(n)/double(count);
    }
    double blackClipped(unsigned black) const {
        uint64_t n=0;
        for(unsigned i=0; i<=black && i<bins.size(); ++i)n+=bins[i];
        return double(n)/double(count);
    }
};

// Exposure evaluation is separate from sensor clipping and from the image
// pipeline. Use the camera's as-shot gains relative to green, never auto-WB
// on the target itself (that would hide the imbalance being measured).
struct BalanceHistogram {
    std::array<double,3> gains{1.,1.,1.};
    std::array<std::vector<uint64_t>,3> counts;
    bool asShot=false;
    double guard=0;

    explicit BalanceHistogram(const float* wb) {
        if(wb[1]>0){
            const double red=double(wb[0])/wb[1], blue=double(wb[2])/wb[1];
            if(red>=.0625 && red<=16 && blue>=.0625 && blue<=16){
                gains={red,1.,blue};
                asShot=true;
            }
        }
        for(int i=0;i<3;++i)counts[i].resize(std::max(256,1+qRound(255*gains[i])));
    }

    void add(const Plane& p,const Distribution& full,double p999) {
        const int i=p.channel==3?1:p.channel;
        auto& h=counts[i];
        // Keep over-range values separate. Folding the whole tail into bin
        // 255 can manufacture a false peak and a false neutral highlight.
        for(unsigned dn=0;dn<full.bins.size();++dn){
            if(!full.bins[dn])continue;
            const int code=qRound(255*gains[i]*std::clamp(p.normalize(dn),0.,1.));
            h[code]+=full.bins[dn];
        }
        guard=std::max({guard,p999,p999*gains[i]});
    }

    void publish(QVariantMap& data) const {
        QVariantList peaks,histograms;
        int end=255;
        for(const auto& h:counts){
            const int code=int(std::max_element(h.begin(),h.end())-h.begin());
            peaks.append(code/255.);
            end=std::max(end,code+1);
        }
        if(end>256)end+=std::max(2,end/16);
        else end=255;
        for(const auto& h:counts){
            QVariantList bins;
            for(int i=0;i<=end;++i)bins.append(i<int(h.size())?double(h[i]):0.);
            histograms.append(QVariant(bins));
        }
        data["balancePeaks"]=peaks;
        data["balanceHistogram"]=histograms;
        data["balanceGuard"]=guard;
        data["balanceGains"]=QVariantList{gains[0],gains[1],gains[2]};
        data["balanceAsShot"]=asShot;
    }
};

QRect pixelRect(QRectF r, int width, int height) {
    if(!(r.width()>0 && r.height()>0 && r.left()>=0 && r.top()>=0 &&
         r.right()<=1.00000001 && r.bottom()<=1.00000001))return {};
    const int x=qRound(r.left()*width), y=qRound(r.top()*height);
    return {x,y,qRound(r.right()*width)-x,qRound(r.bottom()*height)-y};
}

QVariantList coords(const QRect& r) {return {r.x(),r.y(),r.width(),r.height()};}

double headroom(double peak) {
    return peak>0 && peak<1 ? -std::log2(peak) : -1.;
}

// Use exact integer-code histograms because each supported plane has
// constant levels. This keeps memory bounded even for 150 MP scans.
QVariantMap measure(const ushort* origin, size_t stride, const Plane& p, int step,
                    const QRect& roi, const QRect& scan, const QRegion& masked, BalanceHistogram* histogram) {
    Distribution patch, full;
    const bool holes=!masked.isEmpty();
    const int x0=scan.x()+(p.x+step-scan.x()%step)%step;
    const int y0=scan.y()+(p.y+step-scan.y()%step)%step;
    for(int y=y0; y<=scan.bottom(); y+=step) {
        const ushort* row=origin+size_t(y)*stride;
        const bool patchRow=y>=roi.top() && y<=roi.bottom();
        for(int x=x0;x<=scan.right();x+=step) {
            if(holes && masked.contains(QPoint(x,y)))continue;
            full.add(row[x]);
            if(patchRow && x>=roi.left() && x<=roi.right())patch.add(row[x]);
        }
    }
    if(patch.count<16 || !full.count)return {};
    const double med=p.normalize(patch.median());
    const double p999=p.normalize(patch.quantile(.999));
    const double scanP999=p.normalize(full.quantile(.999));
    if(histogram)histogram->add(p,full,scanP999);
    const double p90=p.normalize(patch.quantile(.90));
    const double p10=p.normalize(patch.quantile(.10));
    return {{"count",double(patch.count)},{"mean",p.normalize(double(patch.sum)/double(patch.count))},
            {"median",med},{"p999",p999},{"headroom",headroom(p999)},{"clip",patch.clipped(p.white)},
            {"blackClip",patch.blackClipped(p.black)},{"scanBlackClip",full.blackClipped(p.black)},
            {"max",p.normalize(patch.at(patch.count-1))},{"scanMax",p.normalize(full.at(full.count-1))},
            {"p10",p10},{"p90",p90},{"uniformity",(p90-p10)/std::max(med,1e-6)},
            {"scanCount",double(full.count)},{"scanP999",scanP999},{"scanHeadroom",headroom(scanP999)},
            {"scanClip",full.clipped(p.white)},{"black",p.black},{"white",p.white},
            {"phaseX",p.x},{"phaseY",p.y},{"index",p.channel}};
}

QImage planePreview(const ushort* origin,size_t stride,int width,int height,
                    const std::array<Plane,4>& planes,bool mono,const std::array<double,3>& gains) {
    // Match the histogram's as-shot balance before display gamma. Never
    // auto-neutralize the sample or rotate the sensor-coordinate scan area.
    const int step=mono?1:2;
    const QSize size=QSize(width,height).boundedTo(
        QSize(width,height).scaled(1280,1280,Qt::KeepAspectRatio));
    QImage image(size,QImage::Format_RGB888);
    if(image.isNull())return {};
    auto encode=[](double u){
        return uchar(std::lround(255.*std::sqrt(std::clamp(u,0.,1.))));
    };
    for(int y=0;y<image.height();++y){
        int sy=std::min(height/step-1,int((y+.5)*(height/step)/image.height()))*step;
        uchar* dest=image.scanLine(y);
        for(int x=0;x<image.width();++x,dest+=3){
            int sx=std::min(width/step-1,int((x+.5)*(width/step)/image.width()))*step;
            auto sample=[&](const Plane& p){
                return p.normalize(origin[size_t(sy+p.y)*stride+sx+p.x]);
            };
            if(mono)dest[0]=dest[1]=dest[2]=encode(sample(planes[0]));
            else {
                dest[0]=encode(gains[0]*sample(planes[0]));
                dest[1]=encode(gains[1]*(sample(planes[1])+sample(planes[2]))*.5);
                dest[2]=encode(gains[2]*sample(planes[3]));
            }
        }
    }
    return image;
}

// A scanner's single-plane TIFF is not a camera RAW. Read its unsigned
// codes as stored; never infer a white point from the brightest pixel or
// feed an 8-bit display conversion into the light meter.
LightReading measureMonoTiff(const QString& path,bool mono,const QRectF& roiN,const QRectF& scanN) {
    LightReading out;
    auto& data=out.data;
    auto reject=[&](const QString& why){
        data["error"]=why;
        return out;
    };
#ifdef _WIN32
    auto file=TIFFOpenW(TiffWidePath(path).c_str(),"r");
#else
    auto file=TIFFOpen(QFile::encodeName(path).constData(),"r");
#endif
    if(!file)return reject("Cannot open TIFF. Check the file and wait for writing to finish / TIFF 无法打开，请检查文件是否写入完成");
    std::unique_ptr<TIFF,decltype(&TIFFClose)> handle(file,TIFFClose);
    uint32_t width=0,height=0;
    uint16_t channels=0,bits=0,format=0,photo=0,orientation=0;
    if(!TIFFGetField(file,TIFFTAG_IMAGEWIDTH,&width)||!TIFFGetField(file,TIFFTAG_IMAGELENGTH,&height)||
       !TIFFGetFieldDefaulted(file,TIFFTAG_SAMPLESPERPIXEL,&channels)||
       !TIFFGetFieldDefaulted(file,TIFFTAG_BITSPERSAMPLE,&bits)||
       !TIFFGetFieldDefaulted(file,TIFFTAG_SAMPLEFORMAT,&format)||
       !TIFFGetFieldDefaulted(file,TIFFTAG_ORIENTATION,&orientation)||
       !TIFFGetField(file,TIFFTAG_PHOTOMETRIC,&photo))
        return reject("Missing TIFF image tags / TIFF 图像信息不完整，请检查原片");
    if(channels!=1||photo!=PHOTOMETRIC_MINISBLACK)
        return reject("Use a single-channel grayscale TIFF, not color or indexed output / 请选择单通道灰度 TIFF，不能使用彩色或索引色文件");
    if(!mono)return reject("Grayscale TIFF: choose Monochrome and use three separate exposures / 这是单通道灰度 TIFF，请选择单色相机，分三张导入");
    if((bits!=8&&bits!=16)||format!=SAMPLEFORMAT_UINT)
        return reject("Use an unsigned 8-bit or 16-bit grayscale TIFF / 请使用 8 位或 16 位无符号整数灰度 TIFF");
    if(!TIFFLastDirectory(file)||TIFFIsTiled(file)||orientation!=ORIENTATION_TOPLEFT)
        return reject("Use a single upright strip-based TIFF / 请使用单页、正向、条带存储的灰度 TIFF");
    if(width<2||height<2||uint64_t(width)*height>256000000||
       TIFFScanlineSize64(file)!=uint64_t(width)*(bits/8))
        return reject("Invalid TIFF size or over 256 MP / TIFF 尺寸无效或超过 2.56 亿像素");
    const QRect roi=pixelRect(roiN.isNull()?QRectF(.4,.4,.2,.2):roiN,width,height);
    const QRect scan=pixelRect(scanN.isNull()?QRectF(0,0,1,1):scanN,width,height);
    if(!roi.isValid()||!scan.contains(roi))
        return reject("Keep sample inside scan area / 请把取样区放在有效扫描区内");
    std::vector<ushort> pixels(size_t(width)*height);
    std::vector<uchar> row8(bits==8?width:0);
    for(uint32_t y=0;y<height;++y){
        auto* row=pixels.data()+size_t(y)*width;
        void* target=bits==8?static_cast<void*>(row8.data()):static_cast<void*>(row);
        if(TIFFReadScanline(file,target,y,0)!=1)
            return reject("TIFF decode failed. Check compression or incomplete writes / TIFF 像素读取失败，请检查压缩格式或等待文件写完");
        if(bits==8)std::copy(row8.begin(),row8.end(),row);
    }
    handle.reset();
    std::array<Plane,4> planes{};
    planes[0].white=(1u<<bits)-1;
    out.preview=planePreview(pixels.data(),width,width,height,planes,true,{1.,1.,1.});
    auto record=measure(pixels.data(),width,planes[0],1,roi,scan,{},nullptr);
    if(record.empty())return reject("Too few usable pixels / 有效像素太少，请扩大取样区");
    record["name"]="Y";
    data["format"]="mono_tiff";
    data["decoder"]="libtiff";
    data["linearization"]="TIFF unsigned code values; no WB, curves or ICC transform";
    data["blackSource"]="TIFF unsigned minimum";
    data["whiteSource"]="TIFF unsigned maximum";
    data["rawBits"]=bits;
    data["rawWidth"]=width;
    data["rawHeight"]=height;
    data["cfa"]="Y";
    data["activeArea"]=coords({0,0,int(width),int(height)});
    data["roiPixels"]=coords(roi);
    data["scanPixels"]=coords(scan);
    data["planes"]=QVariantList{record};
    data["previewSource"]="mono_tiff_gamma_2";
    return out;
}

QImage embeddedPreview(LibRaw& raw) {
    if(raw.unpack_thumb()!=LIBRAW_SUCCESS)return {};
    const auto& t=raw.imgdata.thumbnail;
    if(!t.thumb || t.tlength==0 || t.tlength>48u*1024*1024)return {};
    QImage image;
    if(t.tformat==LIBRAW_THUMBNAIL_JPEG){
        auto bytes=QByteArray::fromRawData(t.thumb,int(t.tlength));
        QBuffer buffer(&bytes);
        buffer.open(QIODevice::ReadOnly);
        QImageReader jpeg(&buffer,"jpeg");
        const auto size=jpeg.size();
        if(!size.isValid())return {};
        if(std::max(size.width(),size.height())>1280)
            jpeg.setScaledSize(size.scaled(1280,1280,Qt::KeepAspectRatio));
        image=jpeg.read();
    }
    if(t.tformat==LIBRAW_THUMBNAIL_BITMAP && t.tcolors==3 &&
       uint64_t(t.twidth)*t.theight*3<=t.tlength)
        image=QImage(reinterpret_cast<const uchar*>(t.thumb),t.twidth,t.theight,t.twidth*3,QImage::Format_RGB888).copy();
    if(std::max(image.width(),image.height())>1280)
        image=image.scaled(1280,1280,Qt::KeepAspectRatio,Qt::SmoothTransformation);
    return image;
}

} // namespace

LightReading MeasureLightRaw(const QString& path,bool mono,const QRectF& roiN,const QRectF& scanN) {
    LightReading out;
    auto& data=out.data;
    std::atomic_bool damaged{false};
    auto raw=std::make_unique<LibRaw>();
    raw->set_dataerror_handler([](void* flag,const char*,INT64){
        static_cast<std::atomic_bool*>(flag)->store(true);
    },&damaged);
#ifdef _WIN32
    const int result=raw->open_file(path.toStdWString().c_str());
#else
    const int result=raw->open_file(QFile::encodeName(path).constData());
#endif
    if(result!=LIBRAW_SUCCESS||raw->unpack()!=LIBRAW_SUCCESS||damaged.load()) {
        const auto suffix=QFileInfo(path).suffix().toLower();
        if(suffix=="tif"||suffix=="tiff")return measureMonoTiff(path,mono,roiN,scanN);
        data["error"]="RAW incomplete or unreadable / RAW 未写完、损坏或不可读取";
        return out;
    }
    const auto& d=raw->imgdata;
    const auto& i=d.idata;
    const auto& s=d.sizes;
    const auto& c=d.color;
    auto reject=[&](const QString& why){
        data["error"]=why;
        data.remove("planes");
        if(out.preview.isNull()){
            out.preview=embeddedPreview(*raw);
            if(!out.preview.isNull())data["previewSource"]="embedded_preview_only";
        }
        return out;
    };
    data["decoder"]=QString::fromLatin1(LibRaw::version());
    const char* decoder=raw->unpack_function_name();
    data["unpack"]=decoder?QString::fromLatin1(decoder):QString();
    data["rawBits"]=c.raw_bps;
    data["flip"]=s.flip;
    data["rawWidth"]=s.raw_width;
    data["rawHeight"]=s.raw_height;
    data["filters"]=i.filters;
    data["blackBase"]=c.black;
    data["rawMaximum"]=c.maximum;
    data["asShotWB"]=int(c.as_shot_wb_applied);
    data["iso"]=d.other.iso_speed;
    data["wb"]=QVariantList{c.cam_mul[0],c.cam_mul[1],c.cam_mul[2],c.cam_mul[3]};
    data["analogBalance"]=QVariantList{d.other.analogbalance[0],d.other.analogbalance[1],
                                        d.other.analogbalance[2],d.other.analogbalance[3]};
    data["linearMax"]=QVariantList{c.linear_max[0],c.linear_max[1],c.linear_max[2],c.linear_max[3]};
    data["linearization"]="LibRaw::unpack only; no color/WB/tone or second lookup table";
    if(!d.rawdata.raw_image || i.is_foveon || raw->is_fuji_rotated() || raw->is_sraw() ||
       raw->is_nikon_sraw() || raw->is_floating_point() || i.maker_index==LIBRAW_CAMERAMAKER_PhaseOne)
        return reject("Use original integer Bayer or mono RAW / 请用原始整数拜耳或单色 RAW，当前编码仅可预览");
    if(c.as_shot_wb_applied)
        return reject("White balance already applied / 数据已应用白平衡，仅可预览");
    const bool sensorMono=i.filters==0 && i.colors==1;
    if(!sensorMono && (i.filters<=1000 || i.colors!=3 || i.cdesc[0]!='R' ||
                       i.cdesc[1]!='G' || i.cdesc[2]!='B'))
        return reject("Only 2×2 RGB Bayer and true mono supported / 仅支持 2×2 RGB 拜耳或真实单色传感器");
    if(mono!=sensorMono)
        return reject(mono?
            "This is a color camera RAW. Select Color camera, even in B&W style / 这是彩色相机 RAW，请选择彩色相机。黑白风格仍属彩色相机":
            "This is a monochrome RAW. Select Monochrome / 这是单色相机 RAW，请选择单色相机");

    const size_t stride=s.raw_pitch/sizeof(ushort);
    if(s.width<2||s.height<2||s.raw_pitch%sizeof(ushort)||
       size_t(s.left_margin)+s.width>stride||s.left_margin+s.width>s.raw_width||
       s.top_margin+s.height>s.raw_height)
        return reject("Invalid active area / 无效的 RAW 有效像素区");
    QRect visible(s.left_margin,s.top_margin,s.width,s.height);
    RawDecodeHintInput hints{};
    hints.make=i.make; hints.model=i.model;
    hints.raw_width=s.raw_width; hints.raw_height=s.raw_height;
    if(auto crop=ProcessedRawCropHint(hints)){
        QRect box(crop->left,crop->top,crop->width,crop->height);
        box.translate(visible.topLeft());
        if(visible.contains(box))visible=box;
    }
    const int dx=visible.left()-s.left_margin,dy=visible.top()-s.top_margin;
    const int width=visible.width(),height=visible.height();
    data["activeArea"]=coords(visible);
    const ushort* origin=d.rawdata.raw_image+size_t(visible.top())*stride+visible.left();

    // Validate all eight rows encoded by LibRaw's packed CFA. COLOR takes
    // visible-area indices: adding the raw margins again would shift phases.
    std::array<Plane,4> planes{};
    const int n=mono?1:4;
    if(!mono) {
        int red=-1,blue=-1;
        int tile[4]{};
        for(int y=0;y<8;++y)for(int x=0;x<2;++x){
            const int k=(y%2)*2+x;
            const int ch=raw->COLOR(y+dy,x+dx);
            if(ch<0||ch>3||(y>1 && tile[k]!=ch))
                return reject("Irregular CFA / 不支持非 2×2 拜耳排列");
            tile[k]=ch;
        }
        for(int j=0;j<4;j++){
            if(tile[j]==0)red=red<0?j:4;
            if(tile[j]==2)blue=blue<0?j:4;
        }
        if(red<0||blue<0||(red^blue)!=3)
            return reject("Invalid Bayer layout / 拜耳通道排列无效");
        // G1 = green on red row, G2 = green on blue row. Split by position
        // even when LibRaw reports the same color index for both greens.
        const int positions[]={red,red^1,blue^1,blue};
        for(int j=0;j<4;j++){
            int pos=positions[j];
            planes[j].x=pos%2;planes[j].y=pos/2;planes[j].channel=tile[pos];
        }
        data["cfa"]=QStringLiteral("%1%2/%3%4")
            .arg(QChar("RGBG"[tile[0]])).arg(QChar("RGBG"[tile[1]]))
            .arg(QChar("RGBG"[tile[2]])).arg(QChar("RGBG"[tile[3]]));
    }else data["cfa"]="Y";

    const auto trusted=SelectTrustedRawWhiteLevel({c.black,
        {c.linear_max[0],c.linear_max[1],c.linear_max[2],c.linear_max[3]},c.maximum,0});
    if(!trusted||*trusted>65535||c.black>65535)
        return reject("Missing trusted white level / 无法确认白电平，请检查位深和 RAW 类型");
    const bool useMaximum=IsPlausibleWhiteLevel(c.maximum,c.black);
    data["whiteSource"]=useMaximum?"LibRaw maximum":"LibRaw linear_max";
    const unsigned rows=c.cblack[4],cols=c.cblack[5];
    if((rows==0)!=(cols==0) || uint64_t(rows)*cols>LIBRAW_CBLACK_SIZE-6)
        return reject("Invalid black pattern / 黑电平分布信息无效");
    const int step=mono?1:2;
    bool knownBlack=false;
    for(int j=0;j<n;++j){
        auto& p=planes[j];
        const unsigned ch=p.channel;
        uint64_t black=uint64_t(c.black)+c.cblack[ch];
        // unpack() extracts the common black pedestal. The per-color
        // remainder and the sensor repeat table must each be added once.
        if(rows && cols){
            const unsigned x=(p.x+dx)%cols,y=(p.y+dy)%rows;
            const unsigned pedestal=c.cblack[6+y*cols+x];
            const unsigned yStep=rows%step?1:step,xStep=cols%step?1:step;
            for(unsigned yy=y%yStep;yy<rows;yy+=yStep)
                for(unsigned xx=x%xStep;xx<cols;xx+=xStep)
                    if(c.cblack[6+yy*cols+xx]!=pedestal)
                        return reject("Variable black level within a plane / 同一平面有多种黑电平，仅可预览");
            black+=pedestal;
        }
        p.white=useMaximum?*trusted:c.linear_max[ch];
        if(!useMaximum && ch==3 && !p.white)p.white=c.linear_max[1];
        if(p.white>65535 || black+64>=p.white)
            return reject("Invalid black or white level / 黑白电平缺失或间隔无效");
        p.black=unsigned(black);
        knownBlack|=p.black>0;
    }
    // Zero is a defined black default for a DNG. Don't infer a missing
    // pedestal in an undocumented unpacked industrial stream.
    if(!knownBlack&&!i.dng_version&&i.maker_index==LIBRAW_CAMERAMAKER_Unknown)
        return reject("Unverified black level / 无法确认此设备的黑电平");
    data["blackSource"]="LibRaw black + channel + repeat";
    BalanceHistogram histogram(c.cam_mul);
    out.preview=planePreview(origin,stride,width,height,planes,mono,histogram.gains);
    data["previewSource"]=!mono&&histogram.asShot?"phase_blocks_as_shot_gamma_2":"phase_blocks_gamma_2";
    const QRect roi=pixelRect(roiN.isNull()?QRectF(.4,.4,.2,.2):roiN,width,height);
    const QRect scan=pixelRect(scanN.isNull()?QRectF(0,0,1,1):scanN,width,height);
    if(!roi.isValid()||!scan.contains(roi))
        return reject("Keep sample inside scan area / 请把取样区放在有效扫描区内");
    data["roiPixels"]=coords(roi);
    data["scanPixels"]=coords(scan);
    QRegion masked;
    QVariantList maskReport;
    for(const auto& m:s.mask){
        if(m[2]<=m[0]||m[3]<=m[1])continue;
        auto zone=QRect(QPoint(m[1],m[0]),QPoint(m[3]-1,m[2]-1)).intersected(visible);
        if(zone.isEmpty())continue;
        zone.translate(-visible.topLeft());
        masked+=zone;maskReport.append(QVariant(coords(zone)));
    }
    data["masked"]=maskReport;
    static const char* labels[]={"R","G1","G2","B"};
    QVariantList records;
    for(int j=0;j<n;++j){
        auto record=measure(origin,stride,planes[j],step,roi,scan,masked,mono?nullptr:&histogram);
        if(record.empty())
            return reject("Too few usable pixels / 有效像素太少，请扩大取样区");
        record["name"]=QString::fromLatin1(mono?"Y":labels[j]);
        records.append(record);
    }
    data["planes"]=records;
    if(!mono)histogram.publish(data);
    data["error"]=QString();
    return out;
}

} // namespace softloaf::trichrome::desktop
