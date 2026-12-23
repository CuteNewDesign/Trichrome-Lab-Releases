#pragma once
#include <opencv2/imgproc.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace softloaf::trichrome::desktop::chartfield {
using Maps=std::array<cv::Mat,3>;

// Sensor coordinates, before any flip/rotation. Only low spatial frequencies
// belong to the illumination model; never transfer flat-frame noise or dust.
inline cv::Mat measured(const cv::Mat& plane) {
    if(plane.empty() || plane.type()!=CV_32FC1 || !cv::checkRange(plane)) return {};
    const double scale=std::min(1.,384./std::max(plane.cols,plane.rows));
    if(std::min(plane.cols,plane.rows)*scale<16) return {};
    cv::Mat small;
    cv::resize(plane,small,{},scale,scale,cv::INTER_AREA);
    double lo,hi; cv::minMaxLoc(small,&lo,&hi);
    if(lo<.005 || hi>=.985 || hi>lo*3.) return {};
    // Reject clipped regions even when a reduced pixel averages below white.
    cv::Mat mask,blocks;
    cv::compare(plane,.995,mask,cv::CMP_GE);
    cv::resize(mask,blocks,small.size(),0,0,cv::INTER_AREA);
    if(cv::countNonZero(blocks>3)) return {};
    cv::Mat smooth;
    cv::GaussianBlur(small,smooth,{},1.5);
    if(cv::norm(small-smooth,cv::NORM_L2)/cv::norm(smooth,cv::NORM_L2)>.045) return {};
    int radius=std::max(1,std::min(smooth.cols,smooth.rows)/60);
    const double centre=cv::mean(smooth(cv::Rect(smooth.cols/2-radius,smooth.rows/2-radius,
                                                  2*radius+1,2*radius+1)))[0];
    cv::Mat gain;
    cv::divide(centre,smooth,gain);
    return gain;
}

// Estimate broad falloff only from contiguous exposed backlight along opposite
// borders. No chart XYZ, patch means, or CCM residuals enter the regression.
inline Maps estimate(const Maps& overview) {
    constexpr int n=48;
    Maps bins;
    std::array<float,3> peaks{};
    cv::Mat usable(n,n,CV_8U,cv::Scalar(255));
    for(int c=0;c<3;++c) {
        const auto& src=overview[c];
        if(src.empty() || std::min(src.rows,src.cols)<n*2) return {};
        cv::Mat square,meansq;
        cv::resize(src,bins[c],{n,n},0,0,cv::INTER_AREA);
        cv::multiply(src,src,square);
        cv::resize(square,meansq,{n,n},0,0,cv::INTER_AREA);
        std::vector<float> values(bins[c].begin<float>(),bins[c].end<float>());
        auto p=values.begin()+values.size()*95/100;
        std::nth_element(values.begin(),p,values.end());
        peaks[c]=*p;
        if(!std::isfinite(*p)||*p<.025f||*p>=.985f) return {};
        for(int r=0;r<n;r++) for(int k=0;k<n;k++) {
            const double m=bins[c].at<float>(r,k);
            if(!std::isfinite(m)||m<.65*peaks[c]||m>.985||m>1.15*peaks[c]||
               meansq.at<float>(r,k)>m*m*1.0016) usable.at<uchar>(r,k)=0;
        }
    }
    // A margin must have depth and continuity, not a few bright chart squares.
    std::array<int,4> counts{};
    std::vector<cv::Point> positions;
    for(int r=0;r<n;++r) for(int k=0;k<n;++k) {
        if(!usable.at<uchar>(r,k)) continue;
        const bool left=k<7 && cv::countNonZero(usable.row(r).colRange(0,k+1))==k+1;
        const bool right=k>=n-7 && cv::countNonZero(usable.row(r).colRange(k,n))==n-k;
        const bool top=r<7 && cv::countNonZero(usable.col(k).rowRange(0,r+1))==r+1;
        const bool bottom=r>=n-7 && cv::countNonZero(usable.col(k).rowRange(r,n))==n-r;
        counts[0]+=left; counts[1]+=right; counts[2]+=top; counts[3]+=bottom;
        if(left||right||top||bottom) positions.emplace_back(k,r);
    }
    if(std::max(std::min(counts[0],counts[1]),std::min(counts[2],counts[3]))<n*3) return {};
    cv::Mat design(int(positions.size()),4,CV_64F),signal(int(positions.size()),3,CV_64F);
    for(int i=0;i<design.rows;++i) {
        auto p=positions[i];
        double x=(p.x+.5)*2/n-1,y=(p.y+.5)*2/n-1;
        auto a=design.ptr<double>(i);
        a[0]=1; a[1]=x; a[2]=y; a[3]=x*x+y*y;
        for(int c=0;c<3;++c) signal.at<double>(i,c)=std::log(bins[c].at<float>(p));
    }
    cv::Mat fit;
    if(!cv::solve(design,signal,fit,cv::DECOMP_SVD)) return {};
    const cv::Mat residual=signal-design*fit;
    Maps maps;
    for(int c=0;c<3;c++) {
        if(cv::norm(residual.col(c))/std::sqrt(double(design.rows))>.025) return {};
        const double a=fit.at<double>(1,c),b=fit.at<double>(2,c),d=fit.at<double>(3,c);
        if(!std::isfinite(a+b+d)||std::abs(a)+std::abs(b)+2*std::abs(d)>.30) return {};
        maps[c].create(n,n,CV_32F);
        for(int r=0;r<n;r++) for(int k=0;k<n;k++) {
            const double x=(k+.5)*2/n-1,y=(r+.5)*2/n-1;
            maps[c].at<float>(r,k)=float(std::exp(-a*x-b*y-d*(x*x+y*y)));
        }
    }
    return maps;
}

inline cv::Mat apply(const cv::Mat& src,const cv::Mat& map) {
    if(map.empty()) return src;
    cv::Mat corrected;
    cv::resize(map,corrected,src.size(),0,0,cv::INTER_LINEAR);
    cv::multiply(src,corrected,corrected);
    return corrected;
}
} // namespace softloaf::trichrome::desktop::chartfield
