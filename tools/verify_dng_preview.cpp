// Headless macOS file diagnostic; never opens Finder or the app UI.
// clang++ -std=c++17 tools/verify_dng_preview.cpp -framework ImageIO \
//   -framework CoreGraphics -framework CoreFoundation -o /tmp/verify-dng-preview
// /tmp/verify-dng-preview /absolute/synthetic-native.dng [...]
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <ImageIO/ImageIO.h>
#include <cstring>
#include <iostream>
#include <vector>

int main(int argc, char** argv) {
    for (int i = 1; i < argc; ++i) {
        auto url = CFURLCreateFromFileSystemRepresentation(nullptr,
            reinterpret_cast<const UInt8*>(argv[i]), std::strlen(argv[i]), false);
        auto source = CGImageSourceCreateWithURL(url, nullptr);
        CFRelease(url);
        if (!source) { std::cerr << "Cannot open " << argv[i] << '\n'; return 1; }
        int maxsize = 1600;
        auto size = CFNumberCreate(nullptr, kCFNumberIntType, &maxsize);
        const void* keys[] = {kCGImageSourceCreateThumbnailFromImageAlways,
            kCGImageSourceCreateThumbnailFromImageIfAbsent,
            kCGImageSourceThumbnailMaxPixelSize, kCGImageSourceCreateThumbnailWithTransform};
        const void* values[] = {kCFBooleanFalse, kCFBooleanFalse, size, kCFBooleanTrue};
        auto options = CFDictionaryCreate(nullptr, keys, values, 4,
            &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
        auto image = CGImageSourceCreateThumbnailAtIndex(source, 0, options);
        CFRelease(size); CFRelease(options);
        if (!image) { std::cerr << "No embedded thumbnail " << argv[i] << '\n'; CFRelease(source); return 1; }
        const auto w = CGImageGetWidth(image), h = CGImageGetHeight(image);
        std::vector<unsigned char> pixels(w*h*4);
        auto rgb = CGColorSpaceCreateDeviceRGB();
        auto context = CGBitmapContextCreate(pixels.data(), w,h,8,w*4,rgb,kCGImageAlphaPremultipliedLast);
        if (!context) return 1;
        CGContextDrawImage(context, CGRectMake(0,0,w,h), image);
        bool nonblack = false;
        for (size_t p=0; p<pixels.size(); p+=4)
            nonblack |= pixels[p] || pixels[p+1] || pixels[p+2];
        auto props = CGImageSourceCopyPropertiesAtIndex(source,0,nullptr);
        int source_w = 0, source_h = 0;
        if (props) {
            auto pw = static_cast<CFNumberRef>(CFDictionaryGetValue(props,kCGImagePropertyPixelWidth));
            auto ph = static_cast<CFNumberRef>(CFDictionaryGetValue(props,kCGImagePropertyPixelHeight));
            if (pw) CFNumberGetValue(pw,kCFNumberIntType,&source_w);
            if (ph) CFNumberGetValue(ph,kCFNumberIntType,&source_h);
            CFRelease(props);
        }
        std::cout << argv[i] << ": embedded " << w << 'x' << h << ", nonblack=" << nonblack
                  << "; source " << source_w << 'x' << source_h << '\n';
        CGContextRelease(context); CGColorSpaceRelease(rgb);
        CGImageRelease(image); CFRelease(source);
        if (!nonblack) return 1;
    }
}
