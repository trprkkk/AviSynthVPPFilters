#include "cl_backend.h"

#include <cstring>
#include <map>
#include <vector>

#include "cl_dyn.h"
#include "cl_source.h"
#include "vpp_math.h"

namespace vpp {
namespace {

constexpr int kPitchAlign = 256;
constexpr int kNumVariants = 2;   // 0 = 8 bit, 1 = >8 bit

struct ClState {
    cl::Api api;
    cl_platform_id platform = nullptr;
    cl_device_id device = nullptr;
    cl_context context = nullptr;
    cl_command_queue queue = nullptr;
    cl_program program[kNumVariants] = { nullptr, nullptr };
    std::map<std::string, cl_kernel> kernels[kNumVariants];
    std::vector<uint8_t> staging;
    std::string name;

    static int variant(const Format& f) { return f.bitdepth > 8 ? 1 : 0; }

    cl_kernel kernel(const Format& f, const char* kernelName) {
        auto& map = kernels[variant(f)];
        auto it = map.find(kernelName);
        return it == map.end() ? nullptr : it->second;
    }

    Status exec2D(cl_kernel k, int w, int h) {
        if (w <= 0 || h <= 0) return Status::Ok;
        const size_t gws[2] = { static_cast<size_t>(w), static_cast<size_t>(h) };
        const cl_int e = api.EnqueueNDRangeKernel(queue, k, 2, nullptr, gws, nullptr, 0, nullptr, nullptr);
        return e == CL_SUCCESS ? Status::Ok : Status::DeviceError;
    }
};

struct ClDevFrame : DevFrame {
    ClState* state = nullptr;
    cl_mem mem[3] = { nullptr, nullptr, nullptr };
    ~ClDevFrame() override {
        if (!state) return;
        for (auto& m : mem) {
            if (m) state->api.ReleaseMemObject(m);
            m = nullptr;
        }
    }
};

inline cl_mem toMem(const void* p) { return reinterpret_cast<cl_mem>(const_cast<void*>(p)); }

template <typename T>
bool setArg(ClState* st, cl_kernel k, cl_uint idx, const T& v) {
    return st->api.SetKernelArg(k, idx, sizeof(T), &v) == CL_SUCCESS;
}

class ClFilterBase : public IFilter {
public:
    ClFilterBase(ClState* state, const Format& in, const Format& out)
        : state_(state), in_(in), out_(out) {}

protected:
    cl_kernel kernel(const char* name) const { return state_->kernel(in_, name); }

    // Runs one kernel over every plane; setArgs(kernel, plane, srcPitch, dstPitch).
    template <typename SetArgs>
    Status perPlane(DevFrame& in, DevFrame& out, const char* kernelName, SetArgs setArgs) {
        cl_kernel k = kernel(kernelName);
        if (!k) return Status::NotFound;
        const int bpp = in_.pixelBytes();
        for (int p = 0; p < in_.planes; ++p) {
            if (!setArgs(k, p, in.pitch[p] / bpp, out.pitch[p] / bpp)) return Status::DeviceError;
            const Status st = state_->exec2D(k, in_.planeWidth(p), in_.planeHeight(p));
            if (st != Status::Ok) return st;
        }
        return Status::Ok;
    }

    // Runs 'kernelName' over the luma plane only and passes the chroma planes
    // through unchanged; setExtra binds the filter specific arguments after the
    // common (dst, src, w, h, spitch, dpitch) prefix.
    template <typename SetExtra>
    Status lumaOnly(DevFrame& in, DevFrame& out, const char* kernelName, SetExtra setExtra) {
        cl_kernel k = kernel(kernelName);
        if (!k) return Status::NotFound;
        const int bpp = in_.pixelBytes();
        const int w = in_.planeWidth(0);
        const int h = in_.planeHeight(0);
        const bool ok = setArg(state_, k, 0, toMem(out.plane[0]))
            && setArg(state_, k, 1, toMem(in.plane[0]))
            && setArg(state_, k, 2, w)
            && setArg(state_, k, 3, h)
            && setArg(state_, k, 4, in.pitch[0] / bpp)
            && setArg(state_, k, 5, out.pitch[0] / bpp)
            && setExtra(k);
        if (!ok) return Status::DeviceError;
        const Status st = state_->exec2D(k, w, h);
        if (st != Status::Ok) return st;
        return copyPlanesFrom(in, out, 1);
    }

    // Copies every plane from 'first' onwards unchanged; used by the filters
    // that only touch luma.
    Status copyPlanesFrom(DevFrame& in, DevFrame& out, int first) {
        if (first >= in.planes) return Status::Ok;
        cl_kernel k = kernel("vpp_copy");
        if (!k) return Status::NotFound;
        const int bpp = in_.pixelBytes();
        for (int p = first; p < in.planes; ++p) {
            const int w = in_.planeWidth(p);
            const int h = in_.planeHeight(p);
            if (!setArg(state_, k, 0, toMem(out.plane[p]))
                || !setArg(state_, k, 1, toMem(in.plane[p]))
                || !setArg(state_, k, 2, w)
                || !setArg(state_, k, 3, h)
                || !setArg(state_, k, 4, in.pitch[p] / bpp)
                || !setArg(state_, k, 5, out.pitch[p] / bpp)) {
                return Status::DeviceError;
            }
            const Status st = state_->exec2D(k, w, h);
            if (st != Status::Ok) return st;
        }
        return Status::Ok;
    }

    ClState* state_;
    Format in_;
    Format out_;
};

// ------------------------------------------------------------------ resize
class ClResize : public ClFilterBase {
public:
    ClResize(ClState* state, const Format& in, const Format& out, const ResizeParam& prm)
        : ClFilterBase(state, in, out), prm_(prm) {}

    const char* name() const override { return "resize"; }

    Status init(const Format&, const Format&) override {
        for (int p = 0; p < out_.planes; ++p) {
            const int pitch = alignUp(out_.rowBytes(p), kPitchAlign);
            const size_t size = static_cast<size_t>(pitch) * static_cast<size_t>(in_.planeHeight(p));
            cl_int e = CL_SUCCESS;
            scratch_[p] = state_->api.CreateBuffer(state_->context, CL_MEM_READ_WRITE, size, nullptr, &e);
            if (e != CL_SUCCESS || !scratch_[p]) return Status::OutOfMemory;
            scratchPitch_[p] = pitch;
        }
        return Status::Ok;
    }

    ~ClResize() override {
        for (auto& m : scratch_) {
            if (m) state_->api.ReleaseMemObject(m);
            m = nullptr;
        }
    }

