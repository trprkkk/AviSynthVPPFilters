// AviSynthVPPFilters - AviSynth+ plugin layer.  This file is compiled twice, once
// with VPP_BACKEND_CL and once with VPP_BACKEND_CU, to produce AvsCLVpp.dll and
// AvsNVVpp.dll.  Both share the whole CPU side implementation.
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "avisynth.h"

#include "avs_bridge.h"
#include "vpp_backend.h"
#include "vpp_params.h"

#if defined(VPP_BACKEND_CL)
#include "cl_backend.h"
#define VPP_API_NAME "OpenCL"
#elif defined(VPP_BACKEND_CU)
#include "cu_backend.h"
#define VPP_API_NAME "CUDA"
#else
#error "Define VPP_BACKEND_CL or VPP_BACKEND_CU"
#endif

#ifdef _WIN32
#define VPP_EXPORT __declspec(dllexport)
#else
#define VPP_EXPORT __attribute__((visibility("default")))
#endif

#ifndef VPP_FUNC_PREFIX
#define VPP_FUNC_PREFIX Vpp
#endif

#define VPP_STR_(x) #x
#define VPP_STR(x) VPP_STR_(x)
#define VPP_FN(suffix) VPP_STR(VPP_FUNC_PREFIX) suffix

const AVS_Linkage* AVS_linkage = nullptr;

namespace {

using namespace vpp;

// --------------------------------------------------------------- runtime
// One backend per process: the device context, kernels and staging buffers are
// shared by every filter instance and every frame, so execution is serialised
// through a single mutex (see SetCacheHints / MT_SERIALIZED).
struct Runtime {
    std::mutex mutex;
    std::unique_ptr<Backend> backend;
    int device = -1;
};

Runtime& runtime() {
    static Runtime rt;
    return rt;
}

std::unique_ptr<Backend> createBackend(int deviceIndex, std::string& err) {
#if defined(VPP_BACKEND_CL)
    return createOpenCLBackend(deviceIndex, err);
#else
    return createCUDABackend(deviceIndex, err);
#endif
}

std::string listDevices() {
#if defined(VPP_BACKEND_CL)
    return listOpenCLDevices();
#else
    return listCUDADevices();
#endif
}

// ------------------------------------------------------------- the filter
class VppClip : public GenericVideoFilter {
public:
    VppClip(PClip child, Runtime* rt, std::unique_ptr<Chain> chain, const VideoInfo& viOut)
        : GenericVideoFilter(child), rt_(rt), chain_(std::move(chain)) {
        vi = viOut;
    }

    PVideoFrame __stdcall GetFrame(int n, IScriptEnvironment* env) override {
        PVideoFrame src = child->GetFrame(n, env);
        PVideoFrame dst = env->NewVideoFrameP(vi, &src);

        Frame in;
        Frame out;
        if (!avs::wrapFrameRead(src, chain_->inFormat(), in)) {
            env->ThrowError("AviSynthVPPFilters: cannot read source frame");
        }
        if (!avs::wrapFrameWrite(dst, chain_->outFormat(), out)) {
            env->ThrowError("AviSynthVPPFilters: cannot write destination frame");
        }
        // Temporal filters use the source frame number to detect a jump.
        in.index = n;

        Status st;
        {
            std::lock_guard<std::mutex> lock(rt_->mutex);
            st = chain_->process(in, out);
        }
        if (st != Status::Ok) {
            env->ThrowError("AviSynthVPPFilters: %s", statusName(st));
        }
        return dst;
    }

