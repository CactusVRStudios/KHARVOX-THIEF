#pragma once
#include "transport.hpp"
#include <array>
struct DrawCounts { std::array<uint64_t,5> calls{}; };
void observeDrawLists(UINT count,ID3D12CommandList* const* lists);
void excludeDrawList(ID3D12GraphicsCommandList* list);
void beginDrawMeasurement();
DrawCounts endDrawMeasurement();
