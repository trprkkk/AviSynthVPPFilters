#include "vpp_types.h"

#include <cstring>

namespace vpp {

const char* statusName(Status s) {
    switch (s) {
    case Status::Ok: return "ok";
    case Status::InvalidParam: return "invalid parameter";
    case Status::Unsupported: return "unsupported";
    case Status::OutOfMemory: return "out of memory";
    case Status::DeviceError: return "device error";
    case Status::NotFound: return "not found";
    }
    return "unknown";
}

std::string Format::str() const {
    std::string s = std::to_string(width) + "x" + std::to_string(height);
    s += " ";
    s += std::to_string(bitdepth) + "bit";
    if (planes == 1) {
        s += " gray";
    } else if (subX == 1 && subY == 1) {
        s += " 420";
    } else if (subX == 1 && subY == 0) {
        s += " 422";
    } else if (subX == 0 && subY == 0) {
        s += " 444";
    } else {
        s += " (" + std::to_string(subX) + "," + std::to_string(subY) + ")";
    }
    return s;
}

void HostFrame::alloc(const Format& f) {
    release();
    fmt_ = f;
    frame_.fmt = f;
    frame_.planes = f.planes;
    for (int p = 0; p < f.planes; ++p) {
        const int pitch = alignUp(f.rowBytes(p), 64);
        buf_[p].assign(static_cast<size_t>(pitch) * static_cast<size_t>(f.planeHeight(p)) + 64, 0);
        frame_.plane[p].ptr = buf_[p].data();
        frame_.plane[p].pitch = pitch;
        frame_.plane[p].width = f.planeWidth(p);
        frame_.plane[p].height = f.planeHeight(p);
    }
    for (int p = f.planes; p < 3; ++p) {
        frame_.plane[p] = Plane();
    }
}

void HostFrame::release() {
    for (auto& b : buf_) {
        b.clear();
        b.shrink_to_fit();
    }
    frame_ = Frame();
}

void copyPlane(uint8_t* dst, int dstPitch, const uint8_t* src, int srcPitch, int rowBytes, int height) {
    if (dstPitch == srcPitch && rowBytes == dstPitch) {
        std::memcpy(dst, src, static_cast<size_t>(rowBytes) * static_cast<size_t>(height));
        return;
    }
    for (int y = 0; y < height; ++y) {
        std::memcpy(dst + static_cast<size_t>(y) * dstPitch,
                    src + static_cast<size_t>(y) * srcPitch,
                    static_cast<size_t>(rowBytes));
    }
}

} // namespace vpp
