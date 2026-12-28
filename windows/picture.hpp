#pragma once
#include "media.hpp"
#include "preview.hpp"
#include <wincodec.h>
#include <algorithm>

namespace media {
struct Picture {
    Wide name;
    UINT sourceWidth=0,sourceHeight=0,width=0,height=0;
    size_t bytes=0;
    int index=-1;
    bool test=false;
    std::vector<BYTE> pixels;
};

inline void imageCheck(HRESULT hr){
    if(FAILED(hr)) throw Error{"无法预览，请检查图片是否完整"};
}
struct Apartment {
    Apartment(){imageCheck(CoInitializeEx(nullptr,COINIT_MULTITHREADED));}
    ~Apartment(){CoUninitialize();}
};

inline WICBitmapTransformOptions orientation(IWICBitmapFrameDecode* frame){
    ComPtr<IWICMetadataQueryReader> metadata;
    if(FAILED(frame->GetMetadataQueryReader(metadata.GetAddressOf()))) return WICBitmapTransformRotate0;
    PROPVARIANT value{};
    if(FAILED(metadata->GetMetadataByName(L"/app1/ifd/{ushort=274}",&value))) return WICBitmapTransformRotate0;
    auto code=value.vt==VT_UI2?value.uiVal:0;
    PropVariantClear(&value);
    switch(code){
        case 2:return WICBitmapTransformFlipHorizontal;
        case 3:return WICBitmapTransformRotate180;
        case 4:return WICBitmapTransformFlipVertical;
        case 5:return WICBitmapTransformOptions(WICBitmapTransformRotate90|WICBitmapTransformFlipHorizontal);
        case 6:return WICBitmapTransformRotate90;
        case 7:return WICBitmapTransformOptions(WICBitmapTransformRotate270|WICBitmapTransformFlipHorizontal);
        case 8:return WICBitmapTransformRotate270;
        default:return WICBitmapTransformRotate0;
    }
}

inline Picture decodePicture(const Path& name,std::string_view bytes,int index){
    auto format=pictureFormat(bytes);
    const bool png=!_wcsicmp(name.extension().c_str(),L".png");
    if(!canPreview(name) || bytes.size()>MaxAttachments || format!=(png?"image/png":"image/jpeg"))
        throw Error{"图片内容与文件名不符，无法预览"};
    Apartment apartment;
    ComPtr<IWICImagingFactory> factory;
    imageCheck(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(factory.GetAddressOf())));
    ComPtr<IWICStream> stream;
    imageCheck(factory->CreateStream(stream.GetAddressOf()));
    // WIC borrows the selected memory until CopyPixels completes. Never use URL or shell handlers.
    imageCheck(stream->InitializeFromMemory((BYTE*)bytes.data(),DWORD(bytes.size())));
    ComPtr<IWICBitmapDecoder> decoder;
    imageCheck(CoCreateInstance(png?CLSID_WICPngDecoder:CLSID_WICJpegDecoder,nullptr,
                                CLSCTX_INPROC_SERVER,IID_PPV_ARGS(decoder.GetAddressOf())));
    imageCheck(decoder->Initialize(stream.Get(),WICDecodeMetadataCacheOnDemand));
    ComPtr<IWICBitmapFrameDecode> frame;
    imageCheck(decoder->GetFrame(0,frame.GetAddressOf()));
    Picture result;
    result.name=name.filename().wstring();
    result.bytes=bytes.size();
    result.index=index;
    imageCheck(frame->GetSize(&result.sourceWidth,&result.sourceHeight));
    auto sample=previewSample(result.sourceWidth,result.sourceHeight);
    if(!sample) throw Error{"预览最多 2400 万像素，单边最多 16384 像素"};
    ComPtr<IWICBitmapScaler> scaler;
    IWICBitmapSource* source=frame.Get();
    if(sample>1){
        imageCheck(factory->CreateBitmapScaler(scaler.GetAddressOf()));
        imageCheck(scaler->Initialize(source,(result.sourceWidth+sample-1)/sample,
            (result.sourceHeight+sample-1)/sample,WICBitmapInterpolationModeLinear));
        source=scaler.Get();
    }
    ComPtr<IWICBitmapFlipRotator> rotation;
    auto transform=png?WICBitmapTransformRotate0:orientation(frame.Get());
    if(transform!=WICBitmapTransformRotate0){
        imageCheck(factory->CreateBitmapFlipRotator(rotation.GetAddressOf()));
        imageCheck(rotation->Initialize(source,transform));
        source=rotation.Get();
    }
    ComPtr<IWICFormatConverter> converted;
    imageCheck(factory->CreateFormatConverter(converted.GetAddressOf()));
    imageCheck(converted->Initialize(source,GUID_WICPixelFormat32bppPBGRA,WICBitmapDitherTypeNone,
                                     nullptr,0,WICBitmapPaletteTypeCustom));
    imageCheck(converted->GetSize(&result.width,&result.height));
    if(previewSample(result.width,result.height)!=1) throw Error{"预览尺寸无效"};
    result.pixels.resize(result.width*result.height*4);
    imageCheck(converted->CopyPixels(nullptr,result.width*4,UINT(result.pixels.size()),result.pixels.data()));
    // Composite premultiplied alpha onto white for the GDI DIB.
    for(size_t i=0;i<result.pixels.size();i+=4){
        int white=255-result.pixels[i+3];
        for(int channel=0;channel<3;++channel) result.pixels[i+channel]+=white;
    }
    return result;
}

