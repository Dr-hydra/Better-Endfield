#pragma once
#include "bem.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace BetterEndfieldNext::CustomModel {

struct BemSkinInfluence {
    float weight;
    int32_t bone_index;
};
static_assert(sizeof(BemSkinInfluence) == 8);

// Share the runtime's layout, zero-weight filtering, ordering and normalization.
// Each consumer writes directly into its own representation. No second array of
// decoded influences is needed by the fixed-width WebGL exporter.
template<class Reserve, class Emit, class InvalidWeight>
inline bool VisitBemSkin(const BemComponent& component, Reserve reserve, Emit emit, InvalidWeight invalidWeight) {
    const auto& info = component.info;
    if ((info.stride2 != 4 && info.stride2 != 12 && info.stride2 != 32) ||
        component.streams[2].size() != static_cast<size_t>(info.vertex_count) * info.stride2)
        return false;
    reserve(info.vertex_count);
    for (uint32_t v = 0; v < info.vertex_count; ++v) {
        const uint8_t* data = component.streams[2].data() + static_cast<size_t>(v) * info.stride2;
        const uint8_t* indices = data + info.stride2 - 4;
        std::array<BemSkinInfluence, 4> influences{};
        uint8_t count = 0;
        float sum = 0;
        for (int k = 0; k < (info.stride2 == 4 ? 1 : 4); ++k) {
            float weight = 1.0f; int32_t bone = 0;
            if (info.stride2 == 32) {
                // BEM 1.2 uncompressed layout: float32 weights, UInt32 indices.
                uint32_t index = 0;
                std::memcpy(&weight, data + k * 4, sizeof(weight));
                std::memcpy(&index, data + 16 + k * 4, sizeof(index));
                if (component.skip_validation ? weight==0.0f : !(weight > 0.0f)) continue;
                if (index>INT32_MAX || (!component.skip_validation && (!std::isfinite(weight) || index > 255))) return false;
                bone = static_cast<int32_t>(index);
            } else {
                uint16_t packed = 65535;
                if (info.stride2 == 12) std::memcpy(&packed, data + k * 2, sizeof(packed));
                if (!packed) continue;
                weight = static_cast<float>(packed) / 65535.0f;
                bone = indices[k];
            }
            influences[count++] = {weight, bone};
            sum += weight;
        }
        if (!component.skip_validation && (!count || std::abs(sum - 1.0f) > 0.01f)) {
            invalidWeight(v, sum);
            return false;
        }
        if(!component.skip_validation) std::sort(influences.begin(), influences.begin() + count,
            [](const auto& a, const auto& b) { return a.weight > b.weight; });
        if (!component.skip_validation)
            for (int k = 0; k < count; ++k) influences[k].weight /= sum;
        emit(v, influences, count);
    }
    return true;
}

} // namespace BetterEndfieldNext::CustomModel
