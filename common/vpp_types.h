// AviSynthVPPFilters - shared frame/format types (no GPU dependency).
#pragma once

#include <cstdint>
#include <cstddef>
#include <string>
#include <vector>

namespace vpp {

enum class Status {
    Ok = 0,
    InvalidParam,
    Unsupported,
    OutOfMemory,
    DeviceError,
    NotFound
};

const char* statusName(Status s);

// Planar YUV layout description.  subX/subY are log2 chroma subsampling
// factors (4:2:0 -> 1,1 / 4:2:2 -> 1,0 / 4:4:4 -> 0,0).
struct Format {
    int width = 0;
    int height = 0;
    int bitdepth = 8;
    int subX = 1;
    int subY = 1;
    int planes = 3;

    int pixelBytes() const { return bitdepth > 8 ? 2 : 1; }
    uint32_t maxValue() const { return (1u << bitdepth) - 1u; }
    bool monochrome() const { return planes == 1; }
    int planeWidth(int p) const { return p <= 0 ? width : (width >> subX); }
    int planeHeight(int p) const { return p <= 0 ? height : (height >> subY); }
    int rowBytes(int p) const { return planeWidth(p) * pixelBytes(); }

    bool sameLayout(const Format& o) const {
        return width == o.width && height == o.height && bitdepth == o.bitdepth
            && subX == o.subX && subY == o.subY && planes == o.planes;
    }
    std::string str() const;
};

struct Plane {
    uint8_t* ptr = nullptr;
    int pitch = 0;   // bytes per row
    int width = 0;   // pixels
    int height = 0;
};

struct Frame {
    Plane plane[3];
    int planes = 0;
    Format fmt;
    // Source frame number, used by the temporal filters to detect a jump.
    int index = 0;

    bool valid() const { return planes > 0 && plane[0].ptr != nullptr; }
};

inline int alignUp(int v, int a) { return (v + a - 1) / a * a; }

// Host frame with its own storage (64-byte aligned rows). Used by the selftest
// and by filters that need a staging copy.
class HostFrame {
public:
    void alloc(const Format& f);
    void release();
    Frame& frame() { return frame_; }
    const Frame& frame() const { return frame_; }
    const Format& format() const { return fmt_; }
private:
    Format fmt_;
    std::vector<uint8_t> buf_[3];
    Frame frame_;
};

void copyPlane(uint8_t* dst, int dstPitch, const uint8_t* src, int srcPitch, int rowBytes, int height);

} // namespace vpp
