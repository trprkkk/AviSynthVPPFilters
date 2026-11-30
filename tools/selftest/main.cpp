// AviSynthVPPFilters - backend self test.
//
// Runs every filter through the CPU reference implementation and through each
// available GPU backend on synthetic frames of several formats, then compares
// the results pixel by pixel.  A non zero exit code means a mismatch.
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#include "vpp_backend.h"
#include "vpp_cpu_ref.h"
#include "vpp_math.h"
#include "vpp_params.h"
#include "vpp_types.h"

#if defined(VPP_HAVE_OPENCL)
#include "cl_backend.h"
#endif
#if defined(VPP_HAVE_CUDA)
#include "cu_backend.h"
#endif

namespace {

using namespace vpp;

struct TestFormat {
    const char* label;
    int width;
    int height;
    int bitdepth;
    int subX;
    int subY;
    int planes;
};

const TestFormat kFormats[] = {
    { "1920x1080 8bit 4:2:0", 1920, 1080, 8, 1, 1, 3 },
    { "1280x720 10bit 4:2:0", 1280, 720, 10, 1, 1, 3 },
    { "640x480 16bit 4:4:4", 640, 480, 16, 0, 0, 3 },
};

struct BackendEntry {
    std::string name;
    std::unique_ptr<Backend> backend;
    std::string error;
};

std::vector<BackendEntry> gBackends;

void fillPattern(HostFrame& host) {
    const Format& f = host.format();
    Frame& fr = host.frame();
    const double maxv = static_cast<double>(f.maxValue());
    for (int p = 0; p < f.planes; ++p) {
        const int w = f.planeWidth(p);
        const int h = f.planeHeight(p);
        for (int y = 0; y < h; ++y) {
            uint8_t* row = fr.plane[p].ptr + static_cast<size_t>(y) * fr.plane[p].pitch;
            for (int x = 0; x < w; ++x) {
                const double fx = w > 1 ? static_cast<double>(x) / (w - 1) : 0.0;
                const double fy = h > 1 ? static_cast<double>(y) / (h - 1) : 0.0;
                double v = 0.5 + 0.32 * std::sin(fx * 9.0 + p * 1.7) * std::cos(fy * 7.0 - p * 0.9);
                v += 0.06 * std::sin((fx + fy) * 43.0);
                // a hard edge and some flat areas, so deband / unsharp have something to do
                if (fx > 0.62 && fx < 0.64) v += 0.25;
                if (fy > 0.30 && fy < 0.34) v -= 0.20;
                if (p > 0) v = 0.5 + (v - 0.5) * 0.6;
                long iv = std::lround(v * maxv);
                if (iv < 0) iv = 0;
                if (iv > static_cast<long>(maxv)) iv = static_cast<long>(maxv);
                if (f.pixelBytes() == 1) {
                    row[x] = static_cast<uint8_t>(iv);
                } else {
                    reinterpret_cast<uint16_t*>(row)[x] = static_cast<uint16_t>(iv);
                }
            }
        }
    }
}

int maxAbsDiff(const HostFrame& a, const HostFrame& b, int where[4]) {
    const Format& fa = a.format();
    const Format& fb = b.format();
    where[0] = where[1] = where[2] = -1;
    where[3] = 0;
    if (!fa.sameLayout(fb)) return -1;
    int worst = 0;
    for (int p = 0; p < fa.planes; ++p) {
        const int w = fa.planeWidth(p);
        const int h = fa.planeHeight(p);
        const int bytes = fa.pixelBytes();
        for (int y = 0; y < h; ++y) {
            const uint8_t* ra = a.frame().plane[p].ptr + static_cast<size_t>(y) * a.frame().plane[p].pitch;
            const uint8_t* rb = b.frame().plane[p].ptr + static_cast<size_t>(y) * b.frame().plane[p].pitch;
            for (int x = 0; x < w; ++x) {
                int va, vb;
                if (bytes == 1) {
                    va = ra[x];
                    vb = rb[x];
                } else {
                    va = reinterpret_cast<const uint16_t*>(ra)[x];
                    vb = reinterpret_cast<const uint16_t*>(rb)[x];
                }
                const int d = std::abs(va - vb);
                if (d > 0) ++where[3];
                if (d > worst) {
                    worst = d;
                    where[0] = p;
                    where[1] = x;
                    where[2] = y;
                }
            }
        }
    }
    return worst;
}

Status runCpu(const FilterSpec& spec, const Format& in, const Frame& src, Frame& dst,
              const Format& outFormat) {
    if (spec.name == "resize") {
        ResizeParam prm;
        std::string err;
        if (!parseResize(spec, in, prm, err)) return Status::InvalidParam;
        dst.fmt = outFormat;
        return cpu::resize(src, dst, prm);
    }
    if (spec.name == "deband") {
        DebandParam prm;
        std::string err;
        if (!parseDeband(spec, prm, err)) return Status::InvalidParam;
        return cpu::deband(src, dst, prm);
    }
    if (spec.name == "smooth") {
        SmoothParam prm;
        std::string err;
        if (!parseSmooth(spec, prm, err)) return Status::InvalidParam;
        return cpu::smooth(src, dst, prm);
    }
    if (spec.name == "tweak") {
        TweakParam prm;
        std::string err;
        if (!parseTweak(spec, prm, err)) return Status::InvalidParam;
        return cpu::tweak(src, dst, prm);
    }
    if (spec.name == "unsharp") {
        UnsharpParam prm;
        std::string err;
        if (!parseUnsharp(spec, prm, err)) return Status::InvalidParam;
        return cpu::unsharp(src, dst, prm);
    }
    if (spec.name == "edgelevel") {
        EdgelevelParam prm;
        std::string err;
        if (!parseEdgelevel(spec, prm, err)) return Status::InvalidParam;
        return cpu::edgelevel(src, dst, prm);
    }
    if (spec.name == "curves") {
        CurvesParam prm;
        std::string err;
        if (!parseCurves(spec, prm, err)) return Status::InvalidParam;
        return cpu::curves(src, dst, prm);
    }
    if (spec.name == "sbmorph") {
        SbmorphParam prm;
        std::string err;
        if (!parseSbmorph(spec, prm, err)) return Status::InvalidParam;
        return cpu::sbmorph(src, dst, prm);
    }
    if (spec.name == "delogo") {
        DelogoParam prm;
        std::string err;
        if (!parseDelogo(spec, prm, err)) return Status::InvalidParam;
        return cpu::delogo(src, dst, prm);
    }
    if (spec.name == "colorspace") {
        ColorSpaceParam prm;
        std::string err;
        if (!parseColorspace(spec, prm, err)) return Status::InvalidParam;
        return cpu::colorspace(src, dst, prm);
    }
    if (spec.name == "knn") {
        KnnParam prm;
        std::string err;
        if (!parseKnn(spec, prm, err)) return Status::InvalidParam;
        return cpu::knn(src, dst, prm);
    }
    if (spec.name == "nlmeans") {
        NlmeansParam prm;
        std::string err;
        if (!parseNlmeans(spec, prm, err)) return Status::InvalidParam;
        return cpu::nlmeans(src, dst, prm);
    }
    if (spec.name == "rotate") {
        RotateParam prm;
        std::string err;
        if (!parseRotate(spec, prm, err)) return Status::InvalidParam;
        return cpu::rotate(src, dst, prm);
    }
    if (spec.name == "level") {
        LevelParam prm;
        std::string err;
        if (!parseLevel(spec, prm, err)) return Status::InvalidParam;
        return cpu::level(src, dst, prm);
    }
    if (spec.name == "contrast") {
        ContrastParam prm;
        std::string err;
        if (!parseContrast(spec, prm, err)) return Status::InvalidParam;
        return cpu::contrast(src, dst, prm);
    }
    if (spec.name == "shadow") {
        ShadowParam prm;
        std::string err;
        if (!parseShadow(spec, prm, err)) return Status::InvalidParam;
        return cpu::shadow(src, dst, prm);
    }
    return Status::NotFound;
}

std::string resizeSpec(const Format& in) {
    char buf[128];
    int w = (in.width * 2) / 3;
    int h = (in.height * 2) / 3;
    const int step = 1 << (in.subX > in.subY ? in.subX : in.subY);
    w = (w / step) * step;
    h = (h / step) * step;
    if (w < step) w = step;
    if (h < step) h = step;
    snprintf(buf, sizeof(buf), "--vpp-resize width=%d height=%d", w, h);
    return std::string(buf);
}

int runFormat(const TestFormat& tf, int& failures) {
    Format fmt;
    fmt.width = tf.width;
    fmt.height = tf.height;
    fmt.bitdepth = tf.bitdepth;
    fmt.subX = tf.subX;
    fmt.subY = tf.subY;
    fmt.planes = tf.planes;

    HostFrame in;
    in.alloc(fmt);
    fillPattern(in);

    struct TestSpec {
        const char* label;
        std::string text;
    };
    const TestSpec tests[] = {
        { "resize", resizeSpec(fmt) },
        { "deband", "--vpp-deband range=20 thre=20 dither=15 seed=7" },
        { "smooth", "--vpp-smooth strength=30" },
        { "tweak", "--vpp-tweak bright=8.0 cont=1.10 gamma=0.95 sat=1.20" },
        { "unsharp", "--vpp-unsharp strength=0.8 threshold=5 radius=3" },
        { "usharp r1", "--vpp-unsharp strength=0.8 threshold=5 radius=1" },
        { "usharp r2", "--vpp-unsharp strength=0.8 threshold=5 radius=2" },
        { "usharp r4", "--vpp-unsharp strength=0.8 threshold=5 radius=4" },
        { "usharp r3 t0", "--vpp-unsharp strength=0.8 threshold=0 radius=3" },
        { "edgelevel", "--vpp-edgelevel strength=10 threshold=15" },
        { "rotate 90", "--vpp-rotate 90" },
        { "rotate 180", "--vpp-rotate 180" },
        { "rotate 270", "--vpp-rotate 270" },
        { "hqdn3d", "--vpp-hqdn3d spatial=4 temporal=6" },
        { "hqdn3d t0", "--vpp-hqdn3d spatial=5 temporal=0" },
        { "curves", "--vpp-curves preset=contrast" },
        { "curves lt", "--vpp-curves preset=lighter all=0.6" },
        { "sbmorph", "--vpp-sbmorph radius=2 thresh=15" },
        { "sbmorph r1", "--vpp-sbmorph radius=1 thresh=40" },
        { "delogo", "--vpp-delogo x=40 y=24 w=120 h=90" },
        { "delogo edge", "--vpp-delogo x=0 y=0 w=64 h=48" },
        { "colorspace", "--vpp-colorspace matrix=bt601" },
        { "colorspace rg", "--vpp-colorspace range=full matrix=bt2020 srcrange=full" },
        { "knn", "--vpp-knn radius=2 strength=0.25 thre=8" },
        { "knn r1", "--vpp-knn radius=1 strength=0.60 lerp=0.75 thre=0" },
        { "knn r3 d", "--vpp-knn radius=3 strength=0.15 thre=12 dither=1" },
        { "nlmeans", "--vpp-nlmeans radius=2 strength=0.08" },
        { "nlmeans r1", "--vpp-nlmeans radius=1 strength=0.15 thre=10 lerp=0.9" },
        { "nlmeans r3", "--vpp-nlmeans radius=3 strength=0.05 lerp=1.0 thre=6" },
        { "level", "--vpp-level black=0.10 white=0.90 gamma=1.20 level=0.95" },
        { "contrast", "--vpp-contrast contrast=1.30" },
        { "contrast ad", "--vpp-contrast contrast=1.80 adaptive=1" },
        { "shadow", "--vpp-shadow depth=70 threshold=45" },
        { "shadow t0", "--vpp-shadow depth=70 threshold=0" },
    };

    const int tolerance = tf.bitdepth > 8 ? 3 : 2;
    printf("\n== %s (tolerance %d LSB)\n", tf.label, tolerance);
    printf("%-12s %-34s %8s %8s  %s\n", "filter", "backend", "maxdiff", "ms", "result");

    for (const TestSpec& test : tests) {
        std::vector<FilterSpec> specs;
        std::string err;
        if (!parseFilterChain(test.text, specs, err) || specs.size() != 1) {
            printf("%-12s parse error: %s\n", test.label, err.c_str());
            ++failures;
            continue;
        }
        const FilterSpec& spec = specs[0];

        Format outFmt = fmt;
        if (spec.name == "resize") {
            ResizeParam prm;
            if (!parseResize(spec, fmt, prm, err)) {
                printf("%-12s parse error: %s\n", test.label, err.c_str());
                ++failures;
                continue;
            }
            outFmt.width = prm.width;
            outFmt.height = prm.height;
        } else if (spec.name == "rotate") {
            RotateParam prm;
            if (!parseRotate(spec, prm, err)) {
                printf("%-12s parse error: %s\n", test.label, err.c_str());
                ++failures;
                continue;
            }
            if (prm.angle == 90 || prm.angle == 270) {
                outFmt.width = fmt.height;
                outFmt.height = fmt.width;
            }
        }

        // The temporal filter is fed two consecutive frames (index 0 then 1);
        // every other filter only needs one.
        const bool temporal = (spec.name == "hqdn3d");
        const int frames = temporal ? 2 : 1;
        Hqdn3dParam hprm;
        if (temporal && !parseHqdn3d(spec, hprm, err)) {
            printf("%-12s parse error: %s\n", test.label, err.c_str());
            ++failures;
            continue;
        }

        HostFrame cpuOut;
        cpuOut.alloc(outFmt);
        HostFrame cpuPrev;
        if (temporal) cpuPrev.alloc(fmt);
        Frame srcFrame = in.frame();
        Status cpuStatus = Status::Ok;
        for (int i = 0; i < frames; ++i) {
            srcFrame.index = i;
            cpuStatus = temporal
                ? cpu::hqdn3d(srcFrame, cpuOut.frame(), cpuPrev.frame(), i > 0, hprm)
                : runCpu(spec, fmt, srcFrame, cpuOut.frame(), outFmt);
            if (cpuStatus != Status::Ok) break;
        }
        if (cpuStatus != Status::Ok) {
            printf("%-12s cpu reference failed: %s\n", test.label, statusName(cpuStatus));
            ++failures;
            continue;
        }

        bool firstLine = true;
        for (BackendEntry& entry : gBackends) {
            auto chain = std::make_unique<Chain>();
            std::string buildErr;
            const Status bs = chain->build(*entry.backend, specs, fmt, buildErr);
            if (bs != Status::Ok) {
                printf("%-12s %-34s %8s %8s  FAIL (%s)\n", test.label, entry.name.c_str(),
                       "-", "-", buildErr.c_str());
                ++failures;
                continue;
            }
            HostFrame gpuOut;
            gpuOut.alloc(chain->outFormat());
            const auto t0 = std::chrono::steady_clock::now();
            Status ps = Status::Ok;
            for (int i = 0; i < frames; ++i) {
                srcFrame.index = i;
                ps = chain->process(srcFrame, gpuOut.frame());
                if (ps != Status::Ok) break;
            }
            const auto t1 = std::chrono::steady_clock::now();
            const double ms = std::chrono::duration<double, std::milli>(t1 - t0).count();
            if (ps != Status::Ok) {
                printf("%-12s %-34s %8s %8.2f  FAIL (%s)\n", test.label, entry.name.c_str(),
                       "-", ms, statusName(ps));
                ++failures;
                continue;
            }
            int where[4] = { -1, -1, -1, 0 };
            const int diff = maxAbsDiff(cpuOut, gpuOut, where);
            const bool ok = diff >= 0 && diff <= tolerance;
            printf("%-12s %-34s %8d %8.2f  %s\n", firstLine ? test.label : "",
                   entry.name.c_str(), diff, ms, ok ? "ok" : "MISMATCH");
            if (!ok && where[0] >= 0) {
                const int p = where[0], wx = where[1], wy = where[2];
                const Format& f = cpuOut.format();
                const uint8_t* rc = cpuOut.frame().plane[p].ptr + static_cast<size_t>(wy) * cpuOut.frame().plane[p].pitch;
                const uint8_t* rg = gpuOut.frame().plane[p].ptr + static_cast<size_t>(wy) * gpuOut.frame().plane[p].pitch;
                printf("%-12s   differing pixels: %d\n", "", where[3]);
                // The source can have different dimensions (rotate), so it is
                // only read when the coordinate is inside the source plane.
                const Plane& ip = in.frame().plane[p];
                const bool srcVisible = wx < ip.width && wy < ip.height;
                const int srcPixel = srcVisible ? static_cast<int>(
                    f.pixelBytes() == 1
                        ? ip.ptr[static_cast<size_t>(wy) * ip.pitch + wx]
                        : reinterpret_cast<const uint16_t*>(
                              ip.ptr + static_cast<size_t>(wy) * ip.pitch)[wx])
                    : -1;
                const int cpuPixel = f.pixelBytes() == 1
                    ? rc[wx]
                    : reinterpret_cast<const uint16_t*>(rc)[wx];
                const int gpuPixel = f.pixelBytes() == 1
                    ? rg[wx]
                    : reinterpret_cast<const uint16_t*>(rg)[wx];
                printf("%-12s   worst pixel: plane %d at (%d,%d)  src=%d cpu=%d gpu=%d\n", "",
                       p, wx, wy, srcPixel, cpuPixel, gpuPixel);
            }
            firstLine = false;
            if (!ok) ++failures;
        }
    }
    return 0;
}

} // namespace

