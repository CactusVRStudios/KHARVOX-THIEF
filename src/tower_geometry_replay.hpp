#pragma once
#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <cstring>
#include <string_view>
#include <vector>

namespace thief::tower {
inline bool collapseModel(std::string_view name) {
    if (!name.starts_with("col-tower-")) return false;
    name.remove_prefix(sizeof("col-tower-") - 1);
    if (name.starts_with("sect-1-")) {
        const auto part = name.substr(sizeof("sect-1-") - 1);
        return part == "base" || part == "floor" || part == "wall-main" ||
               part == "wall-l-a" || part == "wall-l-b" ||
               part == "wall-r-a" || part == "wall-r-b";
    }
    return name == "sect-2" || name == "sect-3" || name == "sect-4" ||
           name == "sect-5" || name.find("collapse-") != name.npos;
}

template<class T> T field(uintptr_t address, size_t offset) {
    T value;
    std::memcpy(&value, reinterpret_cast<const void*>(address + offset), sizeof value);
    return value;
}

// Native ndgi buffer view used by the material's vertex binding loop.
struct View {
    uintptr_t resource;
    uint64_t tag;
    uint32_t offset, stride, count, format;
    bool operator==(const View&) const = default;
};
static_assert(sizeof(View) == 32 && offsetof(View, offset) == 0x10);
using Views = std::array<View, 21>;

struct Region { uint64_t begin, end, destination{}; };
inline bool skinView(const View& view, uintptr_t pool, uint64_t capacity) {
    return view.resource == pool && (view.tag >> 32) == 0x28050000 &&
           uint32_t(view.tag) == view.offset && view.stride <= 256 &&
           std::has_single_bit(view.stride) && view.offset % view.stride == 0 &&
           view.count && !(view.format & ~0x7fu) &&
           uint64_t(view.offset) + uint64_t(view.count) * view.stride <= capacity;
}

enum class Layout { incompatible, complete, missingStreams };

struct Part {
    uintptr_t sub{}, skin{}, model{}, originalTable{};
    uintptr_t owner{}, asset{};
    uint64_t indices{};
    uint32_t indexCount{};
    Views first{}, replay{}, native{};
    bool applied{}, suppliedMissingStreams{};
    uint32_t dynamic{};

    bool inspect(uintptr_t address, uint64_t frame, uintptr_t pool, uint64_t capacity) {
        sub = address;
        const auto flags = field<uint32_t>(sub, 0x20);
        if (!(flags & 0x20000) || (flags & 0x100000) || field<uint64_t>(sub, 0xa0) != frame ||
            !field<uintptr_t>(sub, 0x18) || !field<uint64_t>(sub, 8) || field<uintptr_t>(sub, 0x70) ||
            field<uintptr_t>(sub, 0x80) || field<uintptr_t>(sub, 0x88)) return false;
        skin = field<uintptr_t>(sub, 0x78);
        model = field<uintptr_t>(sub, 0x90);
        originalTable = field<uintptr_t>(sub, 0x3c8);
        owner = field<uintptr_t>(sub, 0x3e8);
        asset = field<uintptr_t>(sub, 0x3e0);
        indexCount = field<uint32_t>(sub, 0);
        indices = field<uint64_t>(sub, 8);
        if (!skin || !model || !originalTable || !owner || !asset || !indexCount) return false;
        first = field<Views>(sub, 0x128);
        if (!skinView(first[0], pool, capacity) || first[0].tag != field<uint64_t>(skin, 4)) return false;
        dynamic = 0;
        for (unsigned i = 0; i < first.size(); ++i) {
            if (first[i].resource != pool) continue;
            if (!skinView(first[i], pool, capacity)) return false;
            dynamic |= 1u << i;
        }
        return true;
    }

    bool sameGeometry(uint64_t frame) const {
        return field<uint64_t>(sub, 0xa0) == frame && field<uintptr_t>(sub, 0x78) == skin &&
               field<uintptr_t>(sub, 0x90) == model && field<uintptr_t>(sub, 0x3e8) == owner &&
               field<uintptr_t>(sub, 0x3e0) == asset && field<uint32_t>(sub, 0) == indexCount &&
               field<uint64_t>(sub, 8) == indices;
    }

    Layout layout(uint64_t frame, uint64_t capacity) const {
        if (!sameGeometry(frame)) return Layout::incompatible;
        const auto* right = reinterpret_cast<const View*>(sub + 0x128);
        bool missing = false;
        for (unsigned i = 0; i < first.size(); ++i) {
            const auto& left = first[i];
            const auto& current = right[i];
            if (!(dynamic & (1u << i))) {
                if (current.resource == first[0].resource) return Layout::incompatible;
                continue;
            }
            if (left.stride != current.stride || left.count != current.count || left.format != current.format)
                return Layout::incompatible;
            // The native builder retains the vertex declaration when the
            // second eye receives no skin allocation for this stream.
            if (!current.resource && !current.tag && !current.offset) missing = true;
            else if (!skinView(current, left.resource, capacity)) return Layout::incompatible;
        }
        if (missing) {
            // Distinguish the observed empty allocation from a different mesh
            // layout reusing this slot. Every static stream must still match.
            for (unsigned i = 0; i < first.size(); ++i)
                if (!(dynamic & (1u << i)) && right[i] != first[i]) return Layout::incompatible;
        }
        return missing ? Layout::missingStreams : Layout::complete;
    }
};

// Merge ranges before packing. Preserve the original low eight offset bits so
// FirstElement is exact for every validated element stride, including aliases.
inline uint64_t pack(std::vector<Region>& spans) {
    std::sort(spans.begin(), spans.end(), [](const Region& a, const Region& b){return a.begin < b.begin;});
    size_t used = 0;
    for (const auto span : spans) {
        if (used && span.begin <= spans[used-1].end + 1024)
            spans[used-1].end = std::max(spans[used-1].end, span.end);
        else
            spans[used++] = span;
    }
    spans.resize(used);
    uint64_t size = 0;
    for (auto& span : spans) {
        span.destination = ((size + 255) & ~uint64_t(255)) + (span.begin & 255);
        size = span.destination + span.end - span.begin;
    }
    return size;
}
inline bool locate(View& view, const std::vector<Region>& spans, uintptr_t snapshot) {
    auto after = std::upper_bound(spans.begin(), spans.end(), view.offset,
        [](uint32_t offset, const Region& span){return offset < span.begin;});
    if (after == spans.begin()) return false;
    const auto& span = *std::prev(after);
    if (uint64_t(view.offset) + uint64_t(view.stride) * view.count > span.end) return false;
    const auto packed = span.destination + view.offset - span.begin;
    if (packed > UINT32_MAX) return false;
    // The native SRV emitter uses resource and byte offset. These views are
    // private to that emitter and never go through the game's tagged allocator.
    view.resource = snapshot;
    view.offset = uint32_t(packed);
    return true;
}
}
