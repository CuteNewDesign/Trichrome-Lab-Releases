#pragma once
#include "qt_path_utils.hpp"
#include <QByteArray>
#include <QFile>
#include <QTemporaryDir>
#include <tiffio.h>
#include <algorithm>
#include <array>
#include <cstdint>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace light_fixture {
inline void require(bool test,const std::string& message) {
    if(!test)throw std::runtime_error(message);
}

// Invert the default fixture's linear black/white normalization.
inline uint16_t raw(int code) {return uint16_t(512+(code*(15872-512)+127)/255);}

// A one-strip scanner image, deliberately without EXIF or DNG tags.
enum class ScannerPattern { Flat, ClippedSpot, BrightBorder, Chart };
inline QString monoTiff(const QTemporaryDir& dir,const QString& name,uint16_t value,
                        int bits=16,int channels=1,int width=320,ScannerPattern pattern=ScannerPattern::Flat) {
    auto path=dir.filePath(name+".tiff");
#ifdef _WIN32
    auto file=TIFFOpenW(softloaf::trichrome::desktop::TiffWidePath(path).c_str(),"w");
#else
    auto file=TIFFOpen(QFile::encodeName(path).constData(),"w");
#endif
    require(file!=nullptr,"open scanner TIFF");
    std::unique_ptr<TIFF,decltype(&TIFFClose)> t(file,TIFFClose);
    auto tag=[&](uint32_t id,auto v){require(TIFFSetField(file,id,v)==1,"scanner TIFF tag");};
    tag(TIFFTAG_IMAGEWIDTH,unsigned(width));tag(TIFFTAG_IMAGELENGTH,200u);
    tag(TIFFTAG_BITSPERSAMPLE,bits);tag(TIFFTAG_SAMPLESPERPIXEL,channels);
    tag(TIFFTAG_PHOTOMETRIC,channels==1?PHOTOMETRIC_MINISBLACK:PHOTOMETRIC_RGB);
    tag(TIFFTAG_SAMPLEFORMAT,SAMPLEFORMAT_UINT);tag(TIFFTAG_COMPRESSION,COMPRESSION_NONE);
    tag(TIFFTAG_PLANARCONFIG,PLANARCONFIG_CONTIG);tag(TIFFTAG_ORIENTATION,ORIENTATION_TOPLEFT);
    tag(TIFFTAG_ROWSPERSTRIP,200u);
    std::vector<uint16_t> row16(width*channels,value);
    std::vector<uint8_t> row8(width*channels,uint8_t(value));
    for(int y=0;y<200;++y){
        if(pattern==ScannerPattern::ClippedSpot)row16[width/2]=y==100?65535:value;
        if(pattern==ScannerPattern::BrightBorder||pattern==ScannerPattern::Chart){
            // Near-white edge covers 4% of the scan, outside the center patch.
            const bool darkPatch=pattern==ScannerPattern::Chart&&y>=92&&y<108;
            std::fill(row16.begin(),row16.end(),y<8?65504:darkPatch?value/4:value);
        }
        void* row=bits==8?static_cast<void*>(row8.data()):static_cast<void*>(row16.data());
        require(TIFFWriteScanline(file,row,uint32_t(y),0)==1,"scanner TIFF row");
    }
    return path;
}

