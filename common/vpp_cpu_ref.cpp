#include "vpp_cpu_ref.h"

#include <cmath>
#include <vector>

#include "vpp_math.h"

namespace vpp {
namespace cpu {
namespace {

// Pitch expressed in pixels rather than bytes. Derived from T so that 8 bit
// and >8 bit planes are both handled correctly.
template <typename T>
inline int pxs(const Plane& p) { return p.pitch / static_cast<int>(sizeof(T)); }

inline int clampi(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }

template <typename T>
inline float load(const Plane& p, int x, int y) {
    return static_cast<float>(reinterpret_cast<const T*>(p.ptr)[y * pxs<T>(p) + x]);
}

// ---------------------------------------------------------------- resize
template <typename T>
void resizePlane(const Plane& s, const Plane& d, bool cubic, float b, float c, float maxv) {
    const int sw = s.width, sh = s.height;
    const int dw = d.width, dh = d.height;
    const float scaleX = static_cast<float>(sw) / static_cast<float>(dw);
    const float scaleY = static_cast<float>(sh) / static_cast<float>(dh);

    std::vector<float> tmp(static_cast<size_t>(dw) * static_cast<size_t>(sh), 0.0f);

    for (int y = 0; y < sh; ++y) {
        for (int x = 0; x < dw; ++x) {
            const float sx = (static_cast<float>(x) + 0.5f) * scaleX - 0.5f;
            float v;
            if (cubic) {
                const int x0 = static_cast<int>(std::floor(sx)) - 1;
                float sum = 0.0f, wsum = 0.0f;
                for (int k = 0; k < 4; ++k) {
                    const int xi = clampi(x0 + k, 0, sw - 1);
                    const float w = vpp_cubic_weight(sx - static_cast<float>(x0 + k), b, c);
                    sum += w * load<T>(s, xi, y);
                    wsum += w;
                }
                v = wsum != 0.0f ? sum / wsum : sum;
            } else {
                const int x0 = static_cast<int>(std::floor(sx));
                const float f = sx - static_cast<float>(x0);
                const float a = load<T>(s, clampi(x0, 0, sw - 1), y);
                const float bb = load<T>(s, clampi(x0 + 1, 0, sw - 1), y);
                v = vpp_lerp(a, bb, f);
            }
            tmp[static_cast<size_t>(y) * dw + x] = static_cast<float>(vpp_round_clamp(v, maxv));
        }
    }

    const int dpitch = pxs<T>(d);
    T* dp = reinterpret_cast<T*>(d.ptr);
    for (int y = 0; y < dh; ++y) {
        const float sy = (static_cast<float>(y) + 0.5f) * scaleY - 0.5f;
        for (int x = 0; x < dw; ++x) {
            float v;
            if (cubic) {
                const int y0 = static_cast<int>(std::floor(sy)) - 1;
                float sum = 0.0f, wsum = 0.0f;
                for (int k = 0; k < 4; ++k) {
                    const int yi = clampi(y0 + k, 0, sh - 1);
                    const float w = vpp_cubic_weight(sy - static_cast<float>(y0 + k), b, c);
                    sum += w * tmp[static_cast<size_t>(yi) * dw + x];
                    wsum += w;
                }
                v = wsum != 0.0f ? sum / wsum : sum;
            } else {
                const int y0 = static_cast<int>(std::floor(sy));
                const float f = sy - static_cast<float>(y0);
                const float a = tmp[static_cast<size_t>(clampi(y0, 0, sh - 1)) * dw + x];
                const float bb = tmp[static_cast<size_t>(clampi(y0 + 1, 0, sh - 1)) * dw + x];
                v = vpp_lerp(a, bb, f);
            }
            dp[y * dpitch + x] = static_cast<T>(vpp_round_clamp(v, maxv));
        }
    }
}

// ---------------------------------------------------------------- deband
template <typename T>
void debandPlane(const Plane& s, const Plane& d, int r, float thre, float dither,
                 unsigned int seed, float maxv) {
    const int w = s.width, h = s.height;
    const int ws = pxs<T>(s), wd = pxs<T>(d);
    const T* sp = reinterpret_cast<const T*>(s.ptr);
    T* dp = reinterpret_cast<T*>(d.ptr);

    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const float p = static_cast<float>(sp[y * ws + x]);
            float sum = 0.0f;
            int cnt = 0;
            for (int dy = -r; dy <= r; ++dy) {
                const int yy = clampi(y + dy, 0, h - 1);
                for (int dx = -r; dx <= r; ++dx) {
                    const int xx = clampi(x + dx, 0, w - 1);
                    const float v = static_cast<float>(sp[yy * ws + xx]);
                    if (std::fabs(v - p) <= thre) {
                        sum += v;
                        ++cnt;
                    }
                }
            }
            float v = cnt > 0 ? sum / static_cast<float>(cnt) : p;
            // Dither hides the banding of the smoothed areas; a pixel the filter
            // did not touch (uniform neighbourhood, same value) stays clean.
            const int full = (2 * r + 1) * (2 * r + 1);
            if (dither > 0.0f && (cnt < full || std::fabs(v - p) >= 0.5f)) {
                v += (vpp_noise01(x, y, seed) - 0.5f) * dither;
            }
            dp[y * wd + x] = static_cast<T>(vpp_round_clamp(v, maxv));
        }
    }
}

// ---------------------------------------------------------------- smooth
template <typename T>
void smoothPlane(const Plane& s, const Plane& d, float weight, float maxv) {
    const int w = s.width, h = s.height;
    const int ws = pxs<T>(s), wd = pxs<T>(d);
    const T* sp = reinterpret_cast<const T*>(s.ptr);
    T* dp = reinterpret_cast<T*>(d.ptr);

    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const float p = static_cast<float>(sp[y * ws + x]);
            float sum = 0.0f;
            for (int dy = -1; dy <= 1; ++dy) {
                const int yy = clampi(y + dy, 0, h - 1);
                for (int dx = -1; dx <= 1; ++dx) {
                    const int xx = clampi(x + dx, 0, w - 1);
                    sum += static_cast<float>(sp[yy * ws + xx]);
                }
            }
            const float mean = sum / 9.0f;
            dp[y * wd + x] = static_cast<T>(vpp_round_clamp(vpp_smooth_mix(p, mean, weight), maxv));
        }
    }
}