    Status run(DevFrame& in, DevFrame& out) override {
        cl_kernel k = kernel("vpp_resize_axis");
        if (!k) return Status::NotFound;
        const int bpp = in_.pixelBytes();
        const float b = static_cast<float>(prm_.b);
        const float c = static_cast<float>(prm_.c);
        const int cubic = prm_.cubic ? 1 : 0;
        const float maxv = static_cast<float>(in_.maxValue());

        for (int p = 0; p < in_.planes; ++p) {
            const int sw = in_.planeWidth(p);
            const int sh = in_.planeHeight(p);
            const int dw = out_.planeWidth(p);
            const int dh = out_.planeHeight(p);
            const int spitch = in.pitch[p] / bpp;
            const int tmpPitch = scratchPitch_[p] / bpp;
            const int dpitch = out.pitch[p] / bpp;

            // Horizontal pass: sw x sh -> dw x sh (stored in the scratch buffer).
            int axis = 0;
            float scale = static_cast<float>(sw) / static_cast<float>(dw);
            bool ok = setArg(state_, k, 0, scratch_[p])
                   && setArg(state_, k, 1, toMem(in.plane[p]))
                   && setArg(state_, k, 2, sw)
                   && setArg(state_, k, 3, sh)
                   && setArg(state_, k, 4, spitch)
                   && setArg(state_, k, 5, dw)
                   && setArg(state_, k, 6, sh)
                   && setArg(state_, k, 7, tmpPitch)
                   && setArg(state_, k, 8, axis)
                   && setArg(state_, k, 9, scale)
                   && setArg(state_, k, 10, cubic)
                   && setArg(state_, k, 11, b)
                   && setArg(state_, k, 12, c)
                   && setArg(state_, k, 13, maxv);
            if (!ok) return Status::DeviceError;
            Status st = state_->exec2D(k, dw, sh);
            if (st != Status::Ok) return st;

            // Vertical pass: dw x sh -> dw x dh.
            axis = 1;
            scale = static_cast<float>(sh) / static_cast<float>(dh);
            ok = setArg(state_, k, 0, toMem(out.plane[p]))
              && setArg(state_, k, 1, scratch_[p])
              && setArg(state_, k, 2, dw)
              && setArg(state_, k, 3, sh)
              && setArg(state_, k, 4, tmpPitch)
              && setArg(state_, k, 5, dw)
              && setArg(state_, k, 6, dh)
              && setArg(state_, k, 7, dpitch)
              && setArg(state_, k, 8, axis)
              && setArg(state_, k, 9, scale)
              && setArg(state_, k, 10, cubic)
              && setArg(state_, k, 11, b)
              && setArg(state_, k, 12, c)
              && setArg(state_, k, 13, maxv);
            if (!ok) return Status::DeviceError;
            st = state_->exec2D(k, dw, dh);
            if (st != Status::Ok) return st;
        }
        return Status::Ok;
    }

private:
    ResizeParam prm_;
    cl_mem scratch_[3] = { nullptr, nullptr, nullptr };
    int scratchPitch_[3] = { 0, 0, 0 };
};

// ------------------------------------------------------------------ deband
class ClDeband : public ClFilterBase {
public:
    ClDeband(ClState* state, const Format& in, const Format& out, const DebandParam& prm)
        : ClFilterBase(state, in, out), prm_(prm) {}

    const char* name() const override { return "deband"; }
    Status init(const Format&, const Format&) override { return Status::Ok; }

    Status run(DevFrame& in, DevFrame& out) override {
        const float maxv = static_cast<float>(in_.maxValue());
        const float scale = maxv / 255.0f;
        const int r = vpp_deband_radius(prm_.range);
        const float thre = static_cast<float>(prm_.thre) * scale;
        const float dither = static_cast<float>(prm_.dither) * scale;
        const unsigned int seed = static_cast<unsigned int>(prm_.seed);
        return perPlane(in, out, "vpp_deband",
            [&](cl_kernel k, int p, int spitch, int dpitch) {
                const int w = in_.planeWidth(p);
                const int h = in_.planeHeight(p);
                return setArg(state_, k, 0, toMem(out.plane[p]))
                    && setArg(state_, k, 1, toMem(in.plane[p]))
                    && setArg(state_, k, 2, w)
                    && setArg(state_, k, 3, h)
                    && setArg(state_, k, 4, spitch)
                    && setArg(state_, k, 5, dpitch)
                    && setArg(state_, k, 6, r)
                    && setArg(state_, k, 7, thre)
                    && setArg(state_, k, 8, dither)
                    && setArg(state_, k, 9, seed)
                    && setArg(state_, k, 10, maxv);
            });
    }

private:
    DebandParam prm_;
};

// ------------------------------------------------------------------ smooth
class ClSmooth : public ClFilterBase {
public:
    ClSmooth(ClState* state, const Format& in, const Format& out, const SmoothParam& prm)
        : ClFilterBase(state, in, out), prm_(prm) {}

    const char* name() const override { return "smooth"; }
    Status init(const Format&, const Format&) override { return Status::Ok; }

    Status run(DevFrame& in, DevFrame& out) override {
        const float maxv = static_cast<float>(in_.maxValue());
        const float weight = static_cast<float>(prm_.strength) / 100.0f;
        return perPlane(in, out, "vpp_smooth",
            [&](cl_kernel k, int p, int spitch, int dpitch) {
                const int w = in_.planeWidth(p);
                const int h = in_.planeHeight(p);
                return setArg(state_, k, 0, toMem(out.plane[p]))
                    && setArg(state_, k, 1, toMem(in.plane[p]))
                    && setArg(state_, k, 2, w)
                    && setArg(state_, k, 3, h)
                    && setArg(state_, k, 4, spitch)
                    && setArg(state_, k, 5, dpitch)
                    && setArg(state_, k, 6, weight)
                    && setArg(state_, k, 7, maxv);
            });
    }

private:
    SmoothParam prm_;
};

// ------------------------------------------------------------------- tweak
class ClTweak : public ClFilterBase {
public:
    ClTweak(ClState* state, const Format& in, const Format& out, const TweakParam& prm)
        : ClFilterBase(state, in, out), prm_(prm) {}

    const char* name() const override { return "tweak"; }
    Status init(const Format&, const Format&) override { return Status::Ok; }

