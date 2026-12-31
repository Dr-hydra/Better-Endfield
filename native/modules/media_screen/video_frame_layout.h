#pragma once
#include "output_limits.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>

namespace BetterEndfieldNext::MediaScreen {

// A MediaCodec output buffer can be padded and cropped independently of
// both its container dimensions and the requested projection resolution.
struct VideoFrameLayout {
    int width, height, stride, slice_height;
    int left, top, crop_width, crop_height;
    int format;

    static bool Fits(int w, int h) {
        return w > 0 && h > 0 && w <= kMaxOutputDimension && h <= kMaxOutputDimension &&
            uint64_t(w) * h <= kMaxOutputPixels;
    }

    void Convert(const uint8_t* data, size_t bytes, std::vector<uint8_t>& rgba) const {
        const bool planar = format == 19 || format == 20;
        const bool nv21 = format == 0x11;
        if (!planar && !nv21 && format != 21 && format != 39)
            throw std::runtime_error("Unsupported decoder color layout " + std::to_string(format));
        if (!data || !Fits(crop_width,crop_height) || left < 0 || top < 0 ||
            width < crop_width || height < crop_height || left > width - crop_width || top > height - crop_height ||
            stride < width || slice_height < height || stride > 2*kMaxOutputDimension ||
            slice_height > 2*kMaxOutputDimension || (!planar && stride % 2 != 0))
            throw std::runtime_error("Invalid or oversized decoder crop/stride");
        const size_t luma = size_t(stride) * slice_height;
        const size_t chroma_stride = (stride + 1) / 2;
        const size_t plane = chroma_stride * ((slice_height + 1) / 2);
        const size_t last = size_t((top + crop_height - 1) / 2) * chroma_stride +
            (left + crop_width - 1) / 2;
        if (bytes < luma + (planar ? plane + last + 1 : 2 * last + 2))
            throw std::runtime_error("Incomplete decoder frame");

        rgba.resize(size_t(crop_width) * crop_height * 4);
        const auto* uv = data + luma;
        for (int y = 0; y < crop_height; ++y) {
            const auto* row = data + size_t(top + y) * stride + left;
            auto* out = rgba.data() + size_t(crop_height - 1 - y) * crop_width * 4;
            const size_t start = size_t((top + y) / 2) * chroma_stride;
            for (int x = 0; x < crop_width; ++x) {
                const size_t chroma = start + (left + x) / 2;
                const int c = std::max(0, int(row[x]) - 16);
                const int d = (planar ? uv[chroma] : uv[2*chroma + (nv21 ? 1 : 0)]) - 128;
                const int e = (planar ? uv[plane+chroma] : uv[2*chroma + (nv21 ? 0 : 1)]) - 128;
                out[4*x] = static_cast<uint8_t>(std::clamp((298*c + 409*e + 128) >> 8, 0, 255));
                out[4*x+1] = static_cast<uint8_t>(std::clamp((298*c - 100*d - 208*e + 128) >> 8, 0, 255));
                out[4*x+2] = static_cast<uint8_t>(std::clamp((298*c + 516*d + 128) >> 8, 0, 255));
                out[4*x+3] = 255;
            }
        }
    }
};

} // namespace BetterEndfieldNext::MediaScreen