// ---------------------------------------------------------------- tweak
template <typename T>
void tweakLumaPlane(const Plane& s, const Plane& d, const TweakParam& prm,
                    float bright, float mid, float invGamma, float maxv) {
    const int w = s.width, h = s.height;
    const int ws = pxs<T>(s), wd = pxs<T>(d);
    const T* sp = reinterpret_cast<const T*>(s.ptr);
    T* dp = reinterpret_cast<T*>(d.ptr);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const float v = vpp_tweak_luma(static_cast<float>(sp[y * ws + x]), bright,
                                           static_cast<float>(prm.cont), mid, invGamma, maxv);
            dp[y * wd + x] = static_cast<T>(vpp_round_clamp(v, maxv));
        }
    }
}

template <typename T>
void tweakChromaPlane(const Plane& s, const Plane& d, float mid, float sat, float maxv) {
    const int w = s.width, h = s.height;
    const int ws = pxs<T>(s), wd = pxs<T>(d);
    const T* sp = reinterpret_cast<const T*>(s.ptr);
    T* dp = reinterpret_cast<T*>(d.ptr);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const float v = vpp_tweak_chroma(static_cast<float>(sp[y * ws + x]), mid, sat);
            dp[y * wd + x] = static_cast<T>(vpp_round_clamp(v, maxv));
        }
    }
}

// ---------------------------------------------------------------- unsharp
template <typename T>
void unsharpPlane(const Plane& s, const Plane& d, int radius, float strength,
                  float threshold, float maxv) {
    const int w = s.width, h = s.height;
    const int ws = pxs<T>(s), wd = pxs<T>(d);
    const T* sp = reinterpret_cast<const T*>(s.ptr);
    T* dp = reinterpret_cast<T*>(d.ptr);
    const int count = (2 * radius + 1) * (2 * radius + 1);

    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const int p = static_cast<int>(sp[y * ws + x]);
            int sum = 0;
            for (int dy = -radius; dy <= radius; ++dy) {
                const int yy = clampi(y + dy, 0, h - 1);
                for (int dx = -radius; dx <= radius; ++dx) {
                    const int xx = clampi(x + dx, 0, w - 1);
                    sum += static_cast<int>(sp[yy * ws + xx]);
                }
            }
            dp[y * wd + x] = static_cast<T>(vpp_round_clamp(
                vpp_unsharp_apply(p, sum, count, strength, threshold), maxv));
        }
    }
}

// ------------------------------------------------------------- edgelevel
template <typename T>
void edgelevelPlane(const Plane& s, const Plane& d, float strength, float threshold, float maxv) {
    const int w = s.width, h = s.height;
    const int ws = pxs<T>(s), wd = pxs<T>(d);
    const T* sp = reinterpret_cast<const T*>(s.ptr);
    T* dp = reinterpret_cast<T*>(d.ptr);

    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const float p = static_cast<float>(sp[y * ws + x]);
            float sum = 0.0f;
            for (int dy = -1; dy <= 1; ++dy) {
                const int yy = clampi(y + dy, 0, h - 1);
                for (int dx = -1; dx <= 1; ++dx) {
                    const int xx = clampi(x + dx, 0, w - 1);
                    sum += static_cast<float>(sp[yy * ws + xx]);
                }
            }
            const float mean = sum / 9.0f;
            dp[y * wd + x] = static_cast<T>(vpp_round_clamp(
                vpp_edgelevel_apply(p, mean, strength, threshold), maxv));
        }
    }
}

