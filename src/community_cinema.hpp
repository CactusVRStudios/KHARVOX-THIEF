#pragma once
// Shaak4 community-vr-1.3, adapted to the native cinema swapchains.
#include <openxr/openxr.h>
#include <cmath>

namespace thief::communityCinema {
inline XrVector3f screenLocal(const XrPosef& screen, const XrVector3f& point) {
    const auto& q = screen.orientation;
    const XrVector3f v{point.x-screen.position.x, point.y-screen.position.y, point.z-screen.position.z};
    const XrVector3f t{2*(q.z*v.y-q.y*v.z), 2*(q.x*v.z-q.z*v.x), 2*(q.y*v.x-q.x*v.y)};
    return {v.x+q.w*t.x+q.z*t.y-q.y*t.z,
            v.y+q.w*t.y+q.x*t.z-q.z*t.x,
            v.z+q.w*t.z+q.y*t.x-q.x*t.y};
}

inline bool project(const XrCompositionLayerQuad& quad, const XrView& eye, XrCompositionLayerProjectionView& view) {
    const auto p = screenLocal(quad.pose, eye.pose.position);
    if (!(p.z > .02f) || !std::isfinite(p.z)) return false;
    float halfWidth = quad.size.width*.5f, halfHeight = quad.size.height*.5f;
    view = {XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW};
    view.subImage=quad.subImage;
    view.pose = {quad.pose.orientation, eye.pose.position};
    view.fov = {std::atan2(-halfWidth-p.x,p.z), std::atan2(halfWidth-p.x,p.z),
                std::atan2(halfHeight-p.y,p.z), std::atan2(-halfHeight-p.y,p.z)};
    return std::isfinite(view.fov.angleLeft) && std::isfinite(view.fov.angleRight) &&
           std::isfinite(view.fov.angleUp) && std::isfinite(view.fov.angleDown);
}

// Keep frame data alive until xrEndFrame. Both eyes must be valid, otherwise
// the existing per-eye quads stay in the frame unchanged.
struct Film {
 XrCompositionLayerProjection layer{XR_TYPE_COMPOSITION_LAYER_PROJECTION};
 XrCompositionLayerProjectionView views[2]{};
 bool prepare(const XrCompositionLayerBaseHeader* const* layers,const XrView* eyes){
  for(unsigned i=0;i<2;++i){
   if(!layers[i]||layers[i]->type!=XR_TYPE_COMPOSITION_LAYER_QUAD||
      layers[i]->space!=layers[0]->space)return false;
   const auto& quad=*reinterpret_cast<const XrCompositionLayerQuad*>(layers[i]);
   if(quad.eyeVisibility!=(i?XR_EYE_VISIBILITY_RIGHT:XR_EYE_VISIBILITY_LEFT)||
      !(quad.size.width>0&&quad.size.height>0)||!project(quad,eyes[i],views[i]))return false;
  }
  layer.space=layers[0]->space;layer.layerFlags=layers[0]->layerFlags;
  layer.viewCount=2;layer.views=views;
  return true;
 }
};
}
