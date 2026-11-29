#pragma once
#include <array>
#include <cstdint>
#include <limits>

namespace thief {
inline constexpr float cinemaCanvasAspect=16.f/9.f;
struct CinemaCanvasRect {
 uint32_t x{},y{},width{},height{};
 constexpr bool operator==(const CinemaCanvasRect&)const=default;
};

// Native Flash and film composition use a centred 16:9 authoring area, even
// when the shared render target has a portrait headset extent. The separate
// native loading indicator needs loadingIndicatorRect before this crop.
constexpr CinemaCanvasRect cinemaCanvasRect(uint32_t width,uint32_t height,
 const std::array<uint32_t,4>& native={}){
 if(!width||!height||width>uint32_t(std::numeric_limits<int32_t>::max())||
    height>uint32_t(std::numeric_limits<int32_t>::max()))return {};
 uint32_t w=width,h=height;
 if(uint64_t(width)*9<=uint64_t(height)*16)
  h=uint32_t((uint64_t(width)*9+8)/16);
 else w=uint32_t((uint64_t(height)*16+4)/9);
 if(!w||!h)return {};
 // Keep native pixel rounding when these dimensions belong to THIS image.
 // Stale, eye-shaped or partial startup metadata must not change the canvas.
 const auto sameRoundedSize=[](uint32_t a,uint32_t b){return a>b?a-b<=1:b-a<=1;};
 if(native[0]==width&&native[1]==height&&native[2]&&native[3]&&
    native[2]<=width&&native[3]<=height&&sameRoundedSize(native[2],w)&&sameRoundedSize(native[3],h)){
  w=native[2];h=native[3];
 }
 return {(width-w)/2,(height-h)/2,w,h};
}

// LoadingScreen::Update renders its spinner with a separate 1280x720 UI
// primitive over the FULL target, outside the Flash/film canvas. Map that
// primitive into the same centred band, rather than clipping its lower rows
// or stretching a portrait backbuffer onto the widescreen panel.
constexpr CinemaCanvasRect loadingIndicatorRect(uint32_t width,uint32_t height,CinemaCanvasRect authored){
 const auto canvas=cinemaCanvasRect(width,height);
 if(!canvas.width||!canvas.height||!authored.width||!authored.height||
    authored.x>1280||authored.y>720||authored.width>1280-authored.x||authored.height>720-authored.y)return {};
 const auto rounded=[](uint64_t v,uint32_t d){return uint32_t((v+d/2)/d);};
 return {rounded(uint64_t(canvas.x)*1280+uint64_t(authored.x)*canvas.width,width),
         rounded(uint64_t(canvas.y)*720+uint64_t(authored.y)*canvas.height,height),
         rounded(uint64_t(authored.width)*canvas.width,width),
         rounded(uint64_t(authored.height)*canvas.height,height)};
}
// The native request and movie-active flags span fade-in/loading/fade-out.
// Phase5 is finished; zero-initialized storage is not an active load.
constexpr bool loadingScreenPhase(uint8_t requested,uint32_t phase,uint8_t active){
 return requested<=1&&active<=1&&phase<=4&&(requested==1||active==1);
}
struct NativeLoadingScreen {
 uint8_t requested{},movieActive{};uint32_t phase{5};
 bool active()const{return loadingScreenPhase(requested,phase,movieActive);}
 // Request(false) at2ba835 changes any nonzero phase to3 (fade start),
 // or phase0 to4. Update2bab48 starts the fade; only its timer completion
 // clears movieActive. That visual tail is not a gameplay-readiness signal.
 bool releasing()const{return requested==0&&movieActive==1&&(phase==3||phase==4);}
};
}