// ---------------------------------------------------------------- level
template <typename T>
void levelPlane(const Plane& s, const Plane& d, float black, float white, float invGamma,
                float level, float maxv) {
    const int w = s.width, h = s.height;
    const int ws = pxs<T>(s), wd = pxs<T>(d);
    const T* sp = reinterpret_cast<const T*>(s.ptr);
    T* dp = reinterpret_cast<T*>(d.ptr);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const float v = vpp_level_apply(static_cast<float>(sp[y * ws + x]), black, white,
                                            invGamma, level, maxv);
            dp[y * wd + x] = static_cast<T>(vpp_round_clamp(v, maxv));
        }
    }
}

// -------------------------------------------------------------- contrast
template <typename T>
void contrastPlane(const Plane& s, const Plane& d, float contrast, int adaptive, float mid,
                   float maxv) {
    const int w = s.width, h = s.height;
    const int ws = pxs<T>(s), wd = pxs<T>(d);
    const T* sp = reinterpret_cast<const T*>(s.ptr);
    T* dp = reinterpret_cast<T*>(d.ptr);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const float p = static_cast<float>(sp[y * ws + x]);
            float mean = p;
            if (adaptive != 0) {
                float sum = 0.0f;
                for (int dy = -1; dy <= 1; ++dy) {
                    const int yy = clampi(y + dy, 0, h - 1);
                    for (int dx = -1; dx <= 1; ++dx) {
                        sum += static_cast<float>(sp[yy * ws + clampi(x + dx, 0, w - 1)]);
                    }
                }
                mean = sum / 9.0f;
            }
            dp[y * wd + x] = static_cast<T>(vpp_round_clamp(
                vpp_contrast_apply(p, mean, contrast, adaptive, mid), maxv));
        }
    }
}

// ---------------------------------------------------------------- shadow
template <typename T>
void shadowPlane(const Plane& s, const Plane& d, float gain, float threshold, float maxv) {
    const int w = s.width, h = s.height;
    const int ws = pxs<T>(s), wd = pxs<T>(d);
    const T* sp = reinterpret_cast<const T*>(s.ptr);
    T* dp = reinterpret_cast<T*>(d.ptr);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const float p = static_cast<float>(sp[y * ws + x]);
            float sum = 0.0f;
            for (int dy = -1; dy <= 1; ++dy) {
                const int yy = clampi(y + dy, 0, h - 1);
                for (int dx = -1; dx <= 1; ++dx) {
                    sum += static_cast<float>(sp[yy * ws + clampi(x + dx, 0, w - 1)]);
                }
            }
            dp[y * wd + x] = static_cast<T>(vpp_round_clamp(
                vpp_shadow_apply(p, sum / 9.0f, gain, threshold, maxv), maxv));
        }
    }
}

// ---------------------------------------------------------------- rotate
template <typename T>
void rotatePlane(const Plane& s, const Plane& d, int angle) {
    const int sw = s.width, sh = s.height;
    const int dw = d.width, dh = d.height;
    const int ws = pxs<T>(s), wd = pxs<T>(d);
    const T* sp = reinterpret_cast<const T*>(s.ptr);
    T* dp = reinterpret_cast<T*>(d.ptr);
    for (int y = 0; y < dh; ++y) {
        for (int x = 0; x < dw; ++x) {
            int sx = x, sy = y;
            if (angle == 90) { sx = y; sy = dw - 1 - x; }
            else if (angle == 180) { sx = sw - 1 - x; sy = sh - 1 - y; }
            else if (angle == 270) { sx = sw - 1 - y; sy = x; }
            dp[y * wd + x] = sp[sy * ws + sx];
        }
    }
}

