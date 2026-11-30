#include "avs_bridge.h"

namespace vpp {
namespace avs {

bool formatFromVideoInfo(const VideoInfo& vi, Format& fmt, std::string& err) {
    if (!vi.HasVideo()) {
        err = "clip has no video";
        return false;
    }
    if (!vi.IsPlanar() || vi.IsRGB()) {
        err = "only planar YUV input is supported (Y, YUV420, YUV422, YUV444)";
        return false;
    }
    if (vi.width <= 0 || vi.height <= 0) {
        err = "invalid frame size";
        return false;
    }

    Format f;
    f.width = vi.width;
    f.height = vi.height;
    f.bitdepth = vi.BitsPerComponent();
    if (f.bitdepth < 8 || f.bitdepth > 16) {
        err = "unsupported bit depth " + std::to_string(f.bitdepth);
        return false;
    }
    if (vi.IsY()) {
        f.planes = 1;
        f.subX = 0;
        f.subY = 0;
    } else {
        f.planes = 3;
        f.subX = vi.GetPlaneWidthSubsampling(PLANAR_U);
        f.subY = vi.GetPlaneHeightSubsampling(PLANAR_U);
        if (f.subX > 2 || f.subY > 2) {
            err = "unsupported chroma subsampling";
            return false;
        }
    }
    fmt = f;
    return true;
}

// AviSynth+ identifies planes with bit flags (PLANAR_Y=1, PLANAR_U=2, PLANAR_V=4),
// not with 0/1/2 indices: GetReadPtr(1) returns the luma plane again.
static int planeFlag(int p) {
    switch (p) {
        case 0: return PLANAR_Y;
        case 1: return PLANAR_U;
        case 2: return PLANAR_V;
        case 3: return PLANAR_A;
        default: return PLANAR_Y;
    }
}

static void fillFrame(const PVideoFrame& src, const Format& fmt, Frame& out, bool readOnly) {
    out = Frame();
    out.fmt = fmt;
    out.planes = fmt.planes;
    for (int p = 0; p < fmt.planes; ++p) {
        const int flag = planeFlag(p);
        out.plane[p].ptr = readOnly ? const_cast<uint8_t*>(src->GetReadPtr(flag)) : src->GetWritePtr(flag);
        out.plane[p].pitch = src->GetPitch(flag);
        out.plane[p].width = fmt.planeWidth(p);
        out.plane[p].height = fmt.planeHeight(p);
    }
}

bool wrapFrameRead(const PVideoFrame& src, const Format& fmt, Frame& out) {
    if (!src) return false;
    fillFrame(src, fmt, out, true);
    return true;
}

bool wrapFrameWrite(PVideoFrame& dst, const Format& fmt, Frame& out) {
    if (!dst) return false;
    fillFrame(dst, fmt, out, false);
    return true;
}

} // namespace avs
} // namespace vpp