    Status run(DevFrame& in, DevFrame& out) override {
        const float maxv = static_cast<float>(in_.maxValue());
        const float scale = maxv / 255.0f;
        const float mid = maxv * 0.5f;
        const float bright = static_cast<float>(prm_.bright) * scale;
        const float cont = static_cast<float>(prm_.cont);
        const float sat = static_cast<float>(prm_.sat);
        const float invGamma = static_cast<float>(1.0 / prm_.gamma);

        cl_kernel ky = kernel("vpp_tweak_luma_px");
        cl_kernel ku = kernel("vpp_tweak_chroma_px");
        if (!ky) return Status::NotFound;
        if (in_.planes > 1 && !ku) return Status::NotFound;
        const int bpp = in_.pixelBytes();

        for (int p = 0; p < in_.planes; ++p) {
            const int w = in_.planeWidth(p);
            const int h = in_.planeHeight(p);
            const int spitch = in.pitch[p] / bpp;
            const int dpitch = out.pitch[p] / bpp;
            if (p == 0) {
                const bool ok = setArg(state_, ky, 0, toMem(out.plane[p]))
                    && setArg(state_, ky, 1, toMem(in.plane[p]))
                    && setArg(state_, ky, 2, w)
                    && setArg(state_, ky, 3, h)
                    && setArg(state_, ky, 4, spitch)
                    && setArg(state_, ky, 5, dpitch)
                    && setArg(state_, ky, 6, bright)
                    && setArg(state_, ky, 7, cont)
                    && setArg(state_, ky, 8, mid)
                    && setArg(state_, ky, 9, invGamma)
                    && setArg(state_, ky, 10, maxv);
                if (!ok) return Status::DeviceError;
                const Status st = state_->exec2D(ky, w, h);
                if (st != Status::Ok) return st;
            } else {
                const bool ok = setArg(state_, ku, 0, toMem(out.plane[p]))
                    && setArg(state_, ku, 1, toMem(in.plane[p]))
                    && setArg(state_, ku, 2, w)
                    && setArg(state_, ku, 3, h)
                    && setArg(state_, ku, 4, spitch)
                    && setArg(state_, ku, 5, dpitch)
                    && setArg(state_, ku, 6, mid)
                    && setArg(state_, ku, 7, sat)
                    && setArg(state_, ku, 8, maxv);
                if (!ok) return Status::DeviceError;
                const Status st = state_->exec2D(ku, w, h);
                if (st != Status::Ok) return st;
            }
        }
        return Status::Ok;
    }

private:
    TweakParam prm_;
};

// ----------------------------------------------------------------- unsharp
class ClUnsharp : public ClFilterBase {
public:
    ClUnsharp(ClState* state, const Format& in, const Format& out, const UnsharpParam& prm)
        : ClFilterBase(state, in, out), prm_(prm) {}

    const char* name() const override { return "unsharp"; }
    Status init(const Format&, const Format&) override { return Status::Ok; }

    Status run(DevFrame& in, DevFrame& out) override {
        const float maxv = static_cast<float>(in_.maxValue());
        const float threshold = static_cast<float>(prm_.threshold) * (maxv / 255.0f);
        const float strength = static_cast<float>(prm_.strength);
        return perPlane(in, out, "vpp_unsharp",
            [&](cl_kernel k, int p, int spitch, int dpitch) {
                const int w = in_.planeWidth(p);
                const int h = in_.planeHeight(p);
                return setArg(state_, k, 0, toMem(out.plane[p]))
                    && setArg(state_, k, 1, toMem(in.plane[p]))
                    && setArg(state_, k, 2, w)
                    && setArg(state_, k, 3, h)
                    && setArg(state_, k, 4, spitch)
                    && setArg(state_, k, 5, dpitch)
                    && setArg(state_, k, 6, prm_.radius)
                    && setArg(state_, k, 7, strength)
                    && setArg(state_, k, 8, threshold)
                    && setArg(state_, k, 9, maxv);
            });
    }

private:
    UnsharpParam prm_;
};

// --------------------------------------------------------------- edgelevel
class ClEdgelevel : public ClFilterBase {
public:
    ClEdgelevel(ClState* state, const Format& in, const Format& out, const EdgelevelParam& prm)
        : ClFilterBase(state, in, out), prm_(prm) {}

    const char* name() const override { return "edgelevel"; }
    Status init(const Format&, const Format&) override { return Status::Ok; }

    Status run(DevFrame& in, DevFrame& out) override {
        const float maxv = static_cast<float>(in_.maxValue());
        const float threshold = static_cast<float>(prm_.threshold) * (maxv / 255.0f);
        const float strength = static_cast<float>(prm_.strength) / 100.0f;
        return perPlane(in, out, "vpp_edgelevel",
            [&](cl_kernel k, int p, int spitch, int dpitch) {
                const int w = in_.planeWidth(p);
                const int h = in_.planeHeight(p);
                return setArg(state_, k, 0, toMem(out.plane[p]))
                    && setArg(state_, k, 1, toMem(in.plane[p]))
                    && setArg(state_, k, 2, w)
                    && setArg(state_, k, 3, h)
                    && setArg(state_, k, 4, spitch)
                    && setArg(state_, k, 5, dpitch)
                    && setArg(state_, k, 6, strength)
                    && setArg(state_, k, 7, threshold)
                    && setArg(state_, k, 8, maxv);
            });
    }

private:
    EdgelevelParam prm_;
};

// --------------------------------------------------------------- hqdn3d
class ClHqdn3d : public ClFilterBase {
public:
    ClHqdn3d(ClState* state, Backend* backend, const Format& in, const Format& out,
             const Hqdn3dParam& prm)
        : ClFilterBase(state, in, out), backend_(backend), prm_(prm) {}

    const char* name() const override { return "hqdn3d"; }

    Status init(const Format& in, const Format&) override {
        std::string err;
        prev_ = backend_->allocDev(in, err);
        havePrev_ = false;
        return prev_ ? Status::Ok : Status::OutOfMemory;
    }