// The tonal filters only touch luma, so the chroma planes have to be passed
// through unchanged.
// ---------------------------------------------------------------- knn
template <typename T>
void knnPlane(const Plane& s, const Plane& d, int radius, int k, int maxd, float lerp,
              int dither, float maxv) {
    const int w = s.width, h = s.height;
    const int ws = pxs<T>(s), wd = pxs<T>(d);
    const T* sp = reinterpret_cast<const T*>(s.ptr);
    T* dp = reinterpret_cast<T*>(d.ptr);

    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const int p = sp[y * ws + x];
            // Smallest difference limit that still covers k neighbours: a
            // binary search over the integer difference range needs no per
            // pixel storage and is exactly reproducible on every backend.
            int lo = 0, hi = maxd;
            while (lo < hi) {
                const int mid = (lo + hi) / 2;
                int cnt = 0;
                for (int dy = -radius; dy <= radius; ++dy) {
                    const int yy = clampi(y + dy, 0, h - 1);
                    for (int dx = -radius; dx <= radius; ++dx) {
                        if (dx == 0 && dy == 0) continue;
                        const int xx = clampi(x + dx, 0, w - 1);
                        const int diff = sp[yy * ws + xx] - p;
                        if ((diff < 0 ? -diff : diff) <= mid) ++cnt;
                    }
                }
                if (cnt >= k) hi = mid; else lo = mid + 1;
            }
            int sum = 0, cnt = 0;
            for (int dy = -radius; dy <= radius; ++dy) {
                const int yy = clampi(y + dy, 0, h - 1);
                for (int dx = -radius; dx <= radius; ++dx) {
                    if (dx == 0 && dy == 0) continue;
                    const int xx = clampi(x + dx, 0, w - 1);
                    const int diff = sp[yy * ws + xx] - p;
                    if ((diff < 0 ? -diff : diff) <= lo) {
                        sum += sp[yy * ws + xx];
                        ++cnt;
                    }
                }
            }
            const float avg = static_cast<float>(sum + p) / static_cast<float>(cnt + 1);
            const float v = vpp_denoise_blend(static_cast<float>(p), avg, lerp, x, y, dither);
            dp[y * wd + x] = static_cast<T>(vpp_round_clamp(v, maxv));
        }
    }
}

// ------------------------------------------------------------ nlmeans
template <typename T>
void nlmeansPlane(const Plane& s, const Plane& d, int radius, float sigma, float threNorm,
                  float lerp, int dither, float maxv) {
    const int w = s.width, h = s.height;
    const int ws = pxs<T>(s), wd = pxs<T>(d);
    const T* sp = reinterpret_cast<const T*>(s.ptr);
    T* dp = reinterpret_cast<T*>(d.ptr);
    const float invMax = 1.0f / maxv;

    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const float p = static_cast<float>(sp[y * ws + x]);
            float wsum = 1.0f, vsum = p;
            for (int dy = -radius; dy <= radius; ++dy) {
                const int yy = clampi(y + dy, 0, h - 1);
                for (int dx = -radius; dx <= radius; ++dx) {
                    if (dx == 0 && dy == 0) continue;
                    const int xx = clampi(x + dx, 0, w - 1);
                    const float n = static_cast<float>(sp[yy * ws + xx]);
                    const float g = vpp_nlmeans_weight(n - p, sigma, invMax, threNorm);
                    wsum += g;
                    vsum += g * n;
                }
            }
            const float avg = vsum / wsum;
            const float v = vpp_denoise_blend(p, avg, lerp, x, y, dither);
            dp[y * wd + x] = static_cast<T>(vpp_round_clamp(v, maxv));
        }
    }
}
// ------------------------------------------------------------ colorspace
template <typename T>
void colorspaceFrame(const Frame& s, Frame& d, const ColorSpaceCoeff& c, float maxv) {
    const int w = s.plane[0].width, h = s.plane[0].height;
    const int wy = pxs<T>(s.plane[0]), wd = pxs<T>(d.plane[0]);
    const T* sy = reinterpret_cast<const T*>(s.plane[0].ptr);
    T* dy = reinterpret_cast<T*>(d.plane[0].ptr);
    const int subX = s.fmt.subX, subY = s.fmt.subY;
    const bool hasC = s.planes > 1;
    const T* su = hasC ? reinterpret_cast<const T*>(s.plane[1].ptr) : nullptr;
    const T* sv = hasC ? reinterpret_cast<const T*>(s.plane[2].ptr) : nullptr;
    const int wu = hasC ? pxs<T>(s.plane[1]) : 0;
    const float neutral = maxv * (128.0f / 255.0f);

    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const float yy = static_cast<float>(sy[y * wy + x]);
            const int cx = x >> subX, cy = y >> subY;
            const float u = hasC ? static_cast<float>(su[cy * wu + cx]) : neutral;
            const float v = hasC ? static_cast<float>(sv[cy * wu + cx]) : neutral;
            const float r = vpp_colorspace_mix(yy, u, v, static_cast<float>(c.m[0]),
                                               static_cast<float>(c.m[1]),
                                               static_cast<float>(c.m[2]),
                                               static_cast<float>(c.off[0]));
            dy[y * wd + x] = static_cast<T>(vpp_round_clamp(r, maxv));
        }
    }

    if (!hasC) return;
    const int cw = s.plane[1].width, ch = s.plane[1].height;
    const int wdu = pxs<T>(d.plane[1]), wdv = pxs<T>(d.plane[2]);
    T* du = reinterpret_cast<T*>(d.plane[1].ptr);
    T* dv = reinterpret_cast<T*>(d.plane[2].ptr);
    for (int y = 0; y < ch; ++y) {
        for (int x = 0; x < cw; ++x) {
            const float yy = static_cast<float>(sy[(y << subY) * wy + (x << subX)]);
            const float u = static_cast<float>(su[y * wu + x]);
            const float v = static_cast<float>(sv[y * wu + x]);
            const float nu = vpp_colorspace_mix(yy, u, v, static_cast<float>(c.m[3]),
                                                static_cast<float>(c.m[4]),
                                                static_cast<float>(c.m[5]),
                                                static_cast<float>(c.off[1]));
            const float nv = vpp_colorspace_mix(yy, u, v, static_cast<float>(c.m[6]),
                                                static_cast<float>(c.m[7]),
                                                static_cast<float>(c.m[8]),
                                                static_cast<float>(c.off[2]));
            du[y * wdu + x] = static_cast<T>(vpp_round_clamp(nu, maxv));
            dv[y * wdv + x] = static_cast<T>(vpp_round_clamp(nv, maxv));
        }
    }
}
// ---------------------------------------------------------------- curves
template <typename T>
void curvesPlane(const Plane& s, const Plane& d, int preset, float amount, float maxv) {
    const int w = s.width, h = s.height;
    const int ws = pxs<T>(s), wd = pxs<T>(d);
    const T* sp = reinterpret_cast<const T*>(s.ptr);
    T* dp = reinterpret_cast<T*>(d.ptr);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const float v = vpp_curves_apply(static_cast<float>(sp[y * ws + x]), maxv, preset,
                                             amount);
            dp[y * wd + x] = static_cast<T>(vpp_round_clamp(v, maxv));
        }
    }
}