inline INT_PTR CALLBACK pictureDialog(HWND dlg,UINT msg,WPARAM wp,LPARAM lp){
    if(msg==WM_INITDIALOG){
        auto& p=*reinterpret_cast<const Picture*>(lp);
        SetWindowLongPtrW(dlg,DWLP_USER,lp);
        SetWindowTextW(dlg,(L"本机预览 · "+p.name).c_str());
        auto details=std::to_wstring(p.sourceWidth)+L" × "+std::to_wstring(p.sourceHeight)+
                     L"   ·   "+std::to_wstring((p.bytes+1023)/1024)+L" KiB";
        SetDlgItemTextW(dlg,782,details.c_str());
        ShowWindow(GetDlgItem(dlg,783),p.index<0?SW_HIDE:SW_SHOW);
        if(p.test) PostMessageW(dlg,WM_COMMAND,IDOK,0);
        return TRUE;
    }
    if(msg==WM_DRAWITEM && wp==781){
        auto p=reinterpret_cast<const Picture*>(GetWindowLongPtrW(dlg,DWLP_USER));
        if(!p) return FALSE;
        auto item=reinterpret_cast<DRAWITEMSTRUCT*>(lp);
        auto r=item->rcItem;
        int width=r.right-r.left,height=r.bottom-r.top;
        double scale=std::min(double(width)/p->width,double(height)/p->height);
        int w=std::max(1,int(p->width*scale)),h=std::max(1,int(p->height*scale));
        FillRect(item->hDC,&r,GetSysColorBrush(COLOR_BTNFACE));
        BITMAPINFO info{};
        info.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);
        info.bmiHeader.biWidth=LONG(p->width);info.bmiHeader.biHeight=-LONG(p->height);
        info.bmiHeader.biPlanes=1;info.bmiHeader.biBitCount=32;
        SetStretchBltMode(item->hDC,HALFTONE);
        SetBrushOrgEx(item->hDC,0,0,nullptr);
        StretchDIBits(item->hDC,(width-w)/2,(height-h)/2,w,h,0,0,p->width,p->height,
                      p->pixels.data(),&info,DIB_RGB_COLORS,SRCCOPY);
        return TRUE;
    }
    if(msg==WM_COMMAND && (LOWORD(wp)==IDOK || LOWORD(wp)==IDCANCEL || LOWORD(wp)==783)){
        EndDialog(dlg,LOWORD(wp));return TRUE;
    }
    return FALSE;
}
}