uint8_t* planeRow(HostFrame& host, int p, int y) {
    return host.frame().plane[p].ptr + static_cast<size_t>(y) * host.frame().plane[p].pitch;
}

void fillPlaneConst(HostFrame& host, int p, int value) {
    const Format& f = host.format();
    const int w = f.planeWidth(p);
    const int h = f.planeHeight(p);
    for (int y = 0; y < h; ++y) {
        std::memset(planeRow(host, p, y), value, static_cast<size_t>(w) * f.pixelBytes());
    }
}

int readPixel(const HostFrame& host, int p, int x, int y) {
    const Format& f = host.format();
    const uint8_t* row = host.frame().plane[p].ptr
        + static_cast<size_t>(y) * host.frame().plane[p].pitch;
    return f.pixelBytes() == 1 ? row[x] : reinterpret_cast<const uint16_t*>(row)[x];
}

// ------- absolute correctness probes ------------------------------------
// A CPU-vs-GPU comparison cannot see an error the reference shares (the
// colorspace matrix scaling bug was of that kind), so the filters are also
// checked against results that are known without any reference: a flat frame
// has to survive every denoiser untouched, and identity settings have to
// return the input bit exact.
struct IdentityCase {
    const char* chain;
    int tolerance;
    bool flat;
};

int probeIdentity(BackendEntry& entry) {
    static const IdentityCase kCases[] = {
        { "--vpp-knn radius=2 strength=0.3", 1, true },
        { "--vpp-nlmeans radius=2 strength=0.3", 1, true },
        { "--vpp-hqdn3d spatial=6 temporal=9", 1, true },
        { "--vpp-sbmorph radius=3 thresh=20", 1, true },
        { "--vpp-deband range=32 thre=16", 1, true },
        { "--vpp-smooth strength=30", 1, true },
        { "--vpp-unsharp strength=1.5 threshold=0", 1, true },
        { "--vpp-delogo x=8 y=8 w=32 h=32", 1, true },
        { "--vpp-tweak", 1, false },
        { "--vpp-level", 1, false },
        { "--vpp-rotate 90 --vpp-rotate 270", 1, false },
    };

    Format fmt;
    fmt.width = 64;
    fmt.height = 64;
    fmt.bitdepth = 8;
    fmt.subX = 1;
    fmt.subY = 1;
    fmt.planes = 3;

    HostFrame pattern;
    pattern.alloc(fmt);
    fillPattern(pattern);
    HostFrame flat;
    flat.alloc(fmt);
    fillPlaneConst(flat, 0, 96);
    fillPlaneConst(flat, 1, 140);
    fillPlaneConst(flat, 2, 110);

    const int count = static_cast<int>(sizeof(kCases) / sizeof(kCases[0]));
    int failures = 0;
    for (int i = 0; i < count; ++i) {
        const IdentityCase& c = kCases[i];
        std::vector<FilterSpec> specs;
        std::string err;
        if (!parseFilterChain(c.chain, specs, err)) {
            printf("%-12s %-34s %8s %8s  FAIL\n", c.flat ? "p flat" : "p keep",
                   entry.name.c_str(), "-", "-");
            ++failures;
            continue;
        }
        Chain chain;
        if (chain.build(*entry.backend, specs, fmt, err) != Status::Ok) {
            printf("%-12s %-34s %8s %8s  BUILD (%s)\n", c.flat ? "p flat" : "p keep",
                   entry.name.c_str(), "-", "-", err.c_str());
            ++failures;
            continue;
        }
        const HostFrame& in = c.flat ? flat : pattern;
        HostFrame out;
        out.alloc(chain.outFormat());
        Frame src = in.frame();
        const Status st = chain.process(src, out.frame());
        int where[4] = { -1, -1, -1, 0 };
        const int diff = st == Status::Ok ? maxAbsDiff(in, out, where) : 9999;
        const bool ok = diff >= 0 && diff <= c.tolerance;
        printf("%-12s %-34s %8d %8d  %s\n", c.flat ? "p flat" : "p keep",
               entry.name.c_str(), diff, c.tolerance, ok ? "ok" : "MISMATCH");
        if (!ok) {
            printf("    %s\n", c.chain);
            ++failures;
        }
    }

    // A tone curve changes the level but has to keep a flat frame flat.
    {
        std::vector<FilterSpec> specs;
        std::string err;
        if (parseFilterChain("--vpp-curves preset=lighter all=1.0 --vpp-contrast contrast=1.5",
                             specs, err)) {
            Chain chain;
            if (chain.build(*entry.backend, specs, fmt, err) == Status::Ok) {
                HostFrame out;
                out.alloc(chain.outFormat());
                Frame src = flat.frame();
                int spread = 255;
                if (chain.process(src, out.frame()) == Status::Ok) {
                    spread = 0;
                    for (int p = 0; p < fmt.planes; ++p) {
                        int lo = 255;
                        int hi = 0;
                        for (int y = 0; y < fmt.planeHeight(p); ++y) {
                            const uint8_t* row = out.frame().plane[p].ptr
                                + static_cast<size_t>(y) * out.frame().plane[p].pitch;
                            for (int x = 0; x < fmt.planeWidth(p); ++x) {
                                if (row[x] < lo) lo = row[x];
                                if (row[x] > hi) hi = row[x];
                            }
                        }
                        if (hi - lo > spread) spread = hi - lo;
                    }
                }
                const bool ok = spread == 0;
                printf("%-12s %-34s %8d %8d  %s\n", "p curve", entry.name.c_str(), spread, 0,
                       ok ? "ok" : "MISMATCH");
                if (!ok) ++failures;
            }
        }
    }
    return failures;
}

