#include "cu_backend.h"

#include <cuda_runtime.h>

#include <vector>

#include "cu_kernels.h"
#include "vpp_math.h"

namespace vpp {
namespace {

constexpr int kPitchAlign = 256;

struct CuState {
    int device = 0;
    cudaStream_t stream = nullptr;
    std::string name;
};

struct CuDevFrame : DevFrame {
    std::vector<void*> owned;
    ~CuDevFrame() override {
        for (void* p : owned) {
            if (p) cudaFree(p);
        }
        owned.clear();
    }
};

bool checkCuda(cudaError_t e, std::string& err, const char* what) {
    if (e == cudaSuccess) return true;
    err = std::string(what) + " failed: " + cudaGetErrorString(e);
    return false;
}

class CuFilterBase : public IFilter {
public:
    CuFilterBase(CuState* state, const Format& in, const Format& out)
        : state_(state), in_(in), out_(out) {}

protected:
    void* stream() const { return reinterpret_cast<void*>(state_->stream); }
    bool wide() const { return in_.bitdepth > 8; }

    // Copies every plane from 'first' onwards unchanged; used by the filters
    // that only touch luma.
    Status copyPlanesFrom(DevFrame& in, DevFrame& out, int first) {
        const int bpp = in_.pixelBytes();
        for (int p = first; p < in.planes; ++p) {
            cu::launchCopy(out.plane[p], in.plane[p], in_.planeWidth(p), in_.planeHeight(p),
                           in.pitch[p] / bpp, out.pitch[p] / bpp, wide(), stream());
        }
        return Status::Ok;
    }

    CuState* state_;
    Format in_;
    Format out_;
};

// ------------------------------------------------------------------ resize
class CuResize : public CuFilterBase {
public:
    CuResize(CuState* state, const Format& in, const Format& out, const ResizeParam& prm)
        : CuFilterBase(state, in, out), prm_(prm) {}

    const char* name() const override { return "resize"; }

    Status init(const Format& in, const Format& out) override {
        in_ = in;
        out_ = out;
        for (int p = 0; p < out.planes; ++p) {
            const int pitch = alignUp(out.rowBytes(p), kPitchAlign);
            const size_t size = static_cast<size_t>(pitch) * static_cast<size_t>(in.planeHeight(p));
            void* ptr = nullptr;
            if (cudaMalloc(&ptr, size) != cudaSuccess) return Status::OutOfMemory;
            scratch_[p] = ptr;
            scratchPitch_[p] = pitch;
        }
        return Status::Ok;
    }

    ~CuResize() override {
        for (auto& p : scratch_) {
            if (p) cudaFree(p);
            p = nullptr;
        }
    }

    Status run(DevFrame& in, DevFrame& out) override {
        const int bpp = in_.pixelBytes();
        const float b = static_cast<float>(prm_.b);
        const float c = static_cast<float>(prm_.c);
        const int cubic = prm_.cubic ? 1 : 0;
        const float maxv = static_cast<float>(in_.maxValue());
        const bool w16 = wide();
        void* s = stream();

        for (int p = 0; p < in_.planes; ++p) {
            const int sw = in_.planeWidth(p);
            const int sh = in_.planeHeight(p);
            const int dw = out_.planeWidth(p);
            const int dh = out_.planeHeight(p);
            const int spitch = in.pitch[p] / bpp;
            const int tmpPitch = scratchPitch_[p] / bpp;
            const int dpitch = out.pitch[p] / bpp;

            cu::launchResizeAxis(scratch_[p], in.plane[p], sw, sh, spitch, dw, sh, tmpPitch,
                                 0, static_cast<float>(sw) / static_cast<float>(dw),
                                 cubic, b, c, maxv, w16, s);
            cu::launchResizeAxis(out.plane[p], scratch_[p], dw, sh, tmpPitch, dw, dh, dpitch,
                                 1, static_cast<float>(sh) / static_cast<float>(dh),
                                 cubic, b, c, maxv, w16, s);
        }
        return checkCuda(cudaGetLastError(), lastError_, "cuda kernel launch")
            ? Status::Ok : Status::DeviceError;
    }

private:
    ResizeParam prm_;
    void* scratch_[3] = { nullptr, nullptr, nullptr };
    int scratchPitch_[3] = { 0, 0, 0 };
    std::string lastError_;
};

// ------------------------------------------------------------------ deband
class CuDeband : public CuFilterBase {
public:
    CuDeband(CuState* state, const Format& in, const Format& out, const DebandParam& prm)
        : CuFilterBase(state, in, out), prm_(prm) {}

