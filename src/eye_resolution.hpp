#pragma once
#include <openxr/openxr.h>
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace thief {
struct EyeOutputPlan {
 uint32_t width{},height{};
 float scaleX{},scaleY{},offsetX{},offsetY{};
};
// Copy only the runtime-visible rays out of the centered native raster. The
// destination uses that same visible FOV, so cropping never changes world scale.
inline EyeOutputPlan planEyeOutput(const XrViewConfigurationView& view,const XrFovf& raster,const XrFovf& visible,double scale=1) {
 EyeOutputPlan p;
 if(!std::isfinite(scale)||scale<=0||scale>4)return {};
 const double angles[]{raster.angleLeft,raster.angleRight,raster.angleUp,raster.angleDown,
                       visible.angleLeft,visible.angleRight,visible.angleUp,visible.angleDown};
 for(double a:angles)if(!std::isfinite(a)||std::abs(a)>=1.56)return {};
 const double l=std::tan(double(raster.angleLeft)),r=std::tan(double(raster.angleRight));
 const double u=std::tan(double(raster.angleUp)),d=std::tan(double(raster.angleDown));
 if(r<=l||u<=d||visible.angleLeft>=visible.angleRight||visible.angleDown>=visible.angleUp)return {};
 const double x=(std::tan(double(visible.angleLeft))-l)/(r-l),y=(u-std::tan(double(visible.angleUp)))/(u-d);
 const double sx=(std::tan(double(visible.angleRight))-std::tan(double(visible.angleLeft)))/(r-l);
 const double sy=(std::tan(double(visible.angleUp))-std::tan(double(visible.angleDown)))/(u-d);
 if(x < -1e-6||y < -1e-6||x+sx>1.000001||y+sy>1.000001||sx<=0||sy<=0)return {};
 // No native-renderer tile alignment is required by an OpenXR swapchain.
 const double w=std::round(view.recommendedImageRectWidth*scale),h=std::round(view.recommendedImageRectHeight*scale);
 if(w<64||h<64||w>view.maxImageRectWidth||h>view.maxImageRectHeight||w>16384||h>16384)return {};
 p.width=uint32_t(w);p.height=uint32_t(h);
 p.offsetX=float(std::max(0.0,x));p.offsetY=float(std::max(0.0,y));
 p.scaleX=float(std::min(sx,1.0-p.offsetX));p.scaleY=float(std::min(sy,1.0-p.offsetY));
 return p;
}
struct EyeResolutionPlan {
 uint32_t width{},height{};
 double halfX{},halfY{},density{};
};
// The engine uses one allocation size for both eyes. Match the larger runtime
// recommendation, with only its required 8-pixel compute-tile alignment. FOV
// remains exactly per-eye; no symmetric extension, desktop aspect or density
// expansion. Most runtimes already return matching, tile-aligned dimensions.
inline EyeResolutionPlan planDirectEyeResolution(const XrViewConfigurationView* views,double scale=1){
 EyeResolutionPlan p;
 if(!views||!std::isfinite(scale)||scale<=0||scale>4)return {};
 double width{},height{};
 for(unsigned i=0;i<2;++i){
  if(!views[i].recommendedImageRectWidth||!views[i].recommendedImageRectHeight)return {};
  width=std::max(width,std::round(views[i].recommendedImageRectWidth*scale));
  height=std::max(height,std::round(views[i].recommendedImageRectHeight*scale));
 }
 width=std::ceil(width/8)*8;height=std::ceil(height/8)*8;
 if(width<64||height<64||width>16384||height>16384)return {};
 for(unsigned i=0;i<2;++i)if(width>views[i].maxImageRectWidth||height>views[i].maxImageRectHeight)return {};
 p.width=uint32_t(width);p.height=uint32_t(height);return p;
}
// Smallest centered, square-pixel raster covering both runtime frusta at the
// requested visible pixel density. No desktop aspect ratio belongs here.
// Centering remains necessary for native SSR's inverse-projection constants.
inline EyeResolutionPlan planEyeResolution(const XrViewConfigurationView* views,const XrView* located,double scale=1) {
 EyeResolutionPlan p;
 if(!views||!located||!std::isfinite(scale)||scale<=0||scale>4)return {};
 for(unsigned i=0;i<2;++i){
  const auto& f=located[i].fov;
  const double angles[]{f.angleLeft,f.angleRight,f.angleUp,f.angleDown};
  for(double a:angles)if(!std::isfinite(a)||std::abs(a)>=1.56)return {};
  if(f.angleLeft>=0||f.angleRight<=0||f.angleUp<=0||f.angleDown>=0||
     !views[i].recommendedImageRectWidth||!views[i].recommendedImageRectHeight)return {};
  const double l=-std::tan(double(f.angleLeft)),r=std::tan(double(f.angleRight));
  const double u=std::tan(double(f.angleUp)),d=-std::tan(double(f.angleDown));
  p.halfX=std::max({p.halfX,l,r});p.halfY=std::max({p.halfY,u,d});
  p.density=std::max({p.density,scale*views[i].recommendedImageRectWidth/(l+r),scale*views[i].recommendedImageRectHeight/(u+d)});
 }
 const double width=std::ceil(2*p.halfX*p.density/8)*8,height=std::ceil(2*p.halfY*p.density/8)*8;
 if(width<64||height<64||width>16384||height>16384)return {};
 for(unsigned i=0;i<2;++i)if(width>views[i].maxImageRectWidth||height>views[i].maxImageRectHeight)return {};
 p.width=uint32_t(width);p.height=uint32_t(height);
 return p;
}
}
