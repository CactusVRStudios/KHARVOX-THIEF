#pragma once
#include "scene_state.hpp"
#include "tower_geometry_gpu.hpp"
#include <safetyhook.hpp>
#include <atomic>
#include <mutex>

namespace thief::TowerGeometryEye {
enum class Phase { idle, first, second };
inline std::atomic<Phase> phase{};
inline std::mutex mutex;
inline std::array<std::mutex, 32> tableLocks;
inline std::vector<uintptr_t> meshes;
inline std::vector<tower::Part> parts;
inline std::vector<tower::Region> spans;
using EmitView = void(*)(const tower::View*, uint8_t, uint32_t, uint32_t, uintptr_t);
inline EmitView emitView{};
inline uint32_t descriptorSize{};
inline uint64_t frame{}, width{}, packedSize{};
inline uintptr_t asyncMode{}, poolSlot{};
inline ID3D12Resource* pool{};
inline tower::Snapshot snapshot;
inline bool installed{}, awaitingRetirement{};
inline std::atomic<unsigned> bindings{}, mismatches{};
inline std::atomic<unsigned> preparedMaterialCalls{}, recoveredMaterialCalls{}, rejectedMaterialCalls{};
inline std::atomic<unsigned> missingStreamMaterialCalls{};
inline unsigned sectionPartCount{};

inline void collect(safetyhook::Context& ctx) {
    if (phase.load(std::memory_order_acquire) != Phase::first || ctx.r9 != frame) return;
    const auto mesh = ctx.rcx;
    const auto name = tower::field<const char*>(mesh, 0x178);
    if (!name || std::strncmp(name, "col-tower-", 10) || !tower::collapseModel(name)) return;
    std::lock_guard guard(mutex);
    if (std::find(meshes.begin(), meshes.end(), mesh) == meshes.end()) meshes.push_back(mesh);
    // Both eyes always execute the original allocation, deformer and dependency jobs.
}

inline void begin(uint64_t nextFrame) {
    if (awaitingRetirement || !installed) return;
    meshes.clear(); parts.clear(); spans.clear();
    frame = nextFrame;
    sectionPartCount = 0;
    if (!tower::field<uint8_t>(asyncMode, 0)) phase.store(Phase::first, std::memory_order_release);
}

inline bool finishFirst() {
    if (phase.exchange(Phase::idle, std::memory_order_acq_rel) != Phase::first) return false;
    std::lock_guard guard(mutex);
    if (meshes.empty()) return false;
    // Same resource indirection used by the native skinning SRV builder.
    uintptr_t wrapper{}, resourceSlot{};
    if (!readField(poolSlot, wrapper) || !wrapper || !readField(wrapper + 8, resourceSlot) ||
        !resourceSlot || !readField(resourceSlot, pool) || !pool) return false;
    auto desc = pool->GetDesc();
    if (desc.Dimension != D3D12_RESOURCE_DIMENSION_BUFFER || !desc.Width || desc.Width > UINT32_MAX) return false;
    width = desc.Width;
    // Sort the small set of mesh pointers before appending their contiguous
    // tables. Avoid repeatedly moving hundreds of large saved view arrays.
    std::sort(meshes.begin(), meshes.end(), [](uintptr_t a, uintptr_t b) {
        return tower::field<uintptr_t>(a, 0x188) < tower::field<uintptr_t>(b, 0x188);
    });
    for (auto mesh : meshes) {
        auto count = tower::field<uint32_t>(mesh, 0x1c0) & 0x7fffffff;
        auto base = tower::field<uintptr_t>(mesh, 0x188);
        if (!base || count > 256 || !tower::field<uintptr_t>(mesh, 0x118) ||
            tower::field<uintptr_t>(mesh, 0x110) || tower::field<uintptr_t>(mesh, 0x168) ||
            (tower::field<uint32_t>(mesh, 0xf4) & 0x20)) continue;
        const auto name = tower::field<const char*>(mesh, 0x178);
        if (!name || !tower::collapseModel(name)) continue;
        const bool section = std::string_view(name).starts_with("col-tower-sect-");
        const auto before = parts.size();
        for (unsigned i = 0; i < count; ++i) {
            const auto sub = base + 0x400 * i;
            if (!parts.empty() && sub <= parts.back().sub) continue;
            if (!parts.emplace_back().inspect(sub, frame, reinterpret_cast<uintptr_t>(pool), width)) parts.pop_back();
        }
        if (section) sectionPartCount += static_cast<unsigned>(parts.size() - before);
    }
    for (const auto& part : parts) {
        for (unsigned i = 0; i < part.first.size(); ++i) {
            if (!(part.dynamic & (1u << i))) continue;
            const auto& v = part.first[i];
            spans.push_back({v.offset, v.offset + uint64_t(v.stride) * v.count});
        }
    }
    packedSize = tower::pack(spans);
    return packedSize != 0;
}

inline void replay(ID3D12CommandQueue* queue) {
    if (!packedSize || tower::field<uint8_t>(asyncMode, 0)) return;
    if (!snapshot.copy(queue, pool, spans, packedSize)) {
        static ULONGLONG next{};
        if (GetTickCount64() >= next) {
            next = GetTickCount64() + 5000;
            logf("stereo tower GPU snapshot unavailable frame=%llu parts=%zu", frame, parts.size());
        }
        return;
    }
    for (auto& part : parts) {
        part.replay = part.first;
        for (unsigned i = 0; i < part.replay.size(); ++i)
            if ((part.dynamic & (1u << i)) &&
                !tower::locate(part.replay[i], spans, reinterpret_cast<uintptr_t>(snapshot.buffer()))) return;
    }
    descriptorSize = snapshot.descriptorSize();
    if (!descriptorSize) return;
    bindings = 0;
    mismatches = 0;
    preparedMaterialCalls = recoveredMaterialCalls = rejectedMaterialCalls = 0;
    missingStreamMaterialCalls = 0;
    awaitingRetirement = true;
    phase.store(Phase::second, std::memory_order_release);
}

inline void writeView(tower::Part& part, unsigned i, const tower::View& view) {
    // The native draw paths can either copy this CPU staging descriptor to the
    // draw heap or emit an SRV from the normalized record. Supply both.
    auto* record = reinterpret_cast<tower::View*>(part.sub + 0x128) + i;
    std::memcpy(record, &view, sizeof(view));
    emitView(record, 0, 0, record->count, part.originalTable + size_t(i) * descriptorSize);
}

inline tower::Part* partForViews(uintptr_t views) {
    const auto sub = views - 0x128;
    if (parts.empty() || sub < parts.front().sub || sub > parts.back().sub) return nullptr;
    auto it = std::lower_bound(parts.begin(), parts.end(), sub,
        [](const tower::Part& p, uintptr_t address){return p.sub < address;});
    return it != parts.end() && it->sub == sub ? &*it : nullptr;
}

inline void bind(safetyhook::Context& ctx) {
    if (phase.load(std::memory_order_acquire) != Phase::second) return;
    auto* found = partForViews(ctx.r15);
    if (!found) return;
    auto& part = *found;
    const auto sub = part.sub;
    std::lock_guard guard(tableLocks[(sub >> 10) % tableLocks.size()]);
    // The native function has just rebuilt the entire table, including its
    // optional slot-7 alias. Remember this invocation's fresh right-eye views.
    part.applied = false;
    const auto layout = ctx.rbx == part.originalTable ? part.layout(frame, width) : tower::Layout::incompatible;
    if (layout == tower::Layout::incompatible) {
        ++mismatches;
        return;
    }
    part.native = tower::field<tower::Views>(sub, 0x128);
    for (unsigned i = 0; i < part.native.size(); ++i) {
        if (!(part.dynamic & (1u << i))) continue;
        // Keep the current native allocation tag available to non-render consumers.
        part.replay[i].tag = part.native[i].tag;
        writeView(part, i, part.replay[i]);
    }
    part.applied = true;
    part.suppliedMissingStreams = layout == tower::Layout::missingStreams;
    ++bindings;
}

// The native material loop also consumes cached vertex tables without first
// rebuilding them. R15 holds the normalized views, RDI the optional CPU
// descriptor source. With RDI == 0 the game emits the requested SRVs directly.
inline void materialViews(safetyhook::Context& ctx) {
    if (phase.load(std::memory_order_acquire) != Phase::second) return;
    auto* part = partForViews(ctx.r15);
    if (!part) return;
    std::lock_guard guard(tableLocks[(part->sub >> 10) % tableLocks.size()]);
    if ((ctx.rdi && ctx.rdi != part->originalTable) || !part->sameGeometry(frame)) {
        ++rejectedMaterialCalls;
        return;
    }
    if (part->applied && tower::field<tower::View>(ctx.r15, 0) == part->replay[0]) {
        ++preparedMaterialCalls;
        if (part->suppliedMissingStreams) ++missingStreamMaterialCalls;
        return;
    }
    const auto layout = part->layout(frame, width);
    if (layout == tower::Layout::incompatible) {
        ++rejectedMaterialCalls;
        return;
    }
    // This helper consumes the array synchronously. Each recording thread
    // keeps the native static streams and substitutes only its own draw inputs.
    static thread_local tower::Views drawViews;
    drawViews = tower::field<tower::Views>(ctx.r15, 0);
    for (unsigned i = 0; i < drawViews.size(); ++i) {
        if (!(part->dynamic & (1u << i))) continue;
        drawViews[i].resource = part->replay[i].resource;
        drawViews[i].offset = part->replay[i].offset;
    }
    ctx.r15 = reinterpret_cast<uintptr_t>(drawViews.data());
    ctx.rdi = 0;
    ++recoveredMaterialCalls;
    if (layout == tower::Layout::missingStreams) ++missingStreamMaterialCalls;
}

inline void endRecording() {
    if (phase.exchange(Phase::idle, std::memory_order_acq_rel) != Phase::second) return;
    // MainDrawCore joined the workers. Every recorded draw already has its own
    // shader-visible descriptors. The staging table belongs to the game again.
    std::lock_guard guard(mutex);
    for (auto& part : parts) {
        if (!part.applied || tower::field<uintptr_t>(part.sub, 0x3c8) != part.originalTable ||
            tower::field<uintptr_t>(part.sub, 0x78) != part.skin ||
            tower::field<uintptr_t>(part.sub, 0x90) != part.model) continue;
        for (unsigned i = 0; i < part.native.size(); ++i) {
            if ((part.dynamic & (1u << i)) &&
                tower::field<tower::View>(part.sub, 0x128 + i * sizeof(tower::View)) == part.replay[i])
                writeView(part, i, part.native[i]);
        }
        part.applied = false;
    }
}

inline void retire(bool completed) {
    if (!awaitingRetirement) return;
    static ULONGLONG next{};
    if (!completed || GetTickCount64() >= next) {
        next = GetTickCount64() + 1000;
        logf("stereo tower GPU snapshot frame=%llu parts=%zu regions=%zu bytes=%llu vertexTables=%u layoutMisses=%u retired=%d sectionParts=%u materialPrepared=%u materialRecovered=%u materialRejected=%u missingStreamDraws=%u",
             frame, parts.size(), spans.size(), packedSize, bindings.load(), mismatches.load(), completed,
             sectionPartCount, preparedMaterialCalls.load(), recoveredMaterialCalls.load(), rejectedMaterialCalls.load(),
             missingStreamMaterialCalls.load());
    }
    awaitingRetirement = !completed;
}

inline bool install(uintptr_t base) {
    constexpr std::array<uint8_t,18> worker{
        0x48,0x8b,0xcf,0x48,0x8b,0x14,0xc2,0xe8,0xf0,0x84,0xe5,0xff,0x8b,0x87,0x04,0x01,0,0};
    constexpr std::array<uint8_t,15> tableEnd{
        0xff,0x90,0xc0,0,0,0,0x48,0x8b,0x4c,0x24,0x50,0x48,0x33,0xcc,0xe8};
    constexpr std::array<uint8_t,11> emit{
        0x40,0x55,0x53,0x57,0x48,0x8d,0x6c,0x24,0xc1,0x48,0x81};
    constexpr std::array<uint8_t,11> pools{
        0x48,0x8d,0x05,0xfa,0xe8,0xd9,0x04,0x48,0x8d,0x04,0xd8};
    constexpr std::array<uint8_t,7> queueMode{0x80,0x3d,0x7b,0xd6,0xd9,0x01,0};
    constexpr std::array<uint8_t,19> materialLoop{
        0x48,0x8b,0x7c,0x24,0x70,0x66,0x66,0x66,0x0f,0x1f,0x84,0,0,0,0,0,0x48,0x8b,0x01};
    constexpr std::array<uint8_t,5> optionalTable{0x48,0x85,0xff,0x74,0x26};
    const auto matches = [base]<size_t N>(uintptr_t rva, const std::array<uint8_t,N>& expected) {
        std::array<uint8_t,N> actual{};
        return readField(base + rva, actual) && actual == expected;
    };
    if (!matches(0x1934394, worker) || !matches(0x1783877, tableEnd) ||
        !matches(0x15fbed0, emit) || !matches(0x151b80f, pools) ||
        !matches(0x193696f, queueMode) || !matches(0x19eb980, materialLoop) ||
        !matches(0x19eb9a8, optionalTable)) return false;
    emitView = reinterpret_cast<EmitView>(base + 0x15fbed0);
    asyncMode = base + 0x36d3ff1;
    poolSlot = base + 0x62ba110 + 5 * sizeof(uintptr_t);
    static auto* bindHook = new safetyhook::MidHook(safetyhook::create_mid(reinterpret_cast<void*>(base + 0x178387d), bind));
    if (!*bindHook) return false;
    static auto* materialHook = new safetyhook::MidHook(safetyhook::create_mid(reinterpret_cast<void*>(base + 0x19eb985), materialViews));
    if (!*materialHook) { bindHook->reset(); return false; }
    static auto* collectHook = new safetyhook::MidHook(safetyhook::create_mid(reinterpret_cast<void*>(base + 0x193439b), collect));
    if (!*collectHook) { materialHook->reset(); bindHook->reset(); return false; }
    return installed = true;
}
}