    const char* name() const override { return "deband"; }
    Status init(const Format&, const Format&) override { return Status::Ok; }

    Status run(DevFrame& in, DevFrame& out) override {
        const float maxv = static_cast<float>(in_.maxValue());
        const float scale = maxv / 255.0f;
        const int r = vpp_deband_radius(prm_.range);
        const float thre = static_cast<float>(prm_.thre) * scale;
        const float dither = static_cast<float>(prm_.dither) * scale;
        const unsigned int seed = static_cast<unsigned int>(prm_.seed);
        const int bpp = in_.pixelBytes();
        for (int p = 0; p < in_.planes; ++p) {
            cu::launchDeband(out.plane[p], in.plane[p], in_.planeWidth(p), in_.planeHeight(p),
                             in.pitch[p] / bpp, out.pitch[p] / bpp, r, thre, dither, seed,
                             maxv, wide(), stream());
        }
        return cudaGetLastError() == cudaSuccess ? Status::Ok : Status::DeviceError;
    }

private:
    DebandParam prm_;
};

// ------------------------------------------------------------------ smooth
class CuSmooth : public CuFilterBase {
public:
    CuSmooth(CuState* state, const Format& in, const Format& out, const SmoothParam& prm)
        : CuFilterBase(state, in, out), prm_(prm) {}

    const char* name() const override { return "smooth"; }
    Status init(const Format&, const Format&) override { return Status::Ok; }

    Status run(DevFrame& in, DevFrame& out) override {
        const float maxv = static_cast<float>(in_.maxValue());
        const float weight = static_cast<float>(prm_.strength) / 100.0f;
        const int bpp = in_.pixelBytes();
        for (int p = 0; p < in_.planes; ++p) {
            cu::launchSmooth(out.plane[p], in.plane[p], in_.planeWidth(p), in_.planeHeight(p),
                             in.pitch[p] / bpp, out.pitch[p] / bpp, weight, maxv,
                             wide(), stream());
        }
        return cudaGetLastError() == cudaSuccess ? Status::Ok : Status::DeviceError;
    }

private:
    SmoothParam prm_;
};

// ------------------------------------------------------------------- tweak
class CuTweak : public CuFilterBase {
public:
    CuTweak(CuState* state, const Format& in, const Format& out, const TweakParam& prm)
        : CuFilterBase(state, in, out), prm_(prm) {}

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
        const int bpp = in_.pixelBytes();
        for (int p = 0; p < in_.planes; ++p) {
            const int w = in_.planeWidth(p);
            const int h = in_.planeHeight(p);
            const int spitch = in.pitch[p] / bpp;
            const int dpitch = out.pitch[p] / bpp;
            if (p == 0) {
                cu::launchTweakLuma(out.plane[p], in.plane[p], w, h, spitch, dpitch,
                                    bright, cont, mid, invGamma, maxv, wide(), stream());
            } else {
                cu::launchTweakChroma(out.plane[p], in.plane[p], w, h, spitch, dpitch,
                                      mid, sat, maxv, wide(), stream());
            }
        }
        return cudaGetLastError() == cudaSuccess ? Status::Ok : Status::DeviceError;
    }

private:
    TweakParam prm_;
};

// ----------------------------------------------------------------- unsharp
class CuUnsharp : public CuFilterBase {
public:
    CuUnsharp(CuState* state, const Format& in, const Format& out, const UnsharpParam& prm)
        : CuFilterBase(state, in, out), prm_(prm) {}

