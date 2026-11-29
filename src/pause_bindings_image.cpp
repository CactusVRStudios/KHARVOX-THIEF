#include "pause_bindings_image.hpp"
#include <windows.h>
#include <wincodec.h>
#include <wrl/client.h>
#include <algorithm>
#include <cmath>
#include <stdexcept>
namespace thief {
BindingsImage loadBindingsImage(const wchar_t* path,bool preserveAlpha){
 const auto init=CoInitializeEx(nullptr,COINIT_MULTITHREADED);
 if(FAILED(init)&&init!=RPC_E_CHANGED_MODE)throw std::runtime_error("bindings COM initialization");
 struct Apartment {bool owned;~Apartment(){if(owned)CoUninitialize();}} apartment{SUCCEEDED(init)};
 using Microsoft::WRL::ComPtr;
 auto check=[](HRESULT hr){if(FAILED(hr))throw std::runtime_error("bindings PNG decode");};
 ComPtr<IWICImagingFactory> factory;ComPtr<IWICBitmapDecoder> decoder;
 ComPtr<IWICBitmapFrameDecode> frame;ComPtr<IWICFormatConverter> converter;
 check(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&factory)));
 check(factory->CreateDecoderFromFilename(path,nullptr,GENERIC_READ,WICDecodeMetadataCacheOnLoad,&decoder));
 check(decoder->GetFrame(0,&frame));BindingsImage image;check(frame->GetSize(&image.width,&image.height));
 if(!image.width||!image.height||image.width>8192||image.height>8192||uint64_t(image.width)*image.height>16*1024*1024)
  throw std::runtime_error("bindings PNG dimensions");
 check(factory->CreateFormatConverter(&converter));
 check(converter->Initialize(frame.Get(),GUID_WICPixelFormat32bppRGBA,WICBitmapDitherTypeNone,nullptr,0,WICBitmapPaletteTypeCustom));
 image.rgba.resize(size_t(image.width)*image.height*4);
 check(converter->CopyPixels(nullptr,image.width*4,UINT(image.rgba.size()),image.rgba.data()));
 if(preserveAlpha)return image;
 float linear[256]{};for(unsigned i=0;i<256;++i){const float v=i/255.f;linear[i]=v<=.04045f?v/12.92f:std::pow((v+.055f)/1.055f,2.4f);}
 for(size_t i=0;i<image.rgba.size();i+=4){
  const float a=image.rgba[i+3]/255.f;
  for(unsigned c=0;c<3;++c){const float v=linear[image.rgba[i+c]]*a+.006f*(1-a);
   image.rgba[i+c]=uint8_t(std::clamp(std::lround(255*(v<=.0031308f?v*12.92f:1.055f*std::pow(v,1/2.4f)-.055f)),0l,255l));
  }
  image.rgba[i+3]=255;
 }
 return image;
}
}
