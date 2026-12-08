#pragma once
#include "pause_bindings_image.hpp"
#include "controller_guide_layout.hpp"
#include "alpha_settings.hpp"
#include <filesystem>
#include <array>
#include <memory>

#include "static_cinema_image.hpp"

template<class Api> class ControllerGuideImage {
 const wchar_t* environment;thief::ControllerGuide placement;bool shown{};
 StaticCinemaImage<Api> image;
public:
 ControllerGuideImage(Api& a,XrSession s,XrSpace l,ID3D12Device* d,ID3D12CommandQueue* q,const std::vector<int64_t>& formats,const wchar_t* env,thief::ControllerGuide where):environment(env),placement(where),image(a,s,l,d,q,formats){}
 bool fill(XrCompositionLayerQuad& quad,bool visible,const XrCompositionLayerQuad& screen){
  if(!image.fill(quad,visible,screen,[&]{
   auto asset=cinemaAssetPath(environment);
   const auto layout=thief::alphaSettings().leftLayout;
   if(layout==thief::AlphaSettings::LeftLayout::StandardSticks)return std::filesystem::path{};
   if(!asset.empty()&&layout!=thief::AlphaSettings::LeftLayout::Off){
    const std::wstring prefix=layout==thief::AlphaSettings::LeftLayout::Full?L"full-":L"sticks-";
    asset.replace_filename(placement==thief::ControllerGuide::Notes?L"left-hand-notes.png":prefix+asset.filename().wstring());
   }
   return asset;
  })){if(!visible&&shown){shown=false;logf("pause bindings hidden");}return false;}
  const circlevr::Pose anchor{{screen.pose.orientation.x,screen.pose.orientation.y,screen.pose.orientation.z,screen.pose.orientation.w},
   {screen.pose.position.x,screen.pose.position.y,screen.pose.position.z}};
  const auto placed=thief::controllerGuidePlacement(anchor,screen.size.width,screen.size.height,float(quad.subImage.imageRect.extent.width)/quad.subImage.imageRect.extent.height,placement);
  if(placed.width<=0||placed.height<=0)return false;
  quad.size={placed.width,placed.height};
  quad.pose={{placed.pose.orientation.x,placed.pose.orientation.y,placed.pose.orientation.z,placed.pose.orientation.w},
   {placed.pose.position.x,placed.pose.position.y,placed.pose.position.z}};
  if(!shown){shown=true;logf("controller guide shown panel=%u size=%.3fx%.3fm; outside 16:9 screen",unsigned(placement),quad.size.width,quad.size.height);}return true;
 }
 bool destroy(){return image.destroy();}
};

// Each panel fails independently, and each immutable image is uploaded once.
template<class Api> class PauseBindingsLayer {
 std::array<std::unique_ptr<ControllerGuideImage<Api>>,3> panels;
public:
 PauseBindingsLayer(Api& xr,XrSession session,XrSpace local,ID3D12Device* device,ID3D12CommandQueue* queue,const std::vector<int64_t>& formats){
  constexpr const wchar_t* paths[]{L"THIEF_CONTROLLER_LEFT_IMAGE",L"THIEF_CONTROLLER_RIGHT_IMAGE",L"THIEF_CONTROLLER_NOTES_IMAGE"};
  for(unsigned i=0;i<panels.size();++i)panels[i]=std::make_unique<ControllerGuideImage<Api>>(xr,session,local,device,queue,formats,paths[i],thief::ControllerGuide(i));
 }
 unsigned fill(std::array<XrCompositionLayerQuad,3>& quads,bool visible,const XrCompositionLayerQuad& screen){
  unsigned count{};for(auto& panel:panels)if(panel->fill(quads[count],visible,screen))++count;return count;
 }
 bool destroy(){bool safe=true;for(auto& panel:panels)if(!panel->destroy())safe=false;return safe;}
};