    const char* name() const override { return "unsharp"; }
    Status init(const Format&, const Format&) override { return Status::Ok; }

    Status run(DevFrame& in, DevFrame& out) override {
        const float maxv = static_cast<float>(in_.maxValue());
        const float threshold = static_cast<float>(prm_.threshold) * (maxv / 255.0f);
        const float strength = static_cast<float>(prm_.strength);
        const int bpp = in_.pixelBytes();
        for (int p = 0; p < in_.planes; ++p) {
            cu::launchUnsharp(out.plane[p], in.plane[p], in_.planeWidth(p), in_.planeHeight(p),
                              in.pitch[p] / bpp, out.pitch[p] / bpp, prm_.radius, strength,
                              threshold, maxv, wide(), stream());
        }
        return cudaGetLastError() == cudaSuccess ? Status::Ok : Status::DeviceError;
    }

private:
    UnsharpParam prm_;
};

// --------------------------------------------------------------- edgelevel
class CuEdgelevel : public CuFilterBase {
public:
    CuEdgelevel(CuState* state, const Format& in, const Format& out, const EdgelevelParam& prm)
        : CuFilterBase(state, in, out), prm_(prm) {}

    const char* name() const override { return "edgelevel"; }
    Status init(const Format&, const Format&) override { return Status::Ok; }

    Status run(DevFrame& in, DevFrame& out) override {
        const float maxv = static_cast<float>(in_.maxValue());
        const float threshold = static_cast<float>(prm_.threshold) * (maxv / 255.0f);
        const float strength = static_cast<float>(prm_.strength) / 100.0f;
        const int bpp = in_.pixelBytes();
        for (int p = 0; p < in_.planes; ++p) {
            cu::launchEdgelevel(out.plane[p], in.plane[p], in_.planeWidth(p), in_.planeHeight(p),
                                in.pitch[p] / bpp, out.pitch[p] / bpp, strength, threshold,
                                maxv, wide(), stream());
        }
        return cudaGetLastError() == cudaSuccess ? Status::Ok : Status::DeviceError;
    }

private:
    EdgelevelParam prm_;
};

// --------------------------------------------------------------- hqdn3d
class CuHqdn3d : public CuFilterBase {
public:
    CuHqdn3d(CuState* state, Backend* backend, const Format& in, const Format& out,
             const Hqdn3dParam& prm)
        : CuFilterBase(state, in, out), backend_(backend), prm_(prm) {}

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
        const float maxv = static_cast<float>(in_.maxValue());
        const int bpp = in_.pixelBytes();
        const float spatialK = vpp_hqdn3d_spatial_k(static_cast<float>(prm_.spatial));
        const float thre = static_cast<float>(prm_.temporal) * (maxv / 255.0f);
        const bool useT = havePrev_ && in.index == prevIndex_ + 1;
        cu::launchHqdn3d(out.plane[0], in.plane[0], prev_->plane[0], in_.planeWidth(0),
                         in_.planeHeight(0), in.pitch[0] / bpp, out.pitch[0] / bpp,
                         prev_->pitch[0] / bpp, spatialK, thre, useT ? 1 : 0, maxv, wide(),
                         stream());
        if (cudaGetLastError() != cudaSuccess) return Status::DeviceError;
        Status st = copyPlanesFrom(in, out, 1);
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
class CuCurves : public CuFilterBase {
public:
    CuCurves(CuState* state, const Format& in, const Format& out, const CurvesParam& prm)
        : CuFilterBase(state, in, out), prm_(prm) {}

    const char* name() const override { return "curves"; }
    Status init(const Format&, const Format&) override { return Status::Ok; }