    int __stdcall SetCacheHints(int cachehints, int frame_range) override {
        (void)frame_range;
        switch (cachehints) {
        case CACHE_GET_MTMODE:
            // Single shared device context and command queue.
            return MT_SERIALIZED;
        case CACHE_GET_DEV_TYPE:
            return DEV_TYPE_CPU;
        case CACHE_GET_CHILD_DEV_TYPE:
            return DEV_TYPE_CPU;
        default:
            return 0;
        }
    }

private:
    Runtime* rt_;
    std::unique_ptr<Chain> chain_;
};

// ------------------------------------------------------------ arg helpers
std::string argToString(const AVSValue& v) {
    if (v.IsInt()) return std::to_string(v.AsInt());
    if (v.IsFloat()) {
        char buf[64];
        snprintf(buf, sizeof(buf), "%.9g", v.AsFloat());
        return std::string(buf);
    }
    if (v.IsString()) return std::string(v.AsString());
    if (v.IsBool()) return v.AsBool() ? "true" : "false";
    return std::string();
}

void addOpt(FilterSpec& spec, const char* key, const AVSValue& v) {
    if (!v.Defined()) return;
    spec.opts.emplace_back(key, argToString(v));
}

// Shared tail of every filter creator: resolves the backend, builds the chain
// and wraps it into a clip.
AVSValue makeClip(PClip child, const std::vector<FilterSpec>& specs, int deviceIndex,
                  IScriptEnvironment* env) {
    Runtime& rt = runtime();
    std::lock_guard<std::mutex> lock(rt.mutex);

    if (!rt.backend) {
        std::string err;
        rt.backend = createBackend(deviceIndex, err);
        if (!rt.backend) {
            env->ThrowError("AviSynthVPPFilters: %s", err.c_str());
        }
        rt.device = deviceIndex;
    } else if (rt.device != deviceIndex) {
        env->ThrowError("AviSynthVPPFilters: the device index is fixed for the whole script "
                        "(already initialised with device=%d)", rt.device);
    }

    Format inFmt;
    std::string err;
    if (!avs::formatFromVideoInfo(child->GetVideoInfo(), inFmt, err)) {
        env->ThrowError("AviSynthVPPFilters: %s", err.c_str());
    }

    auto chain = std::make_unique<Chain>();
    const Status st = chain->build(*rt.backend, specs, inFmt, err);
    if (st != Status::Ok) {
        env->ThrowError("AviSynthVPPFilters: %s", err.c_str());
    }

    VideoInfo viOut = child->GetVideoInfo();
    viOut.width = chain->outFormat().width;
    viOut.height = chain->outFormat().height;
    return AVSValue(new VppClip(child, &rt, std::move(chain), viOut));
}

// --------------------------------------------------------------- creators
AVSValue __cdecl CreateResize(AVSValue args, void*, IScriptEnvironment* env) {
    FilterSpec spec;
    spec.name = "resize";
    addOpt(spec, "width", args[1]);
    addOpt(spec, "height", args[2]);
    addOpt(spec, "cubic", args[3]);
    addOpt(spec, "b", args[4]);
    addOpt(spec, "c", args[5]);
    return makeClip(args[0].AsClip(), { spec }, args[6].AsInt(-1), env);
}

AVSValue __cdecl CreateDeband(AVSValue args, void*, IScriptEnvironment* env) {
    FilterSpec spec;
    spec.name = "deband";
    addOpt(spec, "range", args[1]);
    addOpt(spec, "thre", args[2]);
    addOpt(spec, "dither", args[3]);
    addOpt(spec, "seed", args[4]);
    return makeClip(args[0].AsClip(), { spec }, args[5].AsInt(-1), env);
}

AVSValue __cdecl CreateSmooth(AVSValue args, void*, IScriptEnvironment* env) {
    FilterSpec spec;
    spec.name = "smooth";
    addOpt(spec, "strength", args[1]);
    return makeClip(args[0].AsClip(), { spec }, args[2].AsInt(-1), env);
}

AVSValue __cdecl CreateTweak(AVSValue args, void*, IScriptEnvironment* env) {
    FilterSpec spec;
    spec.name = "tweak";
    addOpt(spec, "bright", args[1]);
    addOpt(spec, "cont", args[2]);
    addOpt(spec, "gamma", args[3]);
    addOpt(spec, "sat", args[4]);
    return makeClip(args[0].AsClip(), { spec }, args[5].AsInt(-1), env);
}

AVSValue __cdecl CreateUnsharp(AVSValue args, void*, IScriptEnvironment* env) {
    FilterSpec spec;
    spec.name = "unsharp";
    addOpt(spec, "strength", args[1]);
    addOpt(spec, "threshold", args[2]);
    addOpt(spec, "radius", args[3]);
    return makeClip(args[0].AsClip(), { spec }, args[4].AsInt(-1), env);
}

AVSValue __cdecl CreateEdgelevel(AVSValue args, void*, IScriptEnvironment* env) {
    FilterSpec spec;
    spec.name = "edgelevel";
    addOpt(spec, "strength", args[1]);
    addOpt(spec, "threshold", args[2]);
    return makeClip(args[0].AsClip(), { spec }, args[3].AsInt(-1), env);
}

AVSValue __cdecl CreateHqdn3d(AVSValue args, void*, IScriptEnvironment* env) {
    FilterSpec spec;
    spec.name = "hqdn3d";
    addOpt(spec, "spatial", args[1]);
    addOpt(spec, "temporal", args[2]);
    return makeClip(args[0].AsClip(), { spec }, args[3].AsInt(-1), env);
}

AVSValue __cdecl CreateCurves(AVSValue args, void*, IScriptEnvironment* env) {
    FilterSpec spec;
    spec.name = "curves";
    addOpt(spec, "preset", args[1]);
    addOpt(spec, "all", args[2]);
    return makeClip(args[0].AsClip(), { spec }, args[3].AsInt(-1), env);
}

AVSValue __cdecl CreateSbmorph(AVSValue args, void*, IScriptEnvironment* env) {
    FilterSpec spec;
    spec.name = "sbmorph";
    addOpt(spec, "radius", args[1]);
    addOpt(spec, "thresh", args[2]);
    return makeClip(args[0].AsClip(), { spec }, args[3].AsInt(-1), env);
}

AVSValue __cdecl CreateDelogo(AVSValue args, void*, IScriptEnvironment* env) {
    FilterSpec spec;
    spec.name = "delogo";
    addOpt(spec, "x", args[1]);
    addOpt(spec, "y", args[2]);
    addOpt(spec, "w", args[3]);
    addOpt(spec, "h", args[4]);
    return makeClip(args[0].AsClip(), { spec }, args[5].AsInt(-1), env);
}

AVSValue __cdecl CreateColorspace(AVSValue args, void*, IScriptEnvironment* env) {
    FilterSpec spec;
    spec.name = "colorspace";
    addOpt(spec, "matrix", args[1]);
    addOpt(spec, "range", args[2]);
    addOpt(spec, "srcmatrix", args[3]);
    addOpt(spec, "srcrange", args[4]);
    return makeClip(args[0].AsClip(), { spec }, args[5].AsInt(-1), env);
}

AVSValue __cdecl CreateKnn(AVSValue args, void*, IScriptEnvironment* env) {
    FilterSpec spec;
    spec.name = "knn";
    addOpt(spec, "radius", args[1]);
    addOpt(spec, "strength", args[2]);
    addOpt(spec, "lerp", args[3]);
    addOpt(spec, "thre", args[4]);
    addOpt(spec, "dither", args[5]);
    return makeClip(args[0].AsClip(), { spec }, args[6].AsInt(-1), env);
}

AVSValue __cdecl CreateNlmeans(AVSValue args, void*, IScriptEnvironment* env) {
    FilterSpec spec;
    spec.name = "nlmeans";
    addOpt(spec, "radius", args[1]);
    addOpt(spec, "strength", args[2]);
    addOpt(spec, "lerp", args[3]);
    addOpt(spec, "thre", args[4]);
    addOpt(spec, "dither", args[5]);
    return makeClip(args[0].AsClip(), { spec }, args[6].AsInt(-1), env);
}

AVSValue __cdecl CreateRotate(AVSValue args, void*, IScriptEnvironment* env) {
    FilterSpec spec;
    spec.name = "rotate";
    addOpt(spec, "angle", args[1]);
    return makeClip(args[0].AsClip(), { spec }, args[2].AsInt(-1), env);
}

AVSValue __cdecl CreateLevel(AVSValue args, void*, IScriptEnvironment* env) {
    FilterSpec spec;
    spec.name = "level";
    addOpt(spec, "level", args[1]);
    addOpt(spec, "black", args[2]);
    addOpt(spec, "white", args[3]);
    addOpt(spec, "gamma", args[4]);
    return makeClip(args[0].AsClip(), { spec }, args[5].AsInt(-1), env);
}

AVSValue __cdecl CreateContrast(AVSValue args, void*, IScriptEnvironment* env) {
    FilterSpec spec;
    spec.name = "contrast";
    addOpt(spec, "contrast", args[1]);
    addOpt(spec, "adaptive", args[2]);
    return makeClip(args[0].AsClip(), { spec }, args[3].AsInt(-1), env);
}

AVSValue __cdecl CreateShadow(AVSValue args, void*, IScriptEnvironment* env) {
    FilterSpec spec;
    spec.name = "shadow";
    addOpt(spec, "depth", args[1]);
    addOpt(spec, "threshold", args[2]);
    return makeClip(args[0].AsClip(), { spec }, args[3].AsInt(-1), env);
}

AVSValue __cdecl CreateChain(AVSValue args, void*, IScriptEnvironment* env) {
    std::vector<FilterSpec> specs;
    std::string err;
    const std::string text = args[1].Defined() ? args[1].AsString() : "";
    if (!parseFilterChain(text, specs, err)) {
        env->ThrowError("AviSynthVPPFilters: %s", err.c_str());
    }
    if (specs.empty()) {
        env->ThrowError("AviSynthVPPFilters: no filter chain given");
    }
    return makeClip(args[0].AsClip(), specs, args[2].AsInt(-1), env);
}

AVSValue __cdecl CreateInfo(AVSValue args, void*, IScriptEnvironment* env) {
    Runtime& rt = runtime();
    std::string text;
    {
        std::lock_guard<std::mutex> lock(rt.mutex);
        if (!rt.backend) {
            std::string err;
            const int device = args[0].Defined() ? args[0].AsInt() : -1;
            rt.backend = createBackend(device, err);
            if (!rt.backend) {
                text = std::string("AviSynthVPPFilters ") + VPP_API_NAME + ": " + err;
            } else {
                rt.device = device;
            }
        }
        if (rt.backend) {
            text = std::string("AviSynthVPPFilters ") + VPP_API_NAME + " backend: "
                 + rt.backend->api() + " / " + rt.backend->deviceDescription();
        }
    }
    return AVSValue(env->SaveString(text.c_str()));
}

AVSValue __cdecl CreateListDevices(AVSValue, void*, IScriptEnvironment* env) {
    const std::string text = listDevices();
    return AVSValue(env->SaveString(text.c_str()));
}

} // namespace