    Status run(DevFrame& in, DevFrame& out) override {
        // AviSynth can ask for the same frame twice; return the stored result
        // so the output does not depend on the request order.
        if (havePrev_ && in.index == prevIndex_) return copyPlanesFrom(*prev_, out, 0);
        cl_kernel k = kernel("vpp_hqdn3d");
        if (!k) return Status::NotFound;
        const float maxv = static_cast<float>(in_.maxValue());
        const int bpp = in_.pixelBytes();
        const float spatialK = vpp_hqdn3d_spatial_k(static_cast<float>(prm_.spatial));
        const float thre = static_cast<float>(prm_.temporal) * (maxv / 255.0f);
        const bool useT = havePrev_ && in.index == prevIndex_ + 1;
        const int w = in_.planeWidth(0);
        const int h = in_.planeHeight(0);
        const bool ok = setArg(state_, k, 0, toMem(out.plane[0]))
            && setArg(state_, k, 1, toMem(in.plane[0]))
            && setArg(state_, k, 2, toMem(prev_->plane[0]))
            && setArg(state_, k, 3, w)
            && setArg(state_, k, 4, h)
            && setArg(state_, k, 5, in.pitch[0] / bpp)
            && setArg(state_, k, 6, out.pitch[0] / bpp)
            && setArg(state_, k, 7, prev_->pitch[0] / bpp)
            && setArg(state_, k, 8, spatialK)
            && setArg(state_, k, 9, thre)
            && setArg(state_, k, 10, useT ? 1 : 0)
            && setArg(state_, k, 11, maxv);
        if (!ok) return Status::DeviceError;
        Status st = state_->exec2D(k, w, h);
        if (st != Status::Ok) return st;
        st = copyPlanesFrom(in, out, 1);
        if (st != Status::Ok) return st;
        st = copyPlanesFrom(out, *prev_, 0);
        if (st != Status::Ok) return st;
        prevIndex_ = in.index;
        havePrev_ = true;
        return Status::Ok;
    }

private:
    Backend* backend_;
    Hqdn3dParam prm_;
    std::unique_ptr<DevFrame> prev_;
    int prevIndex_ = 0;
    bool havePrev_ = false;
};
// ---------------------------------------------------------------- curves
class ClCurves : public ClFilterBase {
public:
    ClCurves(ClState* state, const Format& in, const Format& out, const CurvesParam& prm)
        : ClFilterBase(state, in, out), prm_(prm) {}

    const char* name() const override { return "curves"; }
    Status init(const Format&, const Format&) override { return Status::Ok; }

    Status run(DevFrame& in, DevFrame& out) override {
        const float maxv = static_cast<float>(in_.maxValue());
        return lumaOnly(in, out, "vpp_curves", [&](cl_kernel k) {
            return setArg(state_, k, 6, prm_.preset)
                && setArg(state_, k, 7, static_cast<float>(prm_.all))
                && setArg(state_, k, 8, maxv);
        });
    }

private:
    CurvesParam prm_;
};

// --------------------------------------------------------------- sbmorph
class ClSbmorph : public ClFilterBase {
public:
    ClSbmorph(ClState* state, const Format& in, const Format& out, const SbmorphParam& prm)
        : ClFilterBase(state, in, out), prm_(prm) {}

    const char* name() const override { return "sbmorph"; }
    Status init(const Format&, const Format&) override { return Status::Ok; }

    Status run(DevFrame& in, DevFrame& out) override {
        const float maxv = static_cast<float>(in_.maxValue());
        const float thre = static_cast<float>(prm_.thresh) * (maxv / 255.0f);
        return lumaOnly(in, out, "vpp_sbmorph", [&](cl_kernel k) {
            return setArg(state_, k, 6, prm_.radius)
                && setArg(state_, k, 7, thre)
                && setArg(state_, k, 8, maxv);
        });
    }

private:
    SbmorphParam prm_;
};

// ---------------------------------------------------------------- delogo
class ClDelogo : public ClFilterBase {
public:
    ClDelogo(ClState* state, const Format& in, const Format& out, const DelogoParam& prm)
        : ClFilterBase(state, in, out), prm_(prm) {}

    const char* name() const override { return "delogo"; }
    Status init(const Format&, const Format&) override { return Status::Ok; }

    Status run(DevFrame& in, DevFrame& out) override {
        const float maxv = static_cast<float>(in_.maxValue());
        return lumaOnly(in, out, "vpp_delogo", [&](cl_kernel k) {
            return setArg(state_, k, 6, prm_.x)
                && setArg(state_, k, 7, prm_.y)
                && setArg(state_, k, 8, prm_.w)
                && setArg(state_, k, 9, prm_.h)
                && setArg(state_, k, 10, maxv);
        });
    }

private:
    DelogoParam prm_;
};
// ------------------------------------------------------------ colorspace
class ClColorspace : public ClFilterBase {
public:
    ClColorspace(ClState* state, const Format& in, const Format& out, const ColorSpaceParam& prm)
        : ClFilterBase(state, in, out), coeff_() {
        computeColorSpace(static_cast<double>(in.maxValue()), prm, coeff_);
    }

    const char* name() const override { return "colorspace"; }
    Status init(const Format&, const Format&) override { return Status::Ok; }

    Status run(DevFrame& in, DevFrame& out) override {
        const float maxv = static_cast<float>(in_.maxValue());
        const float neutral = maxv * (128.0f / 255.0f);
        const int bpp = in_.pixelBytes();
        const bool hasC = !in_.monochrome();
        const int spitchC = hasC ? in.pitch[1] / bpp : in.pitch[0] / bpp;

        cl_kernel k = kernel("vpp_cs_luma");
        if (!k) return Status::NotFound;
        const bool ok = setArg(state_, k, 0, toMem(out.plane[0]))
            && setArg(state_, k, 1, toMem(in.plane[0]))
            && setArg(state_, k, 2, toMem(hasC ? in.plane[1] : in.plane[0]))
            && setArg(state_, k, 3, toMem(hasC ? in.plane[2] : in.plane[0]))
            && setArg(state_, k, 4, in_.planeWidth(0))
            && setArg(state_, k, 5, in_.planeHeight(0))
            && setArg(state_, k, 6, in.pitch[0] / bpp)
            && setArg(state_, k, 7, spitchC)
            && setArg(state_, k, 8, out.pitch[0] / bpp)
            && setArg(state_, k, 9, in_.subX)
            && setArg(state_, k, 10, in_.subY)
            && setArg(state_, k, 11, hasC ? 1 : 0)
            && setArg(state_, k, 12, static_cast<float>(coeff_.m[0]))
            && setArg(state_, k, 13, static_cast<float>(coeff_.m[1]))
            && setArg(state_, k, 14, static_cast<float>(coeff_.m[2]))
            && setArg(state_, k, 15, static_cast<float>(coeff_.off[0]))
            && setArg(state_, k, 16, neutral)
            && setArg(state_, k, 17, maxv);
        if (!ok) return Status::DeviceError;
        Status st = state_->exec2D(k, in_.planeWidth(0), in_.planeHeight(0));
        if (st != Status::Ok || !hasC) return st;

        cl_kernel kc = kernel("vpp_cs_chroma");
        if (!kc) return Status::NotFound;
        const bool okc = setArg(state_, kc, 0, toMem(out.plane[1]))
            && setArg(state_, kc, 1, toMem(out.plane[2]))
            && setArg(state_, kc, 2, toMem(in.plane[0]))
            && setArg(state_, kc, 3, toMem(in.plane[1]))
            && setArg(state_, kc, 4, toMem(in.plane[2]))
            && setArg(state_, kc, 5, in_.planeWidth(1))
            && setArg(state_, kc, 6, in_.planeHeight(1))
            && setArg(state_, kc, 7, in.pitch[0] / bpp)
            && setArg(state_, kc, 8, spitchC)
            && setArg(state_, kc, 9, out.pitch[1] / bpp)
            && setArg(state_, kc, 10, in_.subX)
            && setArg(state_, kc, 11, in_.subY)
            && setArg(state_, kc, 12, static_cast<float>(coeff_.m[3]))
            && setArg(state_, kc, 13, static_cast<float>(coeff_.m[4]))
            && setArg(state_, kc, 14, static_cast<float>(coeff_.m[5]))
            && setArg(state_, kc, 15, static_cast<float>(coeff_.off[1]))
            && setArg(state_, kc, 16, static_cast<float>(coeff_.m[6]))
            && setArg(state_, kc, 17, static_cast<float>(coeff_.m[7]))
            && setArg(state_, kc, 18, static_cast<float>(coeff_.m[8]))
            && setArg(state_, kc, 19, static_cast<float>(coeff_.off[2]))
            && setArg(state_, kc, 20, maxv);
        if (!okc) return Status::DeviceError;
        return state_->exec2D(kc, in_.planeWidth(1), in_.planeHeight(1));
    }

private:
    ColorSpaceCoeff coeff_;
};
// -------------------------------------------------------------------- knn
class ClKnn : public ClFilterBase {
public:
    ClKnn(ClState* state, const Format& in, const Format& out, const KnnParam& prm)
        : ClFilterBase(state, in, out), prm_(prm) {}