// -------------------------------------------------------------- sbmorph
template <typename T>
void sbmorphPlane(const Plane& s, const Plane& d, int r, float thresh, float maxv) {
    const int w = s.width, h = s.height;
    const int ws = pxs<T>(s), wd = pxs<T>(d);
    const T* sp = reinterpret_cast<const T*>(s.ptr);
    T* dp = reinterpret_cast<T*>(d.ptr);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const float p = static_cast<float>(sp[y * ws + x]);
            float sum = 0.0f, lo = 1e30f, hi = -1e30f;
            int cnt = 0;
            for (int dy = -r; dy <= r; ++dy) {
                const int yy = clampi(y + dy, 0, h - 1);
                for (int dx = -r; dx <= r; ++dx) {
                    const int xx = clampi(x + dx, 0, w - 1);
                    const float v = static_cast<float>(sp[yy * ws + xx]);
                    sum += v;
                    if (v < lo) lo = v;
                    if (v > hi) hi = v;
                    ++cnt;
                }
            }
            const float mean = sum / static_cast<float>(cnt);
            dp[y * wd + x] = static_cast<T>(vpp_round_clamp(
                vpp_sbmorph_apply(p, mean, lo, hi, thresh), maxv));
        }
    }
}

// --------------------------------------------------------------- delogo
template <typename T>
void delogoPlane(const Plane& s, const Plane& d, const DelogoParam& prm, float maxv) {
    const int w = s.width, h = s.height;
    const int ws = pxs<T>(s), wd = pxs<T>(d);
    const T* sp = reinterpret_cast<const T*>(s.ptr);
    T* dp = reinterpret_cast<T*>(d.ptr);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            if (x < prm.x || x >= prm.x + prm.w || y < prm.y || y >= prm.y + prm.h) {
                dp[y * wd + x] = sp[y * ws + x];
                continue;
            }
            const int lx = clampi(prm.x - 1, 0, w - 1);
            const int rx = clampi(prm.x + prm.w, 0, w - 1);
            const int ty = clampi(prm.y - 1, 0, h - 1);
            const int by = clampi(prm.y + prm.h, 0, h - 1);
            const float v = vpp_delogo_apply(
                static_cast<float>(sp[y * ws + lx]), static_cast<float>(sp[y * ws + rx]),
                static_cast<float>(sp[ty * ws + x]), static_cast<float>(sp[by * ws + x]),
                x - prm.x, y - prm.y, prm.w, prm.h);
            dp[y * wd + x] = static_cast<T>(vpp_round_clamp(v, maxv));
        }
    }
}
// --------------------------------------------------------------- hqdn3d
template <typename T>
void hqdn3dPlane(const Plane& s, const Plane& d, const Plane& p, float spatialK, float thre,
                 int useTemporal, float maxv) {
    const int w = s.width, h = s.height;
    const int ws = pxs<T>(s), wd = pxs<T>(d), wp = pxs<T>(p);
    const T* sp = reinterpret_cast<const T*>(s.ptr);
    T* dp = reinterpret_cast<T*>(d.ptr);
    T* pp = reinterpret_cast<T*>(p.ptr);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            float sum = 0.0f;
            for (int dy = -1; dy <= 1; ++dy) {
                const int yy = clampi(y + dy, 0, h - 1);
                for (int dx = -1; dx <= 1; ++dx) {
                    const int xx = clampi(x + dx, 0, w - 1);
                    sum += static_cast<float>(sp[yy * ws + xx]);
                }
            }
            const float cur = static_cast<float>(sp[y * ws + x]);
            const float spatial = cur + (sum / 9.0f - cur) * spatialK;
            const float pv = useTemporal ? static_cast<float>(pp[y * wp + x]) : 0.0f;
            const T v = static_cast<T>(vpp_round_clamp(
                vpp_hqdn3d_temporal(spatial, pv, thre, useTemporal), maxv));
            dp[y * wd + x] = v;
            pp[y * wp + x] = v;
        }
    }
}
void copyPlanes(const Frame& in, Frame& out, int first) {
    const int bpp = in.fmt.pixelBytes();
    for (int p = first; p < in.planes; ++p) {
        copyPlane(out.plane[p].ptr, out.plane[p].pitch, in.plane[p].ptr, in.plane[p].pitch,
                  in.plane[p].width * bpp, in.plane[p].height);
    }
}