// Raw CFA/mono fixtures, not exported RGB images. The four arguments are
// R, green on the red row, green on the blue row, B. A saturated G2 sample
// outside the default ROI independently exercises the full scan mask.
inline QString fixture(const QTemporaryDir& dir,QString name,std::array<uint16_t,4> values,
                bool mono=false,bool invertPhase=false,bool otherWb=false,
                bool edgeClip=false,uint32_t white=15872,bool capture=false,bool singleHighlight=false,
                double shutter=1./125.,const char* model="Meter Test",uint16_t iso=100) {
    auto path=dir.filePath(name+".dng");
#ifdef _WIN32
    auto file=TIFFOpenW(softloaf::trichrome::desktop::TiffWidePath(path).c_str(),"w");
#else
    auto file=TIFFOpen(QFile::encodeName(path).constData(),"w");
#endif
    require(file!=nullptr,"open TIFF fixture");
    std::unique_ptr<TIFF,decltype(&TIFFClose)> t(file,TIFFClose);
    auto tag=[&](uint32_t id,auto... values){
        require(TIFFSetField(t.get(),id,values...)==1,"TIFF tag "+std::to_string(id));
    };
    constexpr int width=320,height=200;
    tag(TIFFTAG_SUBFILETYPE,0u);
    tag(TIFFTAG_IMAGEWIDTH,unsigned(width));tag(TIFFTAG_IMAGELENGTH,unsigned(height));
    tag(TIFFTAG_BITSPERSAMPLE,16);tag(TIFFTAG_SAMPLESPERPIXEL,1);
    tag(TIFFTAG_ROWSPERSTRIP,unsigned(height));tag(TIFFTAG_COMPRESSION,COMPRESSION_NONE);
    tag(TIFFTAG_PLANARCONFIG,PLANARCONFIG_CONTIG);
    tag(TIFFTAG_PHOTOMETRIC,mono?34892:PHOTOMETRIC_CFA);
    tag(TIFFTAG_ORIENTATION,otherWb?ORIENTATION_RIGHTTOP:ORIENTATION_TOPLEFT);
    tag(TIFFTAG_MAKE,"Trichrome");tag(TIFFTAG_MODEL,model);
    uint8_t version[4]={1,4,0,0},compat[4]={1,1,0,0};
    tag(TIFFTAG_DNGVERSION,version);tag(TIFFTAG_DNGBACKWARDVERSION,compat);
    const QByteArray fullModel=QByteArray("Trichrome ")+model;
    tag(TIFFTAG_UNIQUECAMERAMODEL,fullModel.constData());
    uint16_t repeat[2]={1,1};float black[1]={512.f};
    tag(TIFFTAG_BLACKLEVELREPEATDIM,repeat);tag(TIFFTAG_BLACKLEVEL,1,black);
    tag(TIFFTAG_WHITELEVEL,1,&white);
    if(!mono) {
        uint16_t tile[2]={2,2};
        uint8_t pattern[4]={0,1,1,2};
        if(invertPhase)std::swap(pattern[0],pattern[3]);
        tag(TIFFTAG_CFAREPEATPATTERNDIM,tile);tag(TIFFTAG_CFAPATTERN,4,pattern);
        float matrix[9]={1,0,0,0,1,0,0,0,1};
        float neutral[3]={otherWb?.25f:1.f,1.f,otherWb?.75f:1.f};
        tag(TIFFTAG_COLORMATRIX1,9,matrix);tag(TIFFTAG_ASSHOTNEUTRAL,3,neutral);
        tag(TIFFTAG_CALIBRATIONILLUMINANT1,21);
    }
    for(int y=0;y<height;++y){
        std::array<uint16_t,width> row;
        for(int x=0;x<width;++x){
            const int index=mono?0:((y%2)*2+x%2)^(invertPhase?3:0);
            row[x]=edgeClip && index==2 && x<16 ? 15872 : values[index];
            if(singleHighlight&&x==160&&y==100)row[x]=14848;
        }
        require(TIFFWriteScanline(t.get(),row.data(),uint32_t(y),0)>=0,"write DNG test row");
    }
    require(TIFFWriteDirectory(t.get())==1,"write DNG directory");
    if(capture){
        TIFFCreateEXIFDirectory(t.get());
        tag(EXIFTAG_ISOSPEEDRATINGS,1,&iso);
        tag(EXIFTAG_EXPOSURETIME,shutter);
        tag(EXIFTAG_FNUMBER,5.6);
        tag(EXIFTAG_FOCALLENGTH,105.);
        uint64_t offset=0;
        require(TIFFWriteCustomDirectory(t.get(),&offset)==1,"write EXIF");
        require(TIFFSetDirectory(t.get(),0)==1,"read back RAW directory");
        tag(TIFFTAG_EXIFIFD,offset);
        require(TIFFRewriteDirectory(t.get())==1,"link EXIF directory");
    }
    return path;
}

} // namespace light_fixture