    const char* name() const override { return "knn"; }
    Status init(const Format&, const Format&) override { return Status::Ok; }

    Status run(DevFrame& in, DevFrame& out) override {
        const float maxv = static_cast<float>(in_.maxValue());
        const int k = vpp_knn_count(static_cast<float>(prm_.strength),
                                    vpp_window_count(prm_.radius));
        const int maxd = vpp_knn_maxdiff(static_cast<float>(prm_.thre), maxv);
        const float lerp = static_cast<float>(prm_.lerp);
        return lumaOnly(in, out, "vpp_knn", [&](cl_kernel kern) {
            return setArg(state_, kern, 6, prm_.radius)
                && setArg(state_, kern, 7, k)
                && setArg(state_, kern, 8, maxd)
                && setArg(state_, kern, 9, lerp)
                && setArg(state_, kern, 10, prm_.dither)
                && setArg(state_, kern, 11, maxv);
        });
    }

private:
    KnnParam prm_;
};

// ---------------------------------------------------------------- nlmeans
class ClNlmeans : public ClFilterBase {
public:
    ClNlmeans(ClState* state, const Format& in, const Format& out, const NlmeansParam& prm)
        : ClFilterBase(state, in, out), prm_(prm) {}

    const char* name() const override { return "nlmeans"; }
    Status init(const Format&, const Format&) override { return Status::Ok; }

    Status run(DevFrame& in, DevFrame& out) override {
        const float maxv = static_cast<float>(in_.maxValue());
        const float sigma = static_cast<float>(prm_.strength);
        const float threNorm = prm_.thre > 0.0 ? static_cast<float>(prm_.thre / 255.0) : 0.0f;
        const float lerp = static_cast<float>(prm_.lerp);
        return lumaOnly(in, out, "vpp_nlmeans", [&](cl_kernel kern) {
            return setArg(state_, kern, 6, prm_.radius)
                && setArg(state_, kern, 7, sigma)
                && setArg(state_, kern, 8, threNorm)
                && setArg(state_, kern, 9, lerp)
                && setArg(state_, kern, 10, prm_.dither)
                && setArg(state_, kern, 11, maxv);
        });
    }

private:
    NlmeansParam prm_;
};
// ------------------------------------------------------------------ rotate
class ClRotate : public ClFilterBase {
public:
    ClRotate(ClState* state, const Format& in, const Format& out, const RotateParam& prm)
        : ClFilterBase(state, in, out), prm_(prm) {}

    const char* name() const override { return "rotate"; }
    Status init(const Format&, const Format&) override { return Status::Ok; }

    Status run(DevFrame& in, DevFrame& out) override {
        // The destination can be larger than the source (90/270 swap the
        // axes), so the grid is sized from the destination plane.
        cl_kernel k = kernel("vpp_rotate");
        if (!k) return Status::NotFound;
        const int bpp = in_.pixelBytes();
        for (int p = 0; p < in_.planes; ++p) {
            const int dw = out_.planeWidth(p);
            const int dh = out_.planeHeight(p);
            const bool ok = setArg(state_, k, 0, toMem(out.plane[p]))
                && setArg(state_, k, 1, toMem(in.plane[p]))
                && setArg(state_, k, 2, dw)
                && setArg(state_, k, 3, dh)
                && setArg(state_, k, 4, in_.planeWidth(p))
                && setArg(state_, k, 5, in_.planeHeight(p))
                && setArg(state_, k, 6, in.pitch[p] / bpp)
                && setArg(state_, k, 7, out.pitch[p] / bpp)
                && setArg(state_, k, 8, prm_.angle);
            if (!ok) return Status::DeviceError;
            const Status st = state_->exec2D(k, dw, dh);
            if (st != Status::Ok) return st;
        }
        return Status::Ok;
    }

private:
    RotateParam prm_;
};

// ------------------------------------------------------------------- level
class ClLevel : public ClFilterBase {
public:
    ClLevel(ClState* state, const Format& in, const Format& out, const LevelParam& prm)
        : ClFilterBase(state, in, out), prm_(prm) {}

    const char* name() const override { return "level"; }
    Status init(const Format&, const Format&) override { return Status::Ok; }

    Status run(DevFrame& in, DevFrame& out) override {
        const float maxv = static_cast<float>(in_.maxValue());
        const float black = static_cast<float>(prm_.black) * maxv;
        const float white = static_cast<float>(prm_.white) * maxv;
        const float invGamma = static_cast<float>(1.0 / prm_.gamma);
        const float level = static_cast<float>(prm_.level);
        cl_kernel k = kernel("vpp_level");
        if (!k) return Status::NotFound;
        const int bpp = in_.pixelBytes();
        const int w = in_.planeWidth(0);
        const int h = in_.planeHeight(0);
        const bool ok = setArg(state_, k, 0, toMem(out.plane[0]))
            && setArg(state_, k, 1, toMem(in.plane[0]))
            && setArg(state_, k, 2, w)
            && setArg(state_, k, 3, h)
            && setArg(state_, k, 4, in.pitch[0] / bpp)
            && setArg(state_, k, 5, out.pitch[0] / bpp)
            && setArg(state_, k, 6, black)
            && setArg(state_, k, 7, white)
            && setArg(state_, k, 8, invGamma)
            && setArg(state_, k, 9, level)
            && setArg(state_, k, 10, maxv);
        if (!ok) return Status::DeviceError;
        const Status st = state_->exec2D(k, w, h);
        if (st != Status::Ok) return st;
        return copyPlanesFrom(in, out, 1);
    }

private:
    LevelParam prm_;
};

// ---------------------------------------------------------------- contrast
class ClContrast : public ClFilterBase {
public:
    ClContrast(ClState* state, const Format& in, const Format& out, const ContrastParam& prm)
        : ClFilterBase(state, in, out), prm_(prm) {}