bool layoutOk(const Frame& in, const Frame& out) {
    return in.valid() && out.valid() && in.planes == out.planes;
}

template <typename Fn>
Status forEachPlane(const Frame& in, Frame& out, Fn fn) {
    for (int p = 0; p < in.planes; ++p) fn(p);
    return Status::Ok;
}

} // namespace

Status resize(const Frame& in, Frame& out, const ResizeParam& prm) {
    if (!layoutOk(in, out)) return Status::InvalidParam;
    const float maxv = static_cast<float>(in.fmt.maxValue());
    const bool cubic = prm.cubic;
    const float b = static_cast<float>(prm.b);
    const float c = static_cast<float>(prm.c);
    const bool wide = in.fmt.bitdepth > 8;
    for (int p = 0; p < in.planes; ++p) {
        if (wide) resizePlane<uint16_t>(in.plane[p], out.plane[p], cubic, b, c, maxv);
        else resizePlane<uint8_t>(in.plane[p], out.plane[p], cubic, b, c, maxv);
    }
    return Status::Ok;
}

Status deband(const Frame& in, Frame& out, const DebandParam& prm) {
    if (!layoutOk(in, out)) return Status::InvalidParam;
    const float maxv = static_cast<float>(in.fmt.maxValue());
    const float scale = maxv / 255.0f;
    const int r = vpp_deband_radius(prm.range);
    const float thre = static_cast<float>(prm.thre) * scale;
    const float dither = static_cast<float>(prm.dither) * scale;
    const unsigned int seed = static_cast<unsigned int>(prm.seed);
    const bool wide = in.fmt.bitdepth > 8;
    for (int p = 0; p < in.planes; ++p) {
        if (wide) debandPlane<uint16_t>(in.plane[p], out.plane[p], r, thre, dither, seed, maxv);
        else debandPlane<uint8_t>(in.plane[p], out.plane[p], r, thre, dither, seed, maxv);
    }
    return Status::Ok;
}

Status smooth(const Frame& in, Frame& out, const SmoothParam& prm) {
    if (!layoutOk(in, out)) return Status::InvalidParam;
    const float maxv = static_cast<float>(in.fmt.maxValue());
    const float weight = static_cast<float>(prm.strength) / 100.0f;
    const bool wide = in.fmt.bitdepth > 8;
    for (int p = 0; p < in.planes; ++p) {
        if (wide) smoothPlane<uint16_t>(in.plane[p], out.plane[p], weight, maxv);
        else smoothPlane<uint8_t>(in.plane[p], out.plane[p], weight, maxv);
    }
    return Status::Ok;
}

Status tweak(const Frame& in, Frame& out, const TweakParam& prm) {
    if (!layoutOk(in, out)) return Status::InvalidParam;
    const float maxv = static_cast<float>(in.fmt.maxValue());
    const float scale = maxv / 255.0f;
    const float mid = maxv * 0.5f;
    const float bright = static_cast<float>(prm.bright) * scale;
    const float invGamma = static_cast<float>(1.0 / prm.gamma);
    const float sat = static_cast<float>(prm.sat);
    const bool wide = in.fmt.bitdepth > 8;
    for (int p = 0; p < in.planes; ++p) {
        if (p == 0) {
            if (wide) tweakLumaPlane<uint16_t>(in.plane[p], out.plane[p], prm, bright, mid, invGamma, maxv);
            else tweakLumaPlane<uint8_t>(in.plane[p], out.plane[p], prm, bright, mid, invGamma, maxv);
        } else {
            if (wide) tweakChromaPlane<uint16_t>(in.plane[p], out.plane[p], mid, sat, maxv);
            else tweakChromaPlane<uint8_t>(in.plane[p], out.plane[p], mid, sat, maxv);
        }
    }
    return Status::Ok;
}

