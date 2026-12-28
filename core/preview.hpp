#pragma once
#include <cstdint>
#include <string_view>

namespace native {
// Keep the preview independent from upload and never decode a file based on its suffix alone.
inline std::string_view pictureFormat(std::string_view data){
    if(data.size()>10 && data.substr(0,3)=="\xff\xd8\xff") return "image/jpeg";
    if(data.size()>24 && data.substr(0,8)=="\x89PNG\r\n\x1a\n") return "image/png";
    if(data.size()>16 && data.substr(0,4)=="RIFF" && data.substr(8,4)=="WEBP") return "image/webp";
    return {};
}

// Return a power-of-two decoder sample factor, or zero for an unsafe source size.
// Check each axis before multiplying. Even a very narrow image must fit the bound.
inline int previewSample(int64_t width,int64_t height){
    if(width<=0 || height<=0 || width>16384 || height>16384 || width*height>24000000) return 0;
    int sample=1;
    while(width>1280*sample || height>1280*sample) sample*=2;
    return sample;
}
}