    Status run(DevFrame& in, DevFrame& out) override {
        const float maxv = static_cast<float>(in_.maxValue());
        const int bpp = in_.pixelBytes();
        cu::launchCurves(out.plane[0], in.plane[0], in_.planeWidth(0), in_.planeHeight(0),
                         in.pitch[0] / bpp, out.pitch[0] / bpp, prm_.preset,
                         static_cast<float>(prm_.all), maxv, wide(), stream());
        if (cudaGetLastError() != cudaSuccess) return Status::DeviceError;
        return copyPlanesFrom(in, out, 1);
    }

private:
    CurvesParam prm_;
};

// --------------------------------------------------------------- sbmorph
class CuSbmorph : public CuFilterBase {
public:
    CuSbmorph(CuState* state, const Format& in, const Format& out, const SbmorphParam& prm)
        : CuFilterBase(state, in, out), prm_(prm) {}

    const char* name() const override { return "sbmorph"; }
    Status init(const Format&, const Format&) override { return Status::Ok; }

    Status run(DevFrame& in, DevFrame& out) override {
        const float maxv = static_cast<float>(in_.maxValue());
        const float thre = static_cast<float>(prm_.thresh) * (maxv / 255.0f);
        const int bpp = in_.pixelBytes();
        cu::launchSbmorph(out.plane[0], in.plane[0], in_.planeWidth(0), in_.planeHeight(0),
                          in.pitch[0] / bpp, out.pitch[0] / bpp, prm_.radius, thre, maxv,
                          wide(), stream());
        if (cudaGetLastError() != cudaSuccess) return Status::DeviceError;
        return copyPlanesFrom(in, out, 1);
    }

private:
    SbmorphParam prm_;
};

// ---------------------------------------------------------------- delogo
class CuDelogo : public CuFilterBase {
public:
    CuDelogo(CuState* state, const Format& in, const Format& out, const DelogoParam& prm)
        : CuFilterBase(state, in, out), prm_(prm) {}

    const char* name() const override { return "delogo"; }
    Status init(const Format&, const Format&) override { return Status::Ok; }

    Status run(DevFrame& in, DevFrame& out) override {
        const float maxv = static_cast<float>(in_.maxValue());
        const int bpp = in_.pixelBytes();
        cu::launchDelogo(out.plane[0], in.plane[0], in_.planeWidth(0), in_.planeHeight(0),
                         in.pitch[0] / bpp, out.pitch[0] / bpp, prm_.x, prm_.y, prm_.w, prm_.h,
                         maxv, wide(), stream());
        if (cudaGetLastError() != cudaSuccess) return Status::DeviceError;
        return copyPlanesFrom(in, out, 1);
    }

private:
    DelogoParam prm_;
};
// ------------------------------------------------------------ colorspace
class CuColorspace : public CuFilterBase {
public:
    CuColorspace(CuState* state, const Format& in, const Format& out, const ColorSpaceParam& prm)
        : CuFilterBase(state, in, out), coeff_() {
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
        cu::launchColorSpaceLuma(out.plane[0], in.plane[0],
                                 hasC ? in.plane[1] : in.plane[0],
                                 hasC ? in.plane[2] : in.plane[0],
                                 in_.planeWidth(0), in_.planeHeight(0), in.pitch[0] / bpp,
                                 spitchC, out.pitch[0] / bpp, in_.subX, in_.subY,
                                 hasC ? 1 : 0, static_cast<float>(coeff_.m[0]),
                                 static_cast<float>(coeff_.m[1]), static_cast<float>(coeff_.m[2]),
                                 static_cast<float>(coeff_.off[0]), neutral, maxv, wide(),
                                 stream());
        if (cudaGetLastError() != cudaSuccess) return Status::DeviceError;
        if (!hasC) return Status::Ok;
        cu::launchColorSpaceChroma(out.plane[1], out.plane[2], in.plane[0], in.plane[1],
                                   in.plane[2], in_.planeWidth(1), in_.planeHeight(1),
                                   in.pitch[0] / bpp, spitchC, out.pitch[1] / bpp, in_.subX,
                                   in_.subY, static_cast<float>(coeff_.m[3]),
                                   static_cast<float>(coeff_.m[4]), static_cast<float>(coeff_.m[5]),
                                   static_cast<float>(coeff_.off[1]),
                                   static_cast<float>(coeff_.m[6]),
                                   static_cast<float>(coeff_.m[7]), static_cast<float>(coeff_.m[8]),
                                   static_cast<float>(coeff_.off[2]), maxv, wide(), stream());
        if (cudaGetLastError() != cudaSuccess) return Status::DeviceError;
        return Status::Ok;
    }

private:
    ColorSpaceCoeff coeff_;
};
// -------------------------------------------------------------------- knn
class CuKnn : public CuFilterBase {
public:
    CuKnn(CuState* state, const Format& in, const Format& out, const KnnParam& prm)
        : CuFilterBase(state, in, out), prm_(prm) {}

