#pragma once
namespace thief {
// The mod's XR/preparation threads never submit native game render lists.
// Keep their GPU work out of native capture/HUD locks (which can allocate
// textures or wait on driver startup on the game thread).
inline thread_local unsigned internalGraphicsDepth{};
struct InternalGraphicsScope {
 InternalGraphicsScope(){++internalGraphicsDepth;}
 ~InternalGraphicsScope(){--internalGraphicsDepth;}
 InternalGraphicsScope(const InternalGraphicsScope&)=delete;
};
inline bool internalGraphicsWork(){return internalGraphicsDepth!=0;}
}