// ------- colorspace: known value probes -------------------------------

// The transform has known answers: 16 -> 0 and 235 -> 255 for limited -> full,
// and neutral chroma stays neutral. A pure matrix change must not move luma.
int probeColorspace(BackendEntry& entry) {
    Format fmt;
    fmt.width = 64;
    fmt.height = 64;
    fmt.bitdepth = 8;
    fmt.subX = 1;
    fmt.subY = 1;
    fmt.planes = 3;

    struct Case {
        const char* label;
        const char* args;
        int in;
        int outY;
        int outC;
    };
    const Case cases[] = {
        { "cs identity", "matrix=bt709 range=limited", 128, 128, 128 },
        { "cs identity", "matrix=bt709 range=limited", 16, 16, 128 },
        { "cs lim->full", "matrix=bt709 range=full", 16, 0, 128 },
        { "cs lim->full", "matrix=bt709 range=full", 235, 255, 128 },
        { "cs full->lim", "matrix=bt709 srcrange=full range=limited", 0, 16, 128 },
        { "cs full->lim", "matrix=bt709 srcrange=full range=limited", 255, 235, 128 },
        { "cs 601->709", "matrix=bt709 srcmatrix=bt601", 128, 128, 128 },
    };

    const int count = static_cast<int>(sizeof(cases) / sizeof(cases[0]));
    int failures = 0;
    for (int i = 0; i < count; ++i) {
        const Case& c = cases[i];
        std::vector<FilterSpec> specs;
        std::string err;
        const std::string cmd = std::string("--vpp-colorspace ") + c.args;
        if (!parseFilterChain(cmd, specs, err)) {
            printf("%-12s %-34s %8s %8s  FAIL (%s)\n", c.label, entry.name.c_str(), "-", "-",
                   err.c_str());
            ++failures;
            continue;
        }
        Chain chain;
        if (chain.build(*entry.backend, specs, fmt, err) != Status::Ok) {
            printf("%-12s %-34s %8s %8s  FAIL (%s)\n", c.label, entry.name.c_str(), "-", "-",
                   err.c_str());
            ++failures;
            continue;
        }
        HostFrame src;
        src.alloc(fmt);
        fillPlaneConst(src, 0, c.in);
        fillPlaneConst(src, 1, 128);
        fillPlaneConst(src, 2, 128);
        HostFrame out;
        out.alloc(chain.outFormat());
        Frame in = src.frame();
        const Status st = chain.process(in, out.frame());
        int gotY = -1, gotU = -1, gotV = -1;
        if (st == Status::Ok) {
            gotY = readPixel(out, 0, 8, 8);
            gotU = readPixel(out, 1, 4, 4);
            gotV = readPixel(out, 2, 4, 4);
        }
        const int dy = st == Status::Ok ? std::abs(gotY - c.outY) : 999;
        const int du = st == Status::Ok ? std::abs(gotU - c.outC) : 999;
        const int dv = st == Status::Ok ? std::abs(gotV - c.outC) : 999;
        const int worst = std::max(dy, std::max(du, dv));
        const bool ok = worst <= 1;
        printf("%-12s %-34s %8d %8s  %s\n", c.label, entry.name.c_str(), worst, "-",
               ok ? "ok" : "MISMATCH");
        if (!ok) {
            printf("    in y=%d expected y=%d u=%d v=%d, got y=%d u=%d v=%d\n", c.in, c.outY,
                   c.outC, c.outC, gotY, gotU, gotV);
            ++failures;
        }
    }
    return failures;
}
// The temporal stage of --vpp-hqdn3d has to actually blend frames: with
// spatial=0 the second frame must differ from a temporal=0 run.
int probeTemporal(BackendEntry& entry) {
    Format fmt;
    fmt.width = 64;
    fmt.height = 64;
    fmt.bitdepth = 8;
    fmt.subX = 1;
    fmt.subY = 1;
    fmt.planes = 3;

    std::vector<FilterSpec> withSpec;
    std::vector<FilterSpec> withoutSpec;
    std::string err;
    if (!parseFilterChain("--vpp-hqdn3d spatial=0 temporal=10", withSpec, err)
        || !parseFilterChain("--vpp-hqdn3d spatial=0 temporal=0", withoutSpec, err)) {
        printf("%-12s probe parse error: %s\n", "hqdn3d tm", err.c_str());
        return 1;
    }

    Chain withT;
    Chain withoutT;
    if (withT.build(*entry.backend, withSpec, fmt, err) != Status::Ok
        || withoutT.build(*entry.backend, withoutSpec, fmt, err) != Status::Ok) {
        printf("%-12s %-34s %8s %8s  FAIL (%s)\n", "hqdn3d tm", entry.name.c_str(), "-", "-",
               err.c_str());
        return 1;
    }

    HostFrame f0;
    f0.alloc(fmt);
    fillPattern(f0);
    HostFrame f1;
    f1.alloc(fmt);
    fillPattern(f1);
    // The second frame has to differ, otherwise a temporal blend is invisible.
    for (int p = 0; p < fmt.planes; ++p) {
        const Plane& pl = f1.frame().plane[p];
        for (int y = 0; y < pl.height; ++y) {
            uint8_t* row = pl.ptr + static_cast<size_t>(y) * pl.pitch;
            for (int x = 0; x < pl.width; ++x) {
                const int v = row[x] + 24;
                row[x] = static_cast<uint8_t>(v > 255 ? 255 : v);
            }
        }
    }

    HostFrame outT;
    HostFrame outS;
    outT.alloc(withT.outFormat());
    outS.alloc(withoutT.outFormat());
    for (int i = 0; i < 2; ++i) {
        Frame src = (i == 0) ? f0.frame() : f1.frame();
        src.index = i;
        if (withT.process(src, outT.frame()) != Status::Ok
            || withoutT.process(src, outS.frame()) != Status::Ok) {
            printf("%-12s %-34s %8s %8s  FAIL (process)\n", "hqdn3d tm", entry.name.c_str(),
                   "-", "-");
            return 1;
        }
    }

    int where[4] = { -1, -1, -1, 0 };
    const int diff = maxAbsDiff(outS, outT, where);
    const bool temporalOk = diff > 0;
    printf("%-12s %-34s %8d %8s  %s\n", "hqdn3d tm", entry.name.c_str(), diff, "-",
           temporalOk ? "ok" : "MISMATCH");

    // Asking for the same frame twice has to return the same pixels.
    HostFrame repeat;
    repeat.alloc(withT.outFormat());
    Frame again = f1.frame();
    again.index = 1;
    int failures = temporalOk ? 0 : 1;
    int rep = -1;
    if (withT.process(again, repeat.frame()) != Status::Ok) {
        ++failures;
    } else {
        rep = maxAbsDiff(outT, repeat, where);
        if (rep != 0) ++failures;
    }
    printf("%-12s %-34s %8d %8s  %s\n", "hqdn3d rep", entry.name.c_str(), rep, "-",
           rep == 0 ? "ok" : "MISMATCH");
    return failures;
}
int main(int argc, char** argv) {
    (void)argc;
    (void)argv;

    printf("AviSynthVPPFilters self test\n");

#if defined(VPP_HAVE_OPENCL)
    {
        BackendEntry e;
        e.name = "OpenCL";
        e.backend = createOpenCLBackend(0, e.error);
        if (e.backend) {
            e.name = std::string("OpenCL/") + e.backend->deviceDescription();
            printf("  %s\n", e.name.c_str());
            gBackends.push_back(std::move(e));
        } else {
            printf("  OpenCL unavailable: %s\n", e.error.c_str());
        }
    }
#endif
#if defined(VPP_HAVE_CUDA)
    {
        BackendEntry e;
        e.name = "CUDA";
        e.backend = createCUDABackend(0, e.error);
        if (e.backend) {
            e.name = std::string("CUDA/") + e.backend->deviceDescription();
            printf("  %s\n", e.name.c_str());
            gBackends.push_back(std::move(e));
        } else {
            printf("  CUDA unavailable: %s\n", e.error.c_str());
        }
    }
#endif

    if (gBackends.empty()) {
        printf("\nNo GPU backend available; only the CPU reference was exercised.\n");
        return 2;
    }

    int failures = 0;
    for (BackendEntry& entry : gBackends) {
        failures += probeIdentity(entry);
        failures += probeColorspace(entry);
        failures += probeTemporal(entry);
    }
    for (const TestFormat& tf : kFormats) {
        runFormat(tf, failures);
    }

    printf("\n%s (%d failure(s))\n", failures == 0 ? "PASSED" : "FAILED", failures);
    return failures == 0 ? 0 : 1;
}