    const char* name() const override { return "contrast"; }
    Status init(const Format&, const Format&) override { return Status::Ok; }

    Status run(DevFrame& in, DevFrame& out) override {
        cl_kernel k = kernel("vpp_contrast");
        if (!k) return Status::NotFound;
        const float maxv = static_cast<float>(in_.maxValue());
        const int bpp = in_.pixelBytes();
        const int w = in_.planeWidth(0);
        const int h = in_.planeHeight(0);
        const bool ok = setArg(state_, k, 0, toMem(out.plane[0]))
            && setArg(state_, k, 1, toMem(in.plane[0]))
            && setArg(state_, k, 2, w)
            && setArg(state_, k, 3, h)
            && setArg(state_, k, 4, in.pitch[0] / bpp)
            && setArg(state_, k, 5, out.pitch[0] / bpp)
            && setArg(state_, k, 6, static_cast<float>(prm_.contrast))
            && setArg(state_, k, 7, prm_.adaptive)
            && setArg(state_, k, 8, maxv * 0.5f)
            && setArg(state_, k, 9, maxv);
        if (!ok) return Status::DeviceError;
        const Status st = state_->exec2D(k, w, h);
        if (st != Status::Ok) return st;
        return copyPlanesFrom(in, out, 1);
    }

private:
    ContrastParam prm_;
};

// ------------------------------------------------------------------ shadow
class ClShadow : public ClFilterBase {
public:
    ClShadow(ClState* state, const Format& in, const Format& out, const ShadowParam& prm)
        : ClFilterBase(state, in, out), prm_(prm) {}

    const char* name() const override { return "shadow"; }
    Status init(const Format&, const Format&) override { return Status::Ok; }

    Status run(DevFrame& in, DevFrame& out) override {
        cl_kernel k = kernel("vpp_shadow");
        if (!k) return Status::NotFound;
        const float maxv = static_cast<float>(in_.maxValue());
        const float gain = static_cast<float>(prm_.depth) / 200.0f;
        const float threshold = static_cast<float>(prm_.threshold) * (maxv / 255.0f);
        const int bpp = in_.pixelBytes();
        const int w = in_.planeWidth(0);
        const int h = in_.planeHeight(0);
        const bool ok = setArg(state_, k, 0, toMem(out.plane[0]))
            && setArg(state_, k, 1, toMem(in.plane[0]))
            && setArg(state_, k, 2, w)
            && setArg(state_, k, 3, h)
            && setArg(state_, k, 4, in.pitch[0] / bpp)
            && setArg(state_, k, 5, out.pitch[0] / bpp)
            && setArg(state_, k, 6, gain)
            && setArg(state_, k, 7, threshold)
            && setArg(state_, k, 8, maxv);
        if (!ok) return Status::DeviceError;
        const Status st = state_->exec2D(k, w, h);
        if (st != Status::Ok) return st;
        return copyPlanesFrom(in, out, 1);
    }

private:
    ShadowParam prm_;
};

// ----------------------------------------------------------------- backend
class ClBackend : public Backend {
public:
    explicit ClBackend(ClState* state) : state_(state) {}

    const char* api() const override { return "OpenCL"; }
    std::string deviceDescription() const override { return state_->name; }

    std::unique_ptr<IFilter> create(const FilterSpec& spec, const Format& in,
                                    Format& out, std::string& err) override {
        out = in;
        if (spec.name == "resize") {
            ResizeParam prm;
            if (!parseResize(spec, in, prm, err)) return nullptr;
            out.width = prm.width;
            out.height = prm.height;
            if (out.planes > 1 && ((out.width >> out.subX) << out.subX) != out.width) {
                err = "--vpp-resize: width must be a multiple of the chroma subsampling";
                return nullptr;
            }
            if (out.planes > 1 && ((out.height >> out.subY) << out.subY) != out.height) {
                err = "--vpp-resize: height must be a multiple of the chroma subsampling";
                return nullptr;
            }
            return std::make_unique<ClResize>(state_, in, out, prm);
        }
        if (spec.name == "deband") {
            DebandParam prm;
            if (!parseDeband(spec, prm, err)) return nullptr;
            return std::make_unique<ClDeband>(state_, in, out, prm);
        }
        if (spec.name == "smooth") {
            SmoothParam prm;
            if (!parseSmooth(spec, prm, err)) return nullptr;
            return std::make_unique<ClSmooth>(state_, in, out, prm);
        }
        if (spec.name == "tweak") {
            TweakParam prm;
            if (!parseTweak(spec, prm, err)) return nullptr;
            return std::make_unique<ClTweak>(state_, in, out, prm);
        }
        if (spec.name == "unsharp") {
            UnsharpParam prm;
            if (!parseUnsharp(spec, prm, err)) return nullptr;
            return std::make_unique<ClUnsharp>(state_, in, out, prm);
        }
        if (spec.name == "edgelevel") {
            EdgelevelParam prm;
            if (!parseEdgelevel(spec, prm, err)) return nullptr;
            return std::make_unique<ClEdgelevel>(state_, in, out, prm);
        }
        if (spec.name == "rotate") {
            RotateParam prm;
            if (!parseRotate(spec, prm, err)) return nullptr;
            if (prm.angle == 90 || prm.angle == 270) {
                if (out.planes > 1 && in.subX != in.subY) {
                    err = "--vpp-rotate: 90/270 needs 4:2:0 or 4:4:4 input";
                    return nullptr;
                }
                out.width = in.height;
                out.height = in.width;
                if (out.planes > 1
                    && (((out.width >> out.subX) << out.subX) != out.width
                        || ((out.height >> out.subY) << out.subY) != out.height)) {
                    err = "--vpp-rotate: rotated size must be a multiple of the chroma subsampling";
                    return nullptr;
                }
            }
            return std::make_unique<ClRotate>(state_, in, out, prm);
        }
        if (spec.name == "hqdn3d") {
            Hqdn3dParam prm;
            if (!parseHqdn3d(spec, prm, err)) return nullptr;
            return std::make_unique<ClHqdn3d>(state_, this, in, out, prm);
        }
        if (spec.name == "curves") {
            CurvesParam prm;
            if (!parseCurves(spec, prm, err)) return nullptr;
            return std::make_unique<ClCurves>(state_, in, out, prm);
        }
        if (spec.name == "sbmorph") {
            SbmorphParam prm;
            if (!parseSbmorph(spec, prm, err)) return nullptr;
            return std::make_unique<ClSbmorph>(state_, in, out, prm);
        }
        if (spec.name == "delogo") {
            DelogoParam prm;
            if (!parseDelogo(spec, prm, err)) return nullptr;
            if (prm.x + prm.w > in.width || prm.y + prm.h > in.height) {
                err = "--vpp-delogo: rectangle outside the frame";
                return nullptr;
            }
            return std::make_unique<ClDelogo>(state_, in, out, prm);
        }
        if (spec.name == "colorspace") {
            ColorSpaceParam prm;
            if (!parseColorspace(spec, prm, err)) return nullptr;
            return std::make_unique<ClColorspace>(state_, in, out, prm);
        }
        if (spec.name == "knn") {
            KnnParam prm;
            if (!parseKnn(spec, prm, err)) return nullptr;
            return std::make_unique<ClKnn>(state_, in, out, prm);
        }
        if (spec.name == "nlmeans") {
            NlmeansParam prm;
            if (!parseNlmeans(spec, prm, err)) return nullptr;
            return std::make_unique<ClNlmeans>(state_, in, out, prm);
        }
        if (spec.name == "level") {
            LevelParam prm;
            if (!parseLevel(spec, prm, err)) return nullptr;
            return std::make_unique<ClLevel>(state_, in, out, prm);
        }
        if (spec.name == "contrast") {
            ContrastParam prm;
            if (!parseContrast(spec, prm, err)) return nullptr;
            return std::make_unique<ClContrast>(state_, in, out, prm);
        }
        if (spec.name == "shadow") {
            ShadowParam prm;
            if (!parseShadow(spec, prm, err)) return nullptr;
            return std::make_unique<ClShadow>(state_, in, out, prm);
        }
        err = "unknown filter '" + spec.name + "'";
        return nullptr;
    }

