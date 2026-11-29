#pragma once
#include <cstdint>
#include <vector>
namespace thief {
struct BindingsImage {unsigned width{},height{};std::vector<uint8_t> rgba;};
// Decode once; the PNG remains unchanged. Composite transparent pixels over a
// dark panel in linear light. The uploaded texture is opaque, sRGB encoded.
// Room flame sprites opt into retaining straight alpha instead of panel compositing.
BindingsImage loadBindingsImage(const wchar_t* path,bool preserveAlpha=false);
}