    const char* name() const override { return "knn"; }
    Status init(const Format&, const Format&) override { return Status::Ok; }

    Status run(DevFrame& in, DevFrame& out) override {
        const float maxv = static_cast<float>(in_.maxValue());
        const int k = vpp_knn_count(static_cast<float>(prm_.strength),
                                    vpp_window_count(prm_.radius));
        const int maxd = vpp_knn_maxdiff(static_cast<float>(prm_.thre), maxv);
        const int bpp = in_.pixelBytes();
        cu::launchKnn(out.plane[0], in.plane[0], in_.planeWidth(0), in_.planeHeight(0),
                      in.pitch[0] / bpp, out.pitch[0] / bpp, prm_.radius, k, maxd,
                      static_cast<float>(prm_.lerp), prm_.dither, maxv, wide(), stream());
        if (cudaGetLastError() != cudaSuccess) return Status::DeviceError;
        return copyPlanesFrom(in, out, 1);
    }

private:
    KnnParam prm_;
};

// ---------------------------------------------------------------- nlmeans
class CuNlmeans : public CuFilterBase {
public:
    CuNlmeans(CuState* state, const Format& in, const Format& out, const NlmeansParam& prm)
        : CuFilterBase(state, in, out), prm_(prm) {}

    const char* name() const override { return "nlmeans"; }
    Status init(const Format&, const Format&) override { return Status::Ok; }

    Status run(DevFrame& in, DevFrame& out) override {
        const float maxv = static_cast<float>(in_.maxValue());
        const float sigma = static_cast<float>(prm_.strength);
        const float threNorm = prm_.thre > 0.0 ? static_cast<float>(prm_.thre / 255.0) : 0.0f;
        const int bpp = in_.pixelBytes();
        cu::launchNlmeans(out.plane[0], in.plane[0], in_.planeWidth(0), in_.planeHeight(0),
                          in.pitch[0] / bpp, out.pitch[0] / bpp, prm_.radius, sigma,
                          threNorm, static_cast<float>(prm_.lerp), prm_.dither, maxv,
                          wide(), stream());
        if (cudaGetLastError() != cudaSuccess) return Status::DeviceError;
        return copyPlanesFrom(in, out, 1);
    }

private:
    NlmeansParam prm_;
};
// ------------------------------------------------------------------ rotate
class CuRotate : public CuFilterBase {
public:
    CuRotate(CuState* state, const Format& in, const Format& out, const RotateParam& prm)
        : CuFilterBase(state, in, out), prm_(prm) {}

    const char* name() const override { return "rotate"; }
    Status init(const Format&, const Format&) override { return Status::Ok; }

    Status run(DevFrame& in, DevFrame& out) override {
        const int bpp = in_.pixelBytes();
        for (int p = 0; p < in_.planes; ++p) {
            cu::launchRotate(out.plane[p], in.plane[p], out_.planeWidth(p), out_.planeHeight(p),
                             in_.planeWidth(p), in_.planeHeight(p), in.pitch[p] / bpp,
                             out.pitch[p] / bpp, prm_.angle, wide(), stream());
        }
        return cudaGetLastError() == cudaSuccess ? Status::Ok : Status::DeviceError;
    }

private:
    RotateParam prm_;
};

// ------------------------------------------------------------------- level
class CuLevel : public CuFilterBase {
public:
    CuLevel(CuState* state, const Format& in, const Format& out, const LevelParam& prm)
        : CuFilterBase(state, in, out), prm_(prm) {}