Status unsharp(const Frame& in, Frame& out, const UnsharpParam& prm) {
    if (!layoutOk(in, out)) return Status::InvalidParam;
    const float maxv = static_cast<float>(in.fmt.maxValue());
    const float scale = maxv / 255.0f;
    const float threshold = static_cast<float>(prm.threshold) * scale;
    const bool wide = in.fmt.bitdepth > 8;
    for (int p = 0; p < in.planes; ++p) {
        if (wide) unsharpPlane<uint16_t>(in.plane[p], out.plane[p], prm.radius, static_cast<float>(prm.strength), threshold, maxv);
        else unsharpPlane<uint8_t>(in.plane[p], out.plane[p], prm.radius, static_cast<float>(prm.strength), threshold, maxv);
    }
    return Status::Ok;
}

Status edgelevel(const Frame& in, Frame& out, const EdgelevelParam& prm) {
    if (!layoutOk(in, out)) return Status::InvalidParam;
    const float maxv = static_cast<float>(in.fmt.maxValue());
    const float scale = maxv / 255.0f;
    const float strength = static_cast<float>(prm.strength) / 100.0f;
    const float threshold = static_cast<float>(prm.threshold) * scale;
    const bool wide = in.fmt.bitdepth > 8;
    for (int p = 0; p < in.planes; ++p) {
        if (wide) edgelevelPlane<uint16_t>(in.plane[p], out.plane[p], strength, threshold, maxv);
        else edgelevelPlane<uint8_t>(in.plane[p], out.plane[p], strength, threshold, maxv);
    }
    return Status::Ok;
}

Status level(const Frame& in, Frame& out, const LevelParam& prm) {
    if (!layoutOk(in, out)) return Status::InvalidParam;
    const float maxv = static_cast<float>(in.fmt.maxValue());
    const float black = static_cast<float>(prm.black) * maxv;
    const float white = static_cast<float>(prm.white) * maxv;
    const float invGamma = static_cast<float>(1.0 / prm.gamma);
    const float lv = static_cast<float>(prm.level);
    const bool wide = in.fmt.bitdepth > 8;
    if (wide) levelPlane<uint16_t>(in.plane[0], out.plane[0], black, white, invGamma, lv, maxv);
    else levelPlane<uint8_t>(in.plane[0], out.plane[0], black, white, invGamma, lv, maxv);
    copyPlanes(in, out, 1);
    return Status::Ok;
}

Status contrast(const Frame& in, Frame& out, const ContrastParam& prm) {
    if (!layoutOk(in, out)) return Status::InvalidParam;
    const float maxv = static_cast<float>(in.fmt.maxValue());
    const float mid = maxv * 0.5f;
    const float contrast = static_cast<float>(prm.contrast);
    const bool wide = in.fmt.bitdepth > 8;
    if (wide) contrastPlane<uint16_t>(in.plane[0], out.plane[0], contrast, prm.adaptive, mid, maxv);
    else contrastPlane<uint8_t>(in.plane[0], out.plane[0], contrast, prm.adaptive, mid, maxv);
    copyPlanes(in, out, 1);
    return Status::Ok;
}

Status shadow(const Frame& in, Frame& out, const ShadowParam& prm) {
    if (!layoutOk(in, out)) return Status::InvalidParam;
    const float maxv = static_cast<float>(in.fmt.maxValue());
    const float gain = static_cast<float>(prm.depth) / 200.0f;
    const float threshold = static_cast<float>(prm.threshold) * (maxv / 255.0f);
    const bool wide = in.fmt.bitdepth > 8;
    if (wide) shadowPlane<uint16_t>(in.plane[0], out.plane[0], gain, threshold, maxv);
    else shadowPlane<uint8_t>(in.plane[0], out.plane[0], gain, threshold, maxv);
    copyPlanes(in, out, 1);
    return Status::Ok;
}

Status rotate(const Frame& in, Frame& out, const RotateParam& prm) {
    if (!layoutOk(in, out)) return Status::InvalidParam;
    const bool wide = in.fmt.bitdepth > 8;
    for (int p = 0; p < in.planes; ++p) {
        if (wide) rotatePlane<uint16_t>(in.plane[p], out.plane[p], prm.angle);
        else rotatePlane<uint8_t>(in.plane[p], out.plane[p], prm.angle);
    }
    return Status::Ok;
}

Status hqdn3d(const Frame& in, Frame& out, Frame& prev, bool useTemporal,
              const Hqdn3dParam& prm) {
    if (!layoutOk(in, out) || !layoutOk(in, prev)) return Status::InvalidParam;
    const float maxv = static_cast<float>(in.fmt.maxValue());
    const float spatialK = vpp_hqdn3d_spatial_k(static_cast<float>(prm.spatial));
    const float thre = static_cast<float>(prm.temporal) * (maxv / 255.0f);
    const int useT = useTemporal ? 1 : 0;
    if (in.fmt.bitdepth > 8) {
        hqdn3dPlane<uint16_t>(in.plane[0], out.plane[0], prev.plane[0], spatialK, thre, useT,
                              maxv);
    } else {
        hqdn3dPlane<uint8_t>(in.plane[0], out.plane[0], prev.plane[0], spatialK, thre, useT,
                             maxv);
    }
    copyPlanes(in, out, 1);
    return Status::Ok;
}

