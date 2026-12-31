#pragma once

#include <cmath>
#include <cstddef>
#include <limits>

namespace betterendfieldnext::display {

struct Resolution {
    int width = 0;
    int height = 0;
    bool Valid() const { return width > 0 && height > 0; }
    bool operator==(const Resolution&) const = default;
};

struct Request {
    Resolution pixels;
    double scale = 0;
    int frame_rate = -1;
    int orientation = -1;
    bool Scaled() const { return !pixels.Valid() && std::isfinite(scale) && scale > 0; }

    // Explicit dimensions are already in output coordinates.
    template<class Query> Resolution Resolve(Query query) const {
        if (pixels.Valid()) return pixels;
        if (!Scaled()) return {};
        const Resolution size = query();
        const double width = size.width * scale, height = size.height * scale;
        if (!size.Valid() || width < 1 || height < 1 ||
            width > std::numeric_limits<int>::max() || height > std::numeric_limits<int>::max()) return {};
        return {static_cast<int>(width), static_cast<int>(height)};
    }
};

// Never undo a value subsequently supplied by the engine or another client.
template<class Value> struct Setting {
    Value previous{};
    Value requested{};
    bool owns = false;

    template<class Write> void Apply(Value current, Value target, bool readable, Write write) {
        if (readable && current == target) return;
        previous = current;
        requested = target;
        owns = readable;
        write(target);
    }
    template<class Write> void Restore(Value current, Write write) {
        if (owns && current == requested) write(previous);
        owns = false;
    }
};

struct Result {
    const char* failure = nullptr;
    bool restored = true;
};

// A successful write owns a rollback slot even if the following dirty mark fails.
template<class Write, class Dirty, class Refresh, class Verify, class Restore>
Result ApplyBatch(size_t count, Write write, Dirty dirty, Refresh refresh, Verify verify, Restore restore) {
    size_t changed = 0;
    Result result;
    while (changed < count) {
        if (!write(changed)) {
            // A managed method can throw after modifying the object.
            if (!verify(changed, true)) ++changed;
            result.failure = "write";
            break;
        }
        const size_t index = changed++;
        if (!dirty(index)) { result.failure = "mark dirty"; break; }
    }
    if (!result.failure && !refresh()) result.failure = "refresh";
    if (!result.failure) {
        for (size_t index = 0; index < changed; ++index)
            if (!verify(index, false)) { result.failure = "readback"; break; }
    }
    if (result.failure && changed) {
        for (size_t index = changed; index > 0; --index) {
            if (!restore(index - 1) || !dirty(index - 1)) result.restored = false;
        }
        if (!refresh()) result.restored = false;
        for (size_t index = 0; index < changed; ++index)
            if (!verify(index, true)) result.restored = false;
    }
    return result;
}

} // namespace betterendfieldnext::display
