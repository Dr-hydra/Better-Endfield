// Standalone sampler for the local preview. Input is one ACL buffer, not a Unity
// AnimationClip. Binding masks, Avatar data and root motion belong to the caller.
#include <acl/decompression/decompress.h>
#include <acl/core/track_writer.h>
#include <rtm/quatf.h>
#include <rtm/scalarf.h>
#include <rtm/vector4f.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <new>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <limits>
#include <memory>
#include <stdexcept>
#include <vector>

namespace {
namespace fs = std::filesystem;
namespace layout = acl::acl_impl;
static_assert(sizeof(float) == 4 && std::numeric_limits<float>::is_iec559);
constexpr size_t commonSize = sizeof(layout::raw_buffer_header) + sizeof(layout::tracks_header);

void require(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

// ACL's tag check does not know the length of the caller's allocation. Check
// the on-disk sizes before asking ACL to follow its section offsets.
void validateSections(const acl::compressed_tracks& clip) {
    const auto available = clip.get_size() - commonSize;
    const auto count = clip.get_num_tracks(), frames = clip.get_num_samples_per_track();
    const auto fits = [available](uint32_t offset, uint64_t length) {
        return offset <= available && length <= available - offset;
    };
    if (clip.get_track_type() == acl::track_type8::float1f) {
        require(available >= sizeof(layout::scalar_tracks_header), "Short scalar header");
        const auto& h = layout::get_scalar_tracks_header(clip);
        require(fits(h.metadata_per_track, count) && fits(h.track_constant_values, 0)
                && fits(h.track_range_values, 0)
                && fits(h.track_animated_values, (uint64_t(h.num_bits_per_frame) * frames + 7) / 8),
                "Invalid scalar section");
        return;
    }
    require(available >= sizeof(layout::transform_tracks_header), "Short QVV header");
    require(!clip.has_database(), "External ACL databases are not supported");
    const auto& h = layout::get_transform_tracks_header(clip);
    const auto& header = layout::get_tracks_header(clip);
    const bool stripped = clip.has_stripped_keyframes();
    const size_t stride = stripped ? sizeof(layout::stripped_segment_header_t) : sizeof(layout::segment_header);
    const size_t maskBytes = ((count + 15) / 16) * (header.get_has_scale() ? 3 : 2) * sizeof(uint32_t);
    require(h.num_segments > 0 && h.num_segments <= frames
            && fits(h.segment_headers_offset, h.num_segments * stride)
            && fits(h.sub_track_types_offset, maskBytes)
            && fits(h.constant_track_data_offset, 0) && fits(h.clip_range_data_offset, 0),
            "Invalid QVV section");
    if (h.has_multiple_segments()) {
        require(fits(sizeof(h), (h.num_segments + 1) * sizeof(uint32_t)), "Short segment index");
        const auto* starts = h.get_segment_start_indices();
        require(starts[0] == 0, "Invalid first segment");
        for (uint32_t i = 1; i < h.num_segments; ++i)
            require(starts[i] > starts[i - 1] && starts[i] < frames, "Invalid segment range");
    }
    for (uint32_t i = 0; i < h.num_segments; ++i) {
        const layout::segment_header& segment = stripped
            ? static_cast<const layout::segment_header&>(h.get_stripped_segment_headers()[i])
            : h.get_segment_headers()[i];
        require(fits(segment.segment_data, (uint64_t(segment.animated_pose_bit_size) + 7) / 8),
                "Invalid animation segment");
    }
}

// Seek snaps to the requested frame in the original timeline. For stripped
// keys ACL then interpolates between surviving samples. Rounding again while
// writing individual tracks would collapse that interpolation to a neighbour.
struct SampleSettings : acl::decompression_settings {
    static constexpr bool is_per_track_rounding_supported() { return false; }
};

struct Frame : acl::track_writer {
    // Inherit ACL's identity rotation, zero translation and clip-defined scale.
    // Default and constant sub-tracks are written as well as animated ones.
    std::vector<float> values;
    explicit Frame(size_t size) : values(size) {}
    void RTM_SIMD_CALL write_float1(uint32_t i, rtm::scalarf_arg0 v) { values[i] = rtm::scalar_cast(v); }
    void RTM_SIMD_CALL write_rotation(uint32_t i, rtm::quatf_arg0 v) { rtm::quat_store(v, values.data() + i * 10); }
    void RTM_SIMD_CALL write_translation(uint32_t i, rtm::vector4f_arg0 v) { rtm::vector_store3(v, values.data() + i * 10 + 4); }
    void RTM_SIMD_CALL write_scale(uint32_t i, rtm::vector4f_arg0 v) { rtm::vector_store3(v, values.data() + i * 10 + 7); }
};

// Use a separate file beside the requested output. Failed decoding never
// publishes a partial clip or truncates any pre-existing session file.
class Output {
    fs::path temporary;
    std::ofstream stream;
public:
    explicit Output(const fs::path& destination) {
        std::error_code error;
        const auto stamp = static_cast<unsigned long long>(
            std::chrono::steady_clock::now().time_since_epoch().count());
        temporary = destination;
        temporary += ".part-" + std::to_string(stamp);
        stream.open(temporary, std::ios::binary | std::ios::trunc);
        require(bool(stream), "Cannot create temporary output");
    }
    Output(const Output&) = delete;
    Output& operator=(const Output&) = delete;
    ~Output() {
        stream.close();
        if (!temporary.empty()) {
            std::error_code ignored;
            fs::remove(temporary, ignored);
        }
    }
    void write(const Frame& frame) {
        stream.write(reinterpret_cast<const char*>(frame.values.data()),
                     static_cast<std::streamsize>(frame.values.size() * sizeof(float)));
        require(bool(stream), "Cannot write decoded frame");
    }
    void publish(const fs::path& destination) {
        stream.flush();
        require(bool(stream), "Cannot flush decoded output");
        stream.close();
        require(bool(stream), "Cannot close decoded output");
        std::error_code error;
        fs::rename(temporary, destination, error);
        if (error) {
            // Windows does not replace an existing target. The caller owns a fresh
            // session file, but retry after removing an old one for parity.
            fs::remove(destination, error);
            error.clear();
            fs::rename(temporary, destination, error);
        }
        require(!error, "Cannot publish output");
        temporary.clear();
    }
};

struct DecodedInfo { int tracks; int frames; int width; float rate; int version; };

DecodedInfo decode(const fs::path& source, const fs::path& target) {
    std::ifstream input(source, std::ios::binary | std::ios::ate);
    require(bool(input), "Cannot open input");
    require(!fs::exists(target) || !fs::equivalent(source, target), "Output must differ from input");
    const std::streamoff size = input.tellg();
    // Preserve the existing probe's per-clip bounds and add an output byte bound.
    require(size >= static_cast<std::streamoff>(commonSize) && size <= 100000000, "Invalid input size");
    constexpr size_t alignment = 64;
    const size_t allocation = (size_t(size) + 64 + alignment - 1) & ~(alignment - 1);
    struct AlignedDelete { void operator()(void* pointer) const { ::operator delete(pointer, std::align_val_t(alignment)); } };
    using Storage = std::unique_ptr<void, AlignedDelete>;
    Storage buffer(::operator new(allocation, std::align_val_t(alignment), std::nothrow));
    require(buffer != nullptr, "Cannot allocate input");
    std::memset(static_cast<char*>(buffer.get()) + size, 0, 64);
    input.seekg(0);
    require(bool(input.read(static_cast<char*>(buffer.get()), size)), "Truncated input");
    acl::error_result error;
    const auto* clip = acl::make_compressed_tracks(buffer.get(), &error);
    require(clip != nullptr, error.c_str());
    const uint64_t declared = clip->get_size();
    require(declared >= commonSize && (declared == uint64_t(size) ||
            ((declared + 15) & ~uint64_t(15)) == uint64_t(size)), "ACL buffer size differs from file size");
    require(clip->get_version() == acl::compressed_tracks_version16::v02_01_00, "Expected ACL 2.1 (v10)");
    const auto count = clip->get_num_tracks(), frames = clip->get_num_samples_per_track();
    const auto rate = clip->get_sample_rate();
    const auto type = clip->get_track_type();
    require(type == acl::track_type8::qvvf || type == acl::track_type8::float1f, "Expected QVV or float1 tracks");
    const uint32_t width = type == acl::track_type8::qvvf ? 10 : 1;
    require(count > 0 && count <= 10000 && frames > 0 && frames <= 100000
            && uint64_t(count) * frames * width * sizeof(float) <= INT32_MAX
            && rate > 0 && std::isfinite(rate) && std::isfinite(float(frames) / rate), "Invalid ACL dimensions");
    validateSections(*clip);
    acl::decompression_context<SampleSettings> context;
    require(context.initialize(*clip), "Cannot initialize ACL decoder");
    Frame frame(size_t(count) * width);
    Output output(target);
    for (uint32_t index = 0; index < frames; ++index) {
        std::fill(frame.values.begin(), frame.values.end(), std::numeric_limits<float>::quiet_NaN());
        context.seek(float(index) / rate, acl::sample_rounding_policy::nearest);
        context.decompress_tracks(frame);
        for (const auto value : frame.values) require(std::isfinite(value), "Missing or non-finite sample");
        output.write(frame);
    }
    output.publish(target);
    return { int(count), int(frames), int(width), rate, int(clip->get_version()) };
}
} // namespace

#if defined(BEM_ACL_LIBRARY)
extern "C" __attribute__((visibility("default")))
int bem_acl_decode(const char* input, const char* output, int* tracks, int* frames, int* width, float* rate, int* version) {
    try {
        const auto info = decode(fs::path(input), fs::path(output));
        if (tracks) *tracks = info.tracks;
        if (frames) *frames = info.frames;
        if (width) *width = info.width;
        if (rate) *rate = info.rate;
        if (version) *version = info.version;
        return 0;
    } catch (const std::exception& ex) {
        std::cerr << "bem_acl: " << ex.what() << '\n';
        return 1;
    }
}
#else
#if defined(_WIN32)
int wmain(int argc, wchar_t** argv) {
#else
int main(int argc, char** argv) {
#endif
    if (argc != 3) {
        std::cerr << "Usage: bem_acl <input.bin> <output.bin>\n";
        return 2;
    }
    try {
        const auto info = decode(fs::path(argv[1]), fs::path(argv[2]));
        std::cout << std::setprecision(std::numeric_limits<float>::max_digits10)
                  << "{\"tracks\":" << info.tracks << ",\"frames\":" << info.frames << ",\"width\":" << info.width
                  << ",\"rate\":" << info.rate << ",\"version\":" << info.version << "}\n";
        return 0;
    } catch (const std::exception& ex) {
        std::cerr << "bem_acl: " << ex.what() << '\n';
        return 1;
    }
}
#endif