    std::unique_ptr<DevFrame> allocDev(const Format& fmt, std::string& err) override {
        auto dev = std::make_unique<ClDevFrame>();
        dev->state = state_;
        dev->fmt = fmt;
        dev->planes = fmt.planes;
        for (int p = 0; p < fmt.planes; ++p) {
            const int pitch = alignUp(fmt.rowBytes(p), kPitchAlign);
            const size_t size = static_cast<size_t>(pitch) * static_cast<size_t>(fmt.planeHeight(p));
            cl_int e = CL_SUCCESS;
            cl_mem m = state_->api.CreateBuffer(state_->context, CL_MEM_READ_WRITE, size, nullptr, &e);
            if (e != CL_SUCCESS || !m) {
                err = std::string("clCreateBuffer failed: ") + cl::errorString(e);
                return nullptr;
            }
            dev->mem[p] = m;
            dev->plane[p] = reinterpret_cast<void*>(m);
            dev->pitch[p] = pitch;
        }
        return dev;
    }

    Status upload(const Frame& host, DevFrame& dev) override {
        ClDevFrame& d = static_cast<ClDevFrame&>(dev);
        for (int p = 0; p < host.planes; ++p) {
            const int rowBytes = host.fmt.rowBytes(p);
            const int height = host.fmt.planeHeight(p);
            const size_t size = static_cast<size_t>(d.pitch[p]) * static_cast<size_t>(height);
            state_->staging.resize(size);
            copyPlane(state_->staging.data(), d.pitch[p], host.plane[p].ptr,
                      host.plane[p].pitch, rowBytes, height);
            const cl_int e = state_->api.EnqueueWriteBuffer(state_->queue, d.mem[p], CL_TRUE, 0,
                                                           size, state_->staging.data(),
                                                           0, nullptr, nullptr);
            if (e != CL_SUCCESS) return Status::DeviceError;
        }
        return Status::Ok;
    }

    Status download(const DevFrame& dev, Frame& host) override {
        const ClDevFrame& d = static_cast<const ClDevFrame&>(dev);
        for (int p = 0; p < host.planes; ++p) {
            const int rowBytes = host.fmt.rowBytes(p);
            const int height = host.fmt.planeHeight(p);
            const size_t size = static_cast<size_t>(d.pitch[p]) * static_cast<size_t>(height);
            state_->staging.resize(size);
            const cl_int e = state_->api.EnqueueReadBuffer(state_->queue, d.mem[p], CL_TRUE, 0,
                                                          size, state_->staging.data(),
                                                          0, nullptr, nullptr);
            if (e != CL_SUCCESS) return Status::DeviceError;
            copyPlane(host.plane[p].ptr, host.plane[p].pitch, state_->staging.data(), d.pitch[p],
                      rowBytes, height);
        }
        return Status::Ok;
    }