    const char* name() const override { return "level"; }
    Status init(const Format&, const Format&) override { return Status::Ok; }

    Status run(DevFrame& in, DevFrame& out) override {
        const float maxv = static_cast<float>(in_.maxValue());
        const float black = static_cast<float>(prm_.black) * maxv;
        const float white = static_cast<float>(prm_.white) * maxv;
        const float invGamma = static_cast<float>(1.0 / prm_.gamma);
        const float level = static_cast<float>(prm_.level);
        const int bpp = in_.pixelBytes();
        cu::launchLevel(out.plane[0], in.plane[0], in_.planeWidth(0), in_.planeHeight(0),
                        in.pitch[0] / bpp, out.pitch[0] / bpp, black, white, invGamma,
                        level, maxv, wide(), stream());
        if (cudaGetLastError() != cudaSuccess) return Status::DeviceError;
        return copyPlanesFrom(in, out, 1);
    }

private:
    LevelParam prm_;
};

// ---------------------------------------------------------------- contrast
class CuContrast : public CuFilterBase {
public:
    CuContrast(CuState* state, const Format& in, const Format& out, const ContrastParam& prm)
        : CuFilterBase(state, in, out), prm_(prm) {}

    const char* name() const override { return "contrast"; }
    Status init(const Format&, const Format&) override { return Status::Ok; }

    Status run(DevFrame& in, DevFrame& out) override {
        const float maxv = static_cast<float>(in_.maxValue());
        const int bpp = in_.pixelBytes();
        cu::launchContrast(out.plane[0], in.plane[0], in_.planeWidth(0), in_.planeHeight(0),
                           in.pitch[0] / bpp, out.pitch[0] / bpp,
                           static_cast<float>(prm_.contrast), prm_.adaptive, maxv * 0.5f,
                           maxv, wide(), stream());
        if (cudaGetLastError() != cudaSuccess) return Status::DeviceError;
        return copyPlanesFrom(in, out, 1);
    }

private:
    ContrastParam prm_;
};

// ------------------------------------------------------------------ shadow
class CuShadow : public CuFilterBase {
public:
    CuShadow(CuState* state, const Format& in, const Format& out, const ShadowParam& prm)
        : CuFilterBase(state, in, out), prm_(prm) {}

    const char* name() const override { return "shadow"; }
    Status init(const Format&, const Format&) override { return Status::Ok; }

    Status run(DevFrame& in, DevFrame& out) override {
        const float maxv = static_cast<float>(in_.maxValue());
        const float gain = static_cast<float>(prm_.depth) / 200.0f;
        const float threshold = static_cast<float>(prm_.threshold) * (maxv / 255.0f);
        const int bpp = in_.pixelBytes();
        cu::launchShadow(out.plane[0], in.plane[0], in_.planeWidth(0), in_.planeHeight(0),
                         in.pitch[0] / bpp, out.pitch[0] / bpp, gain, threshold, maxv,
                         wide(), stream());
        if (cudaGetLastError() != cudaSuccess) return Status::DeviceError;
        return copyPlanesFrom(in, out, 1);
    }

private:
    ShadowParam prm_;
};

// ----------------------------------------------------------------- backend
class CuBackend : public Backend {
public:
    explicit CuBackend(CuState* state) : state_(state) {}