Status curves(const Frame& in, Frame& out, const CurvesParam& prm) {
    if (!layoutOk(in, out)) return Status::InvalidParam;
    const float maxv = static_cast<float>(in.fmt.maxValue());
    const float amount = static_cast<float>(prm.all);
    if (in.fmt.bitdepth > 8) {
        curvesPlane<uint16_t>(in.plane[0], out.plane[0], prm.preset, amount, maxv);
    } else {
        curvesPlane<uint8_t>(in.plane[0], out.plane[0], prm.preset, amount, maxv);
    }
    copyPlanes(in, out, 1);
    return Status::Ok;
}

Status sbmorph(const Frame& in, Frame& out, const SbmorphParam& prm) {
    if (!layoutOk(in, out)) return Status::InvalidParam;
    const float maxv = static_cast<float>(in.fmt.maxValue());
    const float thresh = static_cast<float>(prm.thresh) * (maxv / 255.0f);
    if (in.fmt.bitdepth > 8) {
        sbmorphPlane<uint16_t>(in.plane[0], out.plane[0], prm.radius, thresh, maxv);
    } else {
        sbmorphPlane<uint8_t>(in.plane[0], out.plane[0], prm.radius, thresh, maxv);
    }
    copyPlanes(in, out, 1);
    return Status::Ok;
}

Status delogo(const Frame& in, Frame& out, const DelogoParam& prm) {
    if (!layoutOk(in, out)) return Status::InvalidParam;
    if (prm.x + prm.w > in.plane[0].width || prm.y + prm.h > in.plane[0].height) {
        return Status::InvalidParam;
    }
    const float maxv = static_cast<float>(in.fmt.maxValue());
    if (in.fmt.bitdepth > 8) {
        delogoPlane<uint16_t>(in.plane[0], out.plane[0], prm, maxv);
    } else {
        delogoPlane<uint8_t>(in.plane[0], out.plane[0], prm, maxv);
    }
    copyPlanes(in, out, 1);
    return Status::Ok;
}

Status colorspace(const Frame& in, Frame& out, const ColorSpaceParam& prm) {
    if (!layoutOk(in, out)) return Status::InvalidParam;
    ColorSpaceCoeff c;
    if (!computeColorSpace(static_cast<double>(in.fmt.maxValue()), prm, c)) {
        return Status::InvalidParam;
    }
    const float maxv = static_cast<float>(in.fmt.maxValue());
    if (in.fmt.bitdepth > 8) {
        colorspaceFrame<uint16_t>(in, out, c, maxv);
    } else {
        colorspaceFrame<uint8_t>(in, out, c, maxv);
    }
    return Status::Ok;
}

Status knn(const Frame& in, Frame& out, const KnnParam& prm) {
    if (!layoutOk(in, out)) return Status::InvalidParam;
    const float maxv = static_cast<float>(in.fmt.maxValue());
    const int k = vpp_knn_count(static_cast<float>(prm.strength), vpp_window_count(prm.radius));
    const int maxd = vpp_knn_maxdiff(static_cast<float>(prm.thre), maxv);
    const float lerp = static_cast<float>(prm.lerp);
    const bool wide = in.fmt.bitdepth > 8;
    if (wide) {
        knnPlane<uint16_t>(in.plane[0], out.plane[0], prm.radius, k, maxd, lerp, prm.dither, maxv);
    } else {
        knnPlane<uint8_t>(in.plane[0], out.plane[0], prm.radius, k, maxd, lerp, prm.dither, maxv);
    }
    copyPlanes(in, out, 1);
    return Status::Ok;
}

Status nlmeans(const Frame& in, Frame& out, const NlmeansParam& prm) {
    if (!layoutOk(in, out)) return Status::InvalidParam;
    const float maxv = static_cast<float>(in.fmt.maxValue());
    const float sigma = static_cast<float>(prm.strength);
    const float threNorm = prm.thre > 0.0 ? static_cast<float>(prm.thre / 255.0) : 0.0f;
    const float lerp = static_cast<float>(prm.lerp);
    const bool wide = in.fmt.bitdepth > 8;
    if (wide) {
        nlmeansPlane<uint16_t>(in.plane[0], out.plane[0], prm.radius, sigma, threNorm, lerp,
                               prm.dither, maxv);
    } else {
        nlmeansPlane<uint8_t>(in.plane[0], out.plane[0], prm.radius, sigma, threNorm, lerp,
                              prm.dither, maxv);
    }
    copyPlanes(in, out, 1);
    return Status::Ok;
}

} // namespace cpu
} // namespace vpp