#ifdef _WIN32
#define VPP_PLUGIN_CALL __stdcall
#else
#define VPP_PLUGIN_CALL
#endif

// ---------------------------------------------------------- plugin entry
// AviSynth+ looks this symbol up with GetProcAddress / dlsym; the AVS_Linkage
// pointer handed in here is what every inline VideoInfo method calls through,
// so it must be stored before any AviSynth object is touched.
extern "C" VPP_EXPORT const char* VPP_PLUGIN_CALL
AvisynthPluginInit3(IScriptEnvironment* env, const AVS_Linkage* const vectors) {
    AVS_linkage = vectors;

    env->AddFunction(VPP_FN("Resize"),
                     "c[int \"width\"]i[int \"height\"]i[bool \"cubic\"]b[float \"b\"]f[float \"c\"]f[int \"device\"]i",
                     CreateResize, nullptr);
    env->AddFunction(VPP_FN("Deband"),
                     "c[int \"range\"]i[int \"thre\"]i[int \"dither\"]i[int \"seed\"]i[int \"device\"]i",
                     CreateDeband, nullptr);
    env->AddFunction(VPP_FN("Smooth"),
                     "c[int \"strength\"]i[int \"device\"]i",
                     CreateSmooth, nullptr);
    env->AddFunction(VPP_FN("Tweak"),
                     "c[float \"bright\"]f[float \"cont\"]f[float \"gamma\"]f[float \"sat\"]f[int \"device\"]i",
                     CreateTweak, nullptr);
    env->AddFunction(VPP_FN("Unsharp"),
                     "c[float \"strength\"]f[int \"threshold\"]i[int \"radius\"]i[int \"device\"]i",
                     CreateUnsharp, nullptr);
    env->AddFunction(VPP_FN("Edgelevel"),
                     "c[float \"strength\"]f[int \"threshold\"]i[int \"device\"]i",
                     CreateEdgelevel, nullptr);
    env->AddFunction(VPP_FN("Hqdn3d"),
                     "c[float \"spatial\"]f[float \"temporal\"]f[int \"device\"]i",
                     CreateHqdn3d, nullptr);
    env->AddFunction(VPP_FN("Curves"),
                     "c[string \"preset\"]s[float \"all\"]f[int \"device\"]i",
                     CreateCurves, nullptr);
    env->AddFunction(VPP_FN("Sbmorph"),
                     "c[int \"radius\"]i[float \"thresh\"]f[int \"device\"]i",
                     CreateSbmorph, nullptr);
    env->AddFunction(VPP_FN("Delogo"),
                     "c[int \"x\"]i[int \"y\"]i[int \"w\"]i[int \"h\"]i[int \"device\"]i",
                     CreateDelogo, nullptr);
    env->AddFunction(VPP_FN("Colorspace"),
                     "c[string \"matrix\"]s[string \"range\"]s[string \"srcmatrix\"]s[string \"srcrange\"]s[int \"device\"]i",
                     CreateColorspace, nullptr);
    env->AddFunction(VPP_FN("Knn"),
                     "c[int \"radius\"]i[float \"strength\"]f[float \"lerp\"]f[float \"thre\"]f[int \"dither\"]i[int \"device\"]i",
                     CreateKnn, nullptr);
    env->AddFunction(VPP_FN("Nlmeans"),
                     "c[int \"radius\"]i[float \"strength\"]f[float \"lerp\"]f[float \"thre\"]f[int \"dither\"]i[int \"device\"]i",
                     CreateNlmeans, nullptr);
    env->AddFunction(VPP_FN("Rotate"),
                     "c[int \"angle\"]i[int \"device\"]i",
                     CreateRotate, nullptr);
    env->AddFunction(VPP_FN("Level"),
                     "c[float \"level\"]f[float \"black\"]f[float \"white\"]f[float \"gamma\"]f[int \"device\"]i",
                     CreateLevel, nullptr);
    env->AddFunction(VPP_FN("Contrast"),
                     "c[float \"contrast\"]f[int \"adaptive\"]i[int \"device\"]i",
                     CreateContrast, nullptr);
    env->AddFunction(VPP_FN("Shadow"),
                     "c[int \"depth\"]i[int \"threshold\"]i[int \"device\"]i",
                     CreateShadow, nullptr);
    env->AddFunction(VPP_FN("Chain"),
                     "c[string \"chain\"]s[int \"device\"]i",
                     CreateChain, nullptr);
    env->AddFunction(VPP_FN("Info"),
                     "[int \"device\"]i",
                     CreateInfo, nullptr);
    env->AddFunction(VPP_FN("ListDevices"),
                     "",
                     CreateListDevices, nullptr);

    return "AviSynthVPPFilters " VPP_API_NAME " plugin (" VPP_STR(VPP_FUNC_PREFIX) ")";
}

#undef VPP_STR_
#undef VPP_STR
#undef VPP_FN