    Status finish() override {
        return state_->api.Finish(state_->queue) == CL_SUCCESS ? Status::Ok : Status::DeviceError;
    }

private:
    ClState* state_;
};

std::string deviceString(cl::Api& api, cl_device_id device) {
    char name[256] = { 0 };
    char vendor[256] = { 0 };
    api.GetDeviceInfo(device, CL_DEVICE_NAME, sizeof(name), name, nullptr);
    api.GetDeviceInfo(device, CL_DEVICE_VENDOR, sizeof(vendor), vendor, nullptr);
    cl_ulong mem = 0;
    api.GetDeviceInfo(device, CL_DEVICE_GLOBAL_MEM_SIZE, sizeof(mem), &mem, nullptr);
    char buf[512];
    snprintf(buf, sizeof(buf), "%s (%s, %.0f MiB)", name, vendor,
             static_cast<double>(mem) / (1024.0 * 1024.0));
    return std::string(buf);
}

struct DeviceEntry {
    cl_platform_id platform;
    cl_device_id device;
};

bool buildVariant(ClState& st, int variant, std::string& err) {
    const char* source = kVppClSource;
    const size_t len = std::strlen(source);
    cl_int e = CL_SUCCESS;
    cl_program prog = st.api.CreateProgramWithSource(st.context, 1, &source, &len, &e);
    if (e != CL_SUCCESS || !prog) {
        err = std::string("clCreateProgramWithSource failed: ") + cl::errorString(e);
        return false;
    }
    const char* options = variant ? "-DT=ushort" : "-DT=uchar";
    e = st.api.BuildProgram(prog, 1, &st.device, options, nullptr, nullptr);
    if (e != CL_SUCCESS) {
        size_t logSize = 0;
        st.api.GetProgramBuildInfo(prog, st.device, CL_PROGRAM_BUILD_LOG, 0, nullptr, &logSize);
        std::string log(logSize, 0);
        if (logSize > 0) {
            st.api.GetProgramBuildInfo(prog, st.device, CL_PROGRAM_BUILD_LOG, logSize, &log[0], nullptr);
        }
        err = std::string("OpenCL kernel build failed (") + cl::errorString(e) + "): " + log;
        st.api.ReleaseProgram(prog);
        return false;
    }
    st.program[variant] = prog;

    static const char* names[] = {
        "vpp_resize_axis", "vpp_deband", "vpp_smooth", "vpp_tweak_luma_px",
        "vpp_tweak_chroma_px", "vpp_unsharp", "vpp_edgelevel", "vpp_copy",
        "vpp_level", "vpp_contrast", "vpp_shadow", "vpp_rotate", "vpp_knn",
        "vpp_nlmeans", "vpp_cs_luma", "vpp_cs_chroma", "vpp_curves", "vpp_sbmorph", "vpp_delogo", "vpp_hqdn3d"
    };
    for (const char* n : names) {
        const cl_kernel k = st.api.CreateKernel(prog, n, &e);
        if (e != CL_SUCCESS || !k) {
            err = std::string("clCreateKernel(") + n + ") failed: " + cl::errorString(e);
            return false;
        }
        st.kernels[variant][n] = k;
    }
    return true;
}

} // namespace

std::string listOpenCLDevices() {
    cl::Api api;
    std::string err;
    if (!cl::load(api, err)) return err;
    cl_uint numPlatforms = 0;
    if (api.GetPlatformIDs(0, nullptr, &numPlatforms) != CL_SUCCESS || numPlatforms == 0) {
        return "no OpenCL platform found";
    }
    std::vector<cl_platform_id> platforms(numPlatforms);
    api.GetPlatformIDs(numPlatforms, platforms.data(), nullptr);
    std::string out;
    for (cl_uint i = 0; i < numPlatforms; ++i) {
        char pname[256] = { 0 };
        api.GetPlatformInfo(platforms[i], CL_PLATFORM_NAME, sizeof(pname), pname, nullptr);
        out += std::string("[") + pname + "]";
        out += "\n";
        cl_uint numDevices = 0;
        if (api.GetDeviceIDs(platforms[i], CL_DEVICE_TYPE_ALL, 0, nullptr, &numDevices) != CL_SUCCESS) continue;
        std::vector<cl_device_id> devices(numDevices);
        if (api.GetDeviceIDs(platforms[i], CL_DEVICE_TYPE_ALL, numDevices, devices.data(), nullptr) != CL_SUCCESS) continue;
        for (cl_uint d = 0; d < numDevices; ++d) {
            out += "  " + deviceString(api, devices[d]);
            out += "\n";
        }
    }
    return out;
}

std::unique_ptr<Backend> createOpenCLBackend(int deviceIndex, std::string& err) {
    auto state = std::make_unique<ClState>();
    if (!cl::load(state->api, err)) return nullptr;

    cl_uint numPlatforms = 0;
    if (state->api.GetPlatformIDs(0, nullptr, &numPlatforms) != CL_SUCCESS || numPlatforms == 0) {
        err = "no OpenCL platform found";
        return nullptr;
    }
    std::vector<cl_platform_id> platforms(numPlatforms);
    if (state->api.GetPlatformIDs(numPlatforms, platforms.data(), nullptr) != CL_SUCCESS) {
        err = "clGetPlatformIDs failed";
        return nullptr;
    }

    std::vector<DeviceEntry> gpus;
    std::vector<DeviceEntry> cpus;
    for (cl_uint i = 0; i < numPlatforms; ++i) {
        cl_uint numDevices = 0;
        if (state->api.GetDeviceIDs(platforms[i], CL_DEVICE_TYPE_GPU, 0, nullptr, &numDevices) == CL_SUCCESS && numDevices > 0) {
            std::vector<cl_device_id> devices(numDevices);
            if (state->api.GetDeviceIDs(platforms[i], CL_DEVICE_TYPE_GPU, numDevices, devices.data(), nullptr) == CL_SUCCESS) {
                for (auto d : devices) gpus.push_back({ platforms[i], d });
            }
        }
        if (state->api.GetDeviceIDs(platforms[i], CL_DEVICE_TYPE_CPU, 0, nullptr, &numDevices) == CL_SUCCESS && numDevices > 0) {
            std::vector<cl_device_id> devices(numDevices);
            if (state->api.GetDeviceIDs(platforms[i], CL_DEVICE_TYPE_CPU, numDevices, devices.data(), nullptr) == CL_SUCCESS) {
                for (auto d : devices) cpus.push_back({ platforms[i], d });
            }
        }
    }
    const std::vector<DeviceEntry>& list = gpus.empty() ? cpus : gpus;
    if (list.empty()) {
        err = "no OpenCL device found";
        return nullptr;
    }
    if (deviceIndex < 0) deviceIndex = 0;
    if (deviceIndex >= static_cast<int>(list.size())) {
        err = "OpenCL device index " + std::to_string(deviceIndex) + " out of range ("
            + std::to_string(list.size()) + " device(s) available)";
        return nullptr;
    }
    state->platform = list[deviceIndex].platform;
    state->device = list[deviceIndex].device;
    state->name = deviceString(state->api, state->device);

    cl_int e = CL_SUCCESS;
    const cl_context_properties props[] = {
        CL_CONTEXT_PLATFORM,
        reinterpret_cast<cl_context_properties>(state->platform),
        0
    };
    state->context = state->api.CreateContext(props, 1, &state->device, nullptr, nullptr, &e);
    if (e != CL_SUCCESS || !state->context) {
        err = std::string("clCreateContext failed: ") + cl::errorString(e);
        return nullptr;
    }
    state->queue = state->api.CreateCommandQueue(state->context, state->device, 0, &e);
    if (e != CL_SUCCESS || !state->queue) {
        err = std::string("clCreateCommandQueue failed: ") + cl::errorString(e);
        return nullptr;
    }
    if (!buildVariant(*state, 0, err)) return nullptr;
    if (!buildVariant(*state, 1, err)) return nullptr;

    return std::make_unique<ClBackend>(state.release());
}

} // namespace vpp