    const char* api() const override { return "CUDA"; }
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
            return std::make_unique<CuResize>(state_, in, out, prm);
        }
        if (spec.name == "deband") {
            DebandParam prm;
            if (!parseDeband(spec, prm, err)) return nullptr;
            return std::make_unique<CuDeband>(state_, in, out, prm);
        }
        if (spec.name == "smooth") {
            SmoothParam prm;
            if (!parseSmooth(spec, prm, err)) return nullptr;
            return std::make_unique<CuSmooth>(state_, in, out, prm);
        }
        if (spec.name == "tweak") {
            TweakParam prm;
            if (!parseTweak(spec, prm, err)) return nullptr;
            return std::make_unique<CuTweak>(state_, in, out, prm);
        }
        if (spec.name == "unsharp") {
            UnsharpParam prm;
            if (!parseUnsharp(spec, prm, err)) return nullptr;
            return std::make_unique<CuUnsharp>(state_, in, out, prm);
        }
        if (spec.name == "edgelevel") {
            EdgelevelParam prm;
            if (!parseEdgelevel(spec, prm, err)) return nullptr;
            return std::make_unique<CuEdgelevel>(state_, in, out, prm);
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
            return std::make_unique<CuRotate>(state_, in, out, prm);
        }
        if (spec.name == "hqdn3d") {
            Hqdn3dParam prm;
            if (!parseHqdn3d(spec, prm, err)) return nullptr;
            return std::make_unique<CuHqdn3d>(state_, this, in, out, prm);
        }
        if (spec.name == "curves") {
            CurvesParam prm;
            if (!parseCurves(spec, prm, err)) return nullptr;
            return std::make_unique<CuCurves>(state_, in, out, prm);
        }
        if (spec.name == "sbmorph") {
            SbmorphParam prm;
            if (!parseSbmorph(spec, prm, err)) return nullptr;
            return std::make_unique<CuSbmorph>(state_, in, out, prm);
        }
        if (spec.name == "delogo") {
            DelogoParam prm;
            if (!parseDelogo(spec, prm, err)) return nullptr;
            if (prm.x + prm.w > in.width || prm.y + prm.h > in.height) {
                err = "--vpp-delogo: rectangle outside the frame";
                return nullptr;
            }
            return std::make_unique<CuDelogo>(state_, in, out, prm);
        }
        if (spec.name == "colorspace") {
            ColorSpaceParam prm;
            if (!parseColorspace(spec, prm, err)) return nullptr;
            return std::make_unique<CuColorspace>(state_, in, out, prm);
        }
        if (spec.name == "knn") {
            KnnParam prm;
            if (!parseKnn(spec, prm, err)) return nullptr;
            return std::make_unique<CuKnn>(state_, in, out, prm);
        }
        if (spec.name == "nlmeans") {
            NlmeansParam prm;
            if (!parseNlmeans(spec, prm, err)) return nullptr;
            return std::make_unique<CuNlmeans>(state_, in, out, prm);
        }
        if (spec.name == "level") {
            LevelParam prm;
            if (!parseLevel(spec, prm, err)) return nullptr;
            return std::make_unique<CuLevel>(state_, in, out, prm);
        }
        if (spec.name == "contrast") {
            ContrastParam prm;
            if (!parseContrast(spec, prm, err)) return nullptr;
            return std::make_unique<CuContrast>(state_, in, out, prm);
        }
        if (spec.name == "shadow") {
            ShadowParam prm;
            if (!parseShadow(spec, prm, err)) return nullptr;
            return std::make_unique<CuShadow>(state_, in, out, prm);
        }
        err = "unknown filter '" + spec.name + "'";
        return nullptr;
    }

    std::unique_ptr<DevFrame> allocDev(const Format& fmt, std::string& err) override {
        auto dev = std::make_unique<CuDevFrame>();
        dev->fmt = fmt;
        dev->planes = fmt.planes;
        for (int p = 0; p < fmt.planes; ++p) {
            const int pitch = alignUp(fmt.rowBytes(p), kPitchAlign);
            const size_t size = static_cast<size_t>(pitch) * static_cast<size_t>(fmt.planeHeight(p));
            void* ptr = nullptr;
            if (!checkCuda(cudaMalloc(&ptr, size), err, "cudaMalloc")) return nullptr;
            dev->owned.push_back(ptr);
            dev->plane[p] = ptr;
            dev->pitch[p] = pitch;
        }
        return dev;
    }

    Status upload(const Frame& host, DevFrame& dev) override {
        for (int p = 0; p < host.planes; ++p) {
            std::string err;
            if (!checkCuda(cudaMemcpy2DAsync(dev.plane[p], dev.pitch[p], host.plane[p].ptr,
                                            host.plane[p].pitch, host.fmt.rowBytes(p),
                                            host.fmt.planeHeight(p), cudaMemcpyHostToDevice,
                                            state_->stream), err, "cudaMemcpy2D")) {
                return Status::DeviceError;
            }
        }
        return cudaStreamSynchronize(state_->stream) == cudaSuccess ? Status::Ok : Status::DeviceError;
    }

    Status download(const DevFrame& dev, Frame& host) override {
        for (int p = 0; p < host.planes; ++p) {
            std::string err;
            if (!checkCuda(cudaMemcpy2DAsync(host.plane[p].ptr, host.plane[p].pitch, dev.plane[p],
                                            dev.pitch[p], host.fmt.rowBytes(p),
                                            host.fmt.planeHeight(p), cudaMemcpyDeviceToHost,
                                            state_->stream), err, "cudaMemcpy2D")) {
                return Status::DeviceError;
            }
        }
        return cudaStreamSynchronize(state_->stream) == cudaSuccess ? Status::Ok : Status::DeviceError;
    }

    Status finish() override {
        return cudaStreamSynchronize(state_->stream) == cudaSuccess ? Status::Ok : Status::DeviceError;
    }

private:
    CuState* state_;
};

} // namespace

std::string listCUDADevices() {
    int count = 0;
    const cudaError_t e = cudaGetDeviceCount(&count);
    if (e != cudaSuccess) {
        return std::string("CUDA runtime not available: ") + cudaGetErrorString(e);
    }
    std::string out;
    for (int i = 0; i < count; ++i) {
        cudaDeviceProp prop{};
        if (cudaGetDeviceProperties(&prop, i) != cudaSuccess) continue;
        char buf[512];
        snprintf(buf, sizeof(buf), "[%d] %s (sm_%d%d, %.0f MiB)", i, prop.name, prop.major,
                 prop.minor, static_cast<double>(prop.totalGlobalMem) / (1024.0 * 1024.0));
        out += buf;
        out += "\n";
    }
    return out;
}

std::unique_ptr<Backend> createCUDABackend(int deviceIndex, std::string& err) {
    int count = 0;
    cudaError_t e = cudaGetDeviceCount(&count);
    if (e != cudaSuccess) {
        err = std::string("CUDA runtime not available: ") + cudaGetErrorString(e);
        return nullptr;
    }
    if (count <= 0) {
        err = "no CUDA device found";
        return nullptr;
    }
    if (deviceIndex < 0) deviceIndex = 0;
    if (deviceIndex >= count) {
        err = "CUDA device index " + std::to_string(deviceIndex) + " out of range ("
            + std::to_string(count) + " device(s) available)";
        return nullptr;
    }
    if (!checkCuda(cudaSetDevice(deviceIndex), err, "cudaSetDevice")) return nullptr;

    auto state = std::make_unique<CuState>();
    state->device = deviceIndex;
    if (!checkCuda(cudaStreamCreate(&state->stream), err, "cudaStreamCreate")) return nullptr;

    cudaDeviceProp prop{};
    if (cudaGetDeviceProperties(&prop, deviceIndex) == cudaSuccess) {
        char buf[512];
        snprintf(buf, sizeof(buf), "%s (sm_%d%d, %.0f MiB)", prop.name, prop.major, prop.minor,
                 static_cast<double>(prop.totalGlobalMem) / (1024.0 * 1024.0));
        state->name = buf;
    } else {
        state->name = "CUDA device";
    }

    return std::make_unique<CuBackend>(state.release());
}

} // namespace vpp
