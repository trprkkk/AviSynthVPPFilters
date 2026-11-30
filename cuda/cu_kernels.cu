#include <cuda_runtime.h>
#include <stdint.h>

#include "cu_kernels.h"
#include "vpp_math.h"

namespace vpp {
namespace cu {
namespace {

template <typename T>
__global__ void k_resize_axis(T* dst, const T* src, int srcW, int srcH, int spitch,
                              int dstW, int dstH, int dpitch, int axis, float scale,
                              int cubic, float b, float c, float maxv)
{
    const int x = blockIdx.x * blockDim.x + threadIdx.x;
    const int y = blockIdx.y * blockDim.y + threadIdx.y;
    if (x >= dstW || y >= dstH) return;

    float v;
    if (axis == 0) {
        const float sx = ((float)x + 0.5f) * scale - 0.5f;
        if (cubic) {
            const int x0 = (int)VPP_FLOOR(sx) - 1;
            float sum = 0.0f, wsum = 0.0f;
            for (int k = 0; k < 4; ++k) {
                const int xi = vpp_clampi(x0 + k, 0, srcW - 1);
                const float w = vpp_cubic_weight(sx - (float)(x0 + k), b, c);
                sum += w * (float)src[y * spitch + xi];
                wsum += w;
            }
            v = (wsum != 0.0f) ? sum / wsum : sum;
        } else {
            const int x0 = (int)VPP_FLOOR(sx);
            const float f = sx - (float)x0;
            const float a = (float)src[y * spitch + vpp_clampi(x0, 0, srcW - 1)];
            const float bb = (float)src[y * spitch + vpp_clampi(x0 + 1, 0, srcW - 1)];
            v = vpp_lerp(a, bb, f);
        }
    } else {
        const float sy = ((float)y + 0.5f) * scale - 0.5f;
        if (cubic) {
            const int y0 = (int)VPP_FLOOR(sy) - 1;
            float sum = 0.0f, wsum = 0.0f;
            for (int k = 0; k < 4; ++k) {
                const int yi = vpp_clampi(y0 + k, 0, srcH - 1);
                const float w = vpp_cubic_weight(sy - (float)(y0 + k), b, c);
                sum += w * (float)src[yi * spitch + x];
                wsum += w;
            }
            v = (wsum != 0.0f) ? sum / wsum : sum;
        } else {
            const int y0 = (int)VPP_FLOOR(sy);
            const float f = sy - (float)y0;
            const float a = (float)src[vpp_clampi(y0, 0, srcH - 1) * spitch + x];
            const float bb = (float)src[vpp_clampi(y0 + 1, 0, srcH - 1) * spitch + x];
            v = vpp_lerp(a, bb, f);
        }
    }
    dst[y * dpitch + x] = (T)vpp_round_clamp(v, maxv);
}

template <typename T>
__global__ void k_deband(T* dst, const T* src, int w, int h, int spitch, int dpitch,
                         int r, float thre, float dither, unsigned int seed, float maxv)
{
    const int x = blockIdx.x * blockDim.x + threadIdx.x;
    const int y = blockIdx.y * blockDim.y + threadIdx.y;
    if (x >= w || y >= h) return;

    const float p = (float)src[y * spitch + x];
    float sum = 0.0f;
    int cnt = 0;
    for (int dy = -r; dy <= r; ++dy) {
        const int yy = vpp_clampi(y + dy, 0, h - 1);
        for (int dx = -r; dx <= r; ++dx) {
            const int xx = vpp_clampi(x + dx, 0, w - 1);
            const float v = (float)src[yy * spitch + xx];
            if (fabsf(v - p) <= thre) {
                sum += v;
                ++cnt;
            }
        }
    }
    float v = (cnt > 0) ? sum / (float)cnt : p;
    // Only dither pixels the filter actually smoothed, so a flat frame is
    // returned untouched.
    if (dither > 0.0f && (cnt < (2 * r + 1) * (2 * r + 1) || fabsf(v - p) >= 0.5f)) {
        v += (vpp_noise01(x, y, seed) - 0.5f) * dither;
    }
    dst[y * dpitch + x] = (T)vpp_round_clamp(v, maxv);
}

template <typename T>
__global__ void k_smooth(T* dst, const T* src, int w, int h, int spitch, int dpitch,
                         float weight, float maxv)
{
    const int x = blockIdx.x * blockDim.x + threadIdx.x;
    const int y = blockIdx.y * blockDim.y + threadIdx.y;
    if (x >= w || y >= h) return;

    const float p = (float)src[y * spitch + x];
    float sum = 0.0f;
    for (int dy = -1; dy <= 1; ++dy) {
        const int yy = vpp_clampi(y + dy, 0, h - 1);
        for (int dx = -1; dx <= 1; ++dx) {
            const int xx = vpp_clampi(x + dx, 0, w - 1);
            sum += (float)src[yy * spitch + xx];
        }
    }
    const float mean = sum / 9.0f;
    dst[y * dpitch + x] = (T)vpp_round_clamp(vpp_smooth_mix(p, mean, weight), maxv);
}

template <typename T>
__global__ void k_tweak_luma(T* dst, const T* src, int w, int h, int spitch, int dpitch,
                             float bright, float cont, float mid, float invGamma, float maxv)
{
    const int x = blockIdx.x * blockDim.x + threadIdx.x;
    const int y = blockIdx.y * blockDim.y + threadIdx.y;
    if (x >= w || y >= h) return;
    const float v = vpp_tweak_luma((float)src[y * spitch + x], bright, cont, mid, invGamma, maxv);
    dst[y * dpitch + x] = (T)vpp_round_clamp(v, maxv);
}

template <typename T>
__global__ void k_tweak_chroma(T* dst, const T* src, int w, int h, int spitch, int dpitch,
                               float mid, float sat, float maxv)
{
    const int x = blockIdx.x * blockDim.x + threadIdx.x;
    const int y = blockIdx.y * blockDim.y + threadIdx.y;
    if (x >= w || y >= h) return;
    const float v = vpp_tweak_chroma((float)src[y * spitch + x], mid, sat);
    dst[y * dpitch + x] = (T)vpp_round_clamp(v, maxv);
}

template <typename T>
__global__ void k_unsharp(T* dst, const T* src, int w, int h, int spitch, int dpitch,
                          int radius, float strength, float threshold, float maxv)
{
    const int x = blockIdx.x * blockDim.x + threadIdx.x;
    const int y = blockIdx.y * blockDim.y + threadIdx.y;
    if (x >= w || y >= h) return;

    const int p = (int)src[y * spitch + x];
    int sum = 0;
    for (int dy = -radius; dy <= radius; ++dy) {
        const int yy = vpp_clampi(y + dy, 0, h - 1);
        for (int dx = -radius; dx <= radius; ++dx) {
            const int xx = vpp_clampi(x + dx, 0, w - 1);
            sum += (int)src[yy * spitch + xx];
        }
    }
    const int count = (2 * radius + 1) * (2 * radius + 1);
    dst[y * dpitch + x] = (T)vpp_round_clamp(
        vpp_unsharp_apply(p, sum, count, strength, threshold), maxv);
}

template <typename T>
__global__ void k_edgelevel(T* dst, const T* src, int w, int h, int spitch, int dpitch,
                            float strength, float threshold, float maxv)
{
    const int x = blockIdx.x * blockDim.x + threadIdx.x;
    const int y = blockIdx.y * blockDim.y + threadIdx.y;
    if (x >= w || y >= h) return;

    const float p = (float)src[y * spitch + x];
    float sum = 0.0f;
    for (int dy = -1; dy <= 1; ++dy) {
        const int yy = vpp_clampi(y + dy, 0, h - 1);
        for (int dx = -1; dx <= 1; ++dx) {
            const int xx = vpp_clampi(x + dx, 0, w - 1);
            sum += (float)src[yy * spitch + xx];
        }
    }
    const float mean = sum / 9.0f;
    dst[y * dpitch + x] = (T)vpp_round_clamp(
        vpp_edgelevel_apply(p, mean, strength, threshold), maxv);
}

template <typename T>
__global__ void k_hqdn3d(T* dst, const T* src, const T* prev, int w, int h, int spitch,
                         int dpitch, int ppitch, float spatialK, float thre,
                         int useTemporal, float maxv)
{
    const int x = blockIdx.x * blockDim.x + threadIdx.x;
    const int y = blockIdx.y * blockDim.y + threadIdx.y;
    if (x >= w || y >= h) return;

    float sum = 0.0f;
    for (int dy = -1; dy <= 1; ++dy) {
        const int yy = vpp_clampi(y + dy, 0, h - 1);
        for (int dx = -1; dx <= 1; ++dx) {
            sum += (float)src[yy * spitch + vpp_clampi(x + dx, 0, w - 1)];
        }
    }
    const float cur = (float)src[y * spitch + x];
    const float spatial = cur + (sum / 9.0f - cur) * spatialK;
    const float pv = useTemporal ? (float)prev[y * ppitch + x] : 0.0f;
    dst[y * dpitch + x] = (T)vpp_round_clamp(
        vpp_hqdn3d_temporal(spatial, pv, thre, useTemporal), maxv);
}
template <typename T>
__global__ void k_curves(T* dst, const T* src, int w, int h, int spitch, int dpitch,
                         int preset, float amount, float maxv)
{
    const int x = blockIdx.x * blockDim.x + threadIdx.x;
    const int y = blockIdx.y * blockDim.y + threadIdx.y;
    if (x >= w || y >= h) return;
    const float v = vpp_curves_apply((float)src[y * spitch + x], maxv, preset, amount);
    dst[y * dpitch + x] = (T)vpp_round_clamp(v, maxv);
}

template <typename T>
__global__ void k_sbmorph(T* dst, const T* src, int w, int h, int spitch, int dpitch,
                          int radius, float thre, float maxv)
{
    const int x = blockIdx.x * blockDim.x + threadIdx.x;
    const int y = blockIdx.y * blockDim.y + threadIdx.y;
    if (x >= w || y >= h) return;
    const float p = (float)src[y * spitch + x];
    float sum = 0.0f, lo = 1e30f, hi = -1e30f;
    int cnt = 0;
    for (int dy = -radius; dy <= radius; ++dy) {
        const int yy = vpp_clampi(y + dy, 0, h - 1);
        for (int dx = -radius; dx <= radius; ++dx) {
            const float v = (float)src[yy * spitch + vpp_clampi(x + dx, 0, w - 1)];
            sum += v;
            lo = v < lo ? v : lo;
            hi = v > hi ? v : hi;
            ++cnt;
        }
    }
    const float mean = sum / (float)cnt;
    dst[y * dpitch + x] = (T)vpp_round_clamp(vpp_sbmorph_apply(p, mean, lo, hi, thre), maxv);
}

template <typename T>
__global__ void k_delogo(T* dst, const T* src, int w, int h, int spitch, int dpitch,
                         int dx0, int dy0, int dw, int dh, float maxv)
{
    const int x = blockIdx.x * blockDim.x + threadIdx.x;
    const int y = blockIdx.y * blockDim.y + threadIdx.y;
    if (x >= w || y >= h) return;
    if (x < dx0 || x >= dx0 + dw || y < dy0 || y >= dy0 + dh) {
        dst[y * dpitch + x] = src[y * spitch + x];
        return;
    }
    const int lx = vpp_clampi(dx0 - 1, 0, w - 1);
    const int rx = vpp_clampi(dx0 + dw, 0, w - 1);
    const int ty = vpp_clampi(dy0 - 1, 0, h - 1);
    const int by = vpp_clampi(dy0 + dh, 0, h - 1);
    const float v = vpp_delogo_apply((float)src[y * spitch + lx], (float)src[y * spitch + rx],
                                     (float)src[ty * spitch + x], (float)src[by * spitch + x],
                                     x - dx0, y - dy0, dw, dh);
    dst[y * dpitch + x] = (T)vpp_round_clamp(v, maxv);
}
template <typename T>
__global__ void k_cs_luma(T* dst, const T* sy, const T* su, const T* sv, int w, int h,
                          int spitchY, int spitchC, int dpitch, int subX, int subY, int hasC,
                          float m0, float m1, float m2, float off, float neutral, float maxv)
{
    const int x = blockIdx.x * blockDim.x + threadIdx.x;
    const int y = blockIdx.y * blockDim.y + threadIdx.y;
    if (x >= w || y >= h) return;

    const int cx = x >> subX, cy = y >> subY;
    const float yy = (float)sy[y * spitchY + x];
    const float u = hasC ? (float)su[cy * spitchC + cx] : neutral;
    const float v = hasC ? (float)sv[cy * spitchC + cx] : neutral;
    dst[y * dpitch + x] = (T)vpp_round_clamp(vpp_colorspace_mix(yy, u, v, m0, m1, m2, off), maxv);
}

template <typename T>
__global__ void k_cs_chroma(T* du, T* dv, const T* sy, const T* su, const T* sv,
                            int cw, int ch, int spitchY, int spitchC, int dpitchC,
                            int subX, int subY,
                            float u0, float u1, float u2, float uoff,
                            float v0, float v1, float v2, float voff, float maxv)
{
    const int x = blockIdx.x * blockDim.x + threadIdx.x;
    const int y = blockIdx.y * blockDim.y + threadIdx.y;
    if (x >= cw || y >= ch) return;

    const float yy = (float)sy[(y << subY) * spitchY + (x << subX)];
    const float u = (float)su[y * spitchC + x];
    const float v = (float)sv[y * spitchC + x];
    du[y * dpitchC + x] = (T)vpp_round_clamp(vpp_colorspace_mix(yy, u, v, u0, u1, u2, uoff), maxv);
    dv[y * dpitchC + x] = (T)vpp_round_clamp(vpp_colorspace_mix(yy, u, v, v0, v1, v2, voff), maxv);
}
template <typename T>
__global__ void k_knn(T* dst, const T* src, int w, int h, int spitch, int dpitch,
                      int radius, int k, int maxd, float lerp, int dither, float maxv)
{
    const int x = blockIdx.x * blockDim.x + threadIdx.x;
    const int y = blockIdx.y * blockDim.y + threadIdx.y;
    if (x >= w || y >= h) return;

    const int p = (int)src[y * spitch + x];
    int lo = 0, hi = maxd;
    while (lo < hi) {
        const int mid = (lo + hi) / 2;
        int cnt = 0;
        for (int dy = -radius; dy <= radius; ++dy) {
            const int yy = vpp_clampi(y + dy, 0, h - 1);
            for (int dx = -radius; dx <= radius; ++dx) {
                if (dx == 0 && dy == 0) continue;
                const int xx = vpp_clampi(x + dx, 0, w - 1);
                const int diff = (int)src[yy * spitch + xx] - p;
                if ((diff < 0 ? -diff : diff) <= mid) ++cnt;
            }
        }
        if (cnt >= k) hi = mid; else lo = mid + 1;
    }

    int sum = 0, cnt = 0;
    for (int dy = -radius; dy <= radius; ++dy) {
        const int yy = vpp_clampi(y + dy, 0, h - 1);
        for (int dx = -radius; dx <= radius; ++dx) {
            if (dx == 0 && dy == 0) continue;
            const int xx = vpp_clampi(x + dx, 0, w - 1);
            const int diff = (int)src[yy * spitch + xx] - p;
            if ((diff < 0 ? -diff : diff) <= lo) {
                sum += (int)src[yy * spitch + xx];
                ++cnt;
            }
        }
    }

    const float avg = (float)(sum + p) / (float)(cnt + 1);
    dst[y * dpitch + x] = (T)vpp_round_clamp(
        vpp_denoise_blend((float)p, avg, lerp, x, y, dither), maxv);
}

template <typename T>
__global__ void k_nlmeans(T* dst, const T* src, int w, int h, int spitch, int dpitch,
                          int radius, float sigma, float threNorm, float lerp,
                          int dither, float maxv)
{
    const int x = blockIdx.x * blockDim.x + threadIdx.x;
    const int y = blockIdx.y * blockDim.y + threadIdx.y;
    if (x >= w || y >= h) return;

    const float p = (float)src[y * spitch + x];
    const float invMax = 1.0f / maxv;
    float wsum = 1.0f, vsum = p;
    for (int dy = -radius; dy <= radius; ++dy) {
        const int yy = vpp_clampi(y + dy, 0, h - 1);
        for (int dx = -radius; dx <= radius; ++dx) {
            if (dx == 0 && dy == 0) continue;
            const int xx = vpp_clampi(x + dx, 0, w - 1);
            const float n = (float)src[yy * spitch + xx];
            const float g = vpp_nlmeans_weight(n - p, sigma, invMax, threNorm);
            wsum += g;
            vsum += g * n;
        }
    }

    const float avg = vsum / wsum;
    dst[y * dpitch + x] = (T)vpp_round_clamp(
        vpp_denoise_blend(p, avg, lerp, x, y, dither), maxv);
}
template <typename T>
__global__ void k_rotate(T* dst, const T* src, int dw, int dh, int sw, int sh,
                         int spitch, int dpitch, int angle)
{
    const int x = blockIdx.x * blockDim.x + threadIdx.x;
    const int y = blockIdx.y * blockDim.y + threadIdx.y;
    if (x >= dw || y >= dh) return;

    int sx = x, sy = y;
    if (angle == 90) { sx = y; sy = dw - 1 - x; }
    else if (angle == 180) { sx = sw - 1 - x; sy = sh - 1 - y; }
    else if (angle == 270) { sx = sw - 1 - y; sy = x; }
    dst[y * dpitch + x] = src[sy * spitch + sx];
}

template <typename T>
__global__ void k_copy(T* dst, const T* src, int w, int h, int spitch, int dpitch)
{
    const int x = blockIdx.x * blockDim.x + threadIdx.x;
    const int y = blockIdx.y * blockDim.y + threadIdx.y;
    if (x >= w || y >= h) return;
    dst[y * dpitch + x] = src[y * spitch + x];
}

template <typename T>
__global__ void k_level(T* dst, const T* src, int w, int h, int spitch, int dpitch,
                        float black, float white, float invGamma, float level, float maxv)
{
    const int x = blockIdx.x * blockDim.x + threadIdx.x;
    const int y = blockIdx.y * blockDim.y + threadIdx.y;
    if (x >= w || y >= h) return;
    const float v = vpp_level_apply((float)src[y * spitch + x], black, white, invGamma,
                                    level, maxv);
    dst[y * dpitch + x] = (T)vpp_round_clamp(v, maxv);
}

template <typename T>
__global__ void k_contrast(T* dst, const T* src, int w, int h, int spitch, int dpitch,
                           float contrast, int adaptive, float mid, float maxv)
{
    const int x = blockIdx.x * blockDim.x + threadIdx.x;
    const int y = blockIdx.y * blockDim.y + threadIdx.y;
    if (x >= w || y >= h) return;

    const float p = (float)src[y * spitch + x];
    float mean = p;
    if (adaptive != 0) {
        float sum = 0.0f;
        for (int dy = -1; dy <= 1; ++dy) {
            const int yy = vpp_clampi(y + dy, 0, h - 1);
            for (int dx = -1; dx <= 1; ++dx) {
                const int xx = vpp_clampi(x + dx, 0, w - 1);
                sum += (float)src[yy * spitch + xx];
            }
        }
        mean = sum / 9.0f;
    }
    dst[y * dpitch + x] = (T)vpp_round_clamp(
        vpp_contrast_apply(p, mean, contrast, adaptive, mid), maxv);
}

template <typename T>
__global__ void k_shadow(T* dst, const T* src, int w, int h, int spitch, int dpitch,
                         float gain, float threshold, float maxv)
{
    const int x = blockIdx.x * blockDim.x + threadIdx.x;
    const int y = blockIdx.y * blockDim.y + threadIdx.y;
    if (x >= w || y >= h) return;

    const float p = (float)src[y * spitch + x];
    float sum = 0.0f;
    for (int dy = -1; dy <= 1; ++dy) {
        const int yy = vpp_clampi(y + dy, 0, h - 1);
        for (int dx = -1; dx <= 1; ++dx) {
            const int xx = vpp_clampi(x + dx, 0, w - 1);
            sum += (float)src[yy * spitch + xx];
        }
    }
    dst[y * dpitch + x] = (T)vpp_round_clamp(
        vpp_shadow_apply(p, sum / 9.0f, gain, threshold, maxv), maxv);
}

inline dim3 gridFor(int w, int h) {
    return dim3(static_cast<unsigned>((w + 31) / 32), static_cast<unsigned>((h + 7) / 8));
}

inline dim3 blockFor() { return dim3(32, 8); }

} // namespace

void launchResizeAxis(void* dst, const void* src, int srcW, int srcH, int spitch,
                      int dstW, int dstH, int dpitch, int axis, float scale,
                      int cubic, float b, float c, float maxv, bool wide, void* stream)
{
    const dim3 grid = gridFor(dstW, dstH);
    const cudaStream_t s = reinterpret_cast<cudaStream_t>(stream);
    if (wide) {
        k_resize_axis<uint16_t><<<grid, blockFor(), 0, s>>>(static_cast<uint16_t*>(dst),
            static_cast<const uint16_t*>(src), srcW, srcH, spitch, dstW, dstH, dpitch,
            axis, scale, cubic, b, c, maxv);
    } else {
        k_resize_axis<uint8_t><<<grid, blockFor(), 0, s>>>(static_cast<uint8_t*>(dst),
            static_cast<const uint8_t*>(src), srcW, srcH, spitch, dstW, dstH, dpitch,
            axis, scale, cubic, b, c, maxv);
    }
}

void launchDeband(void* dst, const void* src, int w, int h, int spitch, int dpitch,
                  int r, float thre, float dither, unsigned int seed, float maxv,
                  bool wide, void* stream)
{
    const dim3 grid = gridFor(w, h);
    const cudaStream_t s = reinterpret_cast<cudaStream_t>(stream);
    if (wide) {
        k_deband<uint16_t><<<grid, blockFor(), 0, s>>>(static_cast<uint16_t*>(dst),
            static_cast<const uint16_t*>(src), w, h, spitch, dpitch, r, thre, dither, seed, maxv);
    } else {
        k_deband<uint8_t><<<grid, blockFor(), 0, s>>>(static_cast<uint8_t*>(dst),
            static_cast<const uint8_t*>(src), w, h, spitch, dpitch, r, thre, dither, seed, maxv);
    }
}

void launchSmooth(void* dst, const void* src, int w, int h, int spitch, int dpitch,
                  float weight, float maxv, bool wide, void* stream)
{
    const dim3 grid = gridFor(w, h);
    const cudaStream_t s = reinterpret_cast<cudaStream_t>(stream);
    if (wide) {
        k_smooth<uint16_t><<<grid, blockFor(), 0, s>>>(static_cast<uint16_t*>(dst),
            static_cast<const uint16_t*>(src), w, h, spitch, dpitch, weight, maxv);
    } else {
        k_smooth<uint8_t><<<grid, blockFor(), 0, s>>>(static_cast<uint8_t*>(dst),
            static_cast<const uint8_t*>(src), w, h, spitch, dpitch, weight, maxv);
    }
}

void launchTweakLuma(void* dst, const void* src, int w, int h, int spitch, int dpitch,
                     float bright, float cont, float mid, float invGamma, float maxv,
                     bool wide, void* stream)
{
    const dim3 grid = gridFor(w, h);
    const cudaStream_t s = reinterpret_cast<cudaStream_t>(stream);
    if (wide) {
        k_tweak_luma<uint16_t><<<grid, blockFor(), 0, s>>>(static_cast<uint16_t*>(dst),
            static_cast<const uint16_t*>(src), w, h, spitch, dpitch, bright, cont, mid, invGamma, maxv);
    } else {
        k_tweak_luma<uint8_t><<<grid, blockFor(), 0, s>>>(static_cast<uint8_t*>(dst),
            static_cast<const uint8_t*>(src), w, h, spitch, dpitch, bright, cont, mid, invGamma, maxv);
    }
}

void launchTweakChroma(void* dst, const void* src, int w, int h, int spitch, int dpitch,
                       float mid, float sat, float maxv, bool wide, void* stream)
{
    const dim3 grid = gridFor(w, h);
    const cudaStream_t s = reinterpret_cast<cudaStream_t>(stream);
    if (wide) {
        k_tweak_chroma<uint16_t><<<grid, blockFor(), 0, s>>>(static_cast<uint16_t*>(dst),
            static_cast<const uint16_t*>(src), w, h, spitch, dpitch, mid, sat, maxv);
    } else {
        k_tweak_chroma<uint8_t><<<grid, blockFor(), 0, s>>>(static_cast<uint8_t*>(dst),
            static_cast<const uint8_t*>(src), w, h, spitch, dpitch, mid, sat, maxv);
    }
}

void launchUnsharp(void* dst, const void* src, int w, int h, int spitch, int dpitch,
                   int radius, float strength, float threshold, float maxv,
                   bool wide, void* stream)
{
    const dim3 grid = gridFor(w, h);
    const cudaStream_t s = reinterpret_cast<cudaStream_t>(stream);
    if (wide) {
        k_unsharp<uint16_t><<<grid, blockFor(), 0, s>>>(static_cast<uint16_t*>(dst),
            static_cast<const uint16_t*>(src), w, h, spitch, dpitch, radius, strength, threshold, maxv);
    } else {
        k_unsharp<uint8_t><<<grid, blockFor(), 0, s>>>(static_cast<uint8_t*>(dst),
            static_cast<const uint8_t*>(src), w, h, spitch, dpitch, radius, strength, threshold, maxv);
    }
}

void launchEdgelevel(void* dst, const void* src, int w, int h, int spitch, int dpitch,
                     float strength, float threshold, float maxv, bool wide, void* stream)
{
    const dim3 grid = gridFor(w, h);
    const cudaStream_t s = reinterpret_cast<cudaStream_t>(stream);
    if (wide) {
        k_edgelevel<uint16_t><<<grid, blockFor(), 0, s>>>(static_cast<uint16_t*>(dst),
            static_cast<const uint16_t*>(src), w, h, spitch, dpitch, strength, threshold, maxv);
    } else {
        k_edgelevel<uint8_t><<<grid, blockFor(), 0, s>>>(static_cast<uint8_t*>(dst),
            static_cast<const uint8_t*>(src), w, h, spitch, dpitch, strength, threshold, maxv);
    }
}

void launchHqdn3d(void* dst, const void* src, const void* prev, int w, int h, int spitch,
                  int dpitch, int ppitch, float spatialK, float thre, int useTemporal,
                  float maxv, bool wide, void* stream)
{
    const dim3 grid = gridFor(w, h);
    const cudaStream_t s = reinterpret_cast<cudaStream_t>(stream);
    if (wide) {
        k_hqdn3d<uint16_t><<<grid, blockFor(), 0, s>>>(static_cast<uint16_t*>(dst),
            static_cast<const uint16_t*>(src), static_cast<const uint16_t*>(prev), w, h,
            spitch, dpitch, ppitch, spatialK, thre, useTemporal, maxv);
    } else {
        k_hqdn3d<uint8_t><<<grid, blockFor(), 0, s>>>(static_cast<uint8_t*>(dst),
            static_cast<const uint8_t*>(src), static_cast<const uint8_t*>(prev), w, h,
            spitch, dpitch, ppitch, spatialK, thre, useTemporal, maxv);
    }
}
void launchCurves(void* dst, const void* src, int w, int h, int spitch, int dpitch,
                  int preset, float amount, float maxv, bool wide, void* stream)
{
    const dim3 grid = gridFor(w, h);
    const cudaStream_t s = reinterpret_cast<cudaStream_t>(stream);
    if (wide) {
        k_curves<uint16_t><<<grid, blockFor(), 0, s>>>(static_cast<uint16_t*>(dst),
            static_cast<const uint16_t*>(src), w, h, spitch, dpitch, preset, amount, maxv);
    } else {
        k_curves<uint8_t><<<grid, blockFor(), 0, s>>>(static_cast<uint8_t*>(dst),
            static_cast<const uint8_t*>(src), w, h, spitch, dpitch, preset, amount, maxv);
    }
}

void launchSbmorph(void* dst, const void* src, int w, int h, int spitch, int dpitch,
                   int radius, float thre, float maxv, bool wide, void* stream)
{
    const dim3 grid = gridFor(w, h);
    const cudaStream_t s = reinterpret_cast<cudaStream_t>(stream);
    if (wide) {
        k_sbmorph<uint16_t><<<grid, blockFor(), 0, s>>>(static_cast<uint16_t*>(dst),
            static_cast<const uint16_t*>(src), w, h, spitch, dpitch, radius, thre, maxv);
    } else {
        k_sbmorph<uint8_t><<<grid, blockFor(), 0, s>>>(static_cast<uint8_t*>(dst),
            static_cast<const uint8_t*>(src), w, h, spitch, dpitch, radius, thre, maxv);
    }
}

void launchDelogo(void* dst, const void* src, int w, int h, int spitch, int dpitch,
                  int dx0, int dy0, int dw, int dh, float maxv, bool wide, void* stream)
{
    const dim3 grid = gridFor(w, h);
    const cudaStream_t s = reinterpret_cast<cudaStream_t>(stream);
    if (wide) {
        k_delogo<uint16_t><<<grid, blockFor(), 0, s>>>(static_cast<uint16_t*>(dst),
            static_cast<const uint16_t*>(src), w, h, spitch, dpitch, dx0, dy0, dw, dh, maxv);
    } else {
        k_delogo<uint8_t><<<grid, blockFor(), 0, s>>>(static_cast<uint8_t*>(dst),
            static_cast<const uint8_t*>(src), w, h, spitch, dpitch, dx0, dy0, dw, dh, maxv);
    }
}
void launchColorSpaceLuma(void* dst, const void* sy, const void* su, const void* sv,
                          int w, int h, int spitchY, int spitchC, int dpitch, int subX,
                          int subY, int hasC, float m0, float m1, float m2, float off,
                          float neutral, float maxv, bool wide, void* stream)
{
    const dim3 grid = gridFor(w, h);
    const cudaStream_t s = reinterpret_cast<cudaStream_t>(stream);
    if (wide) {
        k_cs_luma<uint16_t><<<grid, blockFor(), 0, s>>>(static_cast<uint16_t*>(dst),
            static_cast<const uint16_t*>(sy), static_cast<const uint16_t*>(su),
            static_cast<const uint16_t*>(sv), w, h, spitchY, spitchC, dpitch, subX, subY,
            hasC, m0, m1, m2, off, neutral, maxv);
    } else {
        k_cs_luma<uint8_t><<<grid, blockFor(), 0, s>>>(static_cast<uint8_t*>(dst),
            static_cast<const uint8_t*>(sy), static_cast<const uint8_t*>(su),
            static_cast<const uint8_t*>(sv), w, h, spitchY, spitchC, dpitch, subX, subY,
            hasC, m0, m1, m2, off, neutral, maxv);
    }
}

void launchColorSpaceChroma(void* du, void* dv, const void* sy, const void* su, const void* sv,
                            int cw, int ch, int spitchY, int spitchC, int dpitchC, int subX,
                            int subY, float u0, float u1, float u2, float uoff, float v0,
                            float v1, float v2, float voff, float maxv, bool wide, void* stream)
{
    const dim3 grid = gridFor(cw, ch);
    const cudaStream_t s = reinterpret_cast<cudaStream_t>(stream);
    if (wide) {
        k_cs_chroma<uint16_t><<<grid, blockFor(), 0, s>>>(static_cast<uint16_t*>(du),
            static_cast<uint16_t*>(dv), static_cast<const uint16_t*>(sy),
            static_cast<const uint16_t*>(su), static_cast<const uint16_t*>(sv), cw, ch,
            spitchY, spitchC, dpitchC, subX, subY, u0, u1, u2, uoff, v0, v1, v2, voff, maxv);
    } else {
        k_cs_chroma<uint8_t><<<grid, blockFor(), 0, s>>>(static_cast<uint8_t*>(du),
            static_cast<uint8_t*>(dv), static_cast<const uint8_t*>(sy),
            static_cast<const uint8_t*>(su), static_cast<const uint8_t*>(sv), cw, ch,
            spitchY, spitchC, dpitchC, subX, subY, u0, u1, u2, uoff, v0, v1, v2, voff, maxv);
    }
}
void launchKnn(void* dst, const void* src, int w, int h, int spitch, int dpitch,
               int radius, int k, int maxd, float lerp, int dither, float maxv,
               bool wide, void* stream)
{
    const dim3 grid = gridFor(w, h);
    const cudaStream_t s = reinterpret_cast<cudaStream_t>(stream);
    if (wide) {
        k_knn<uint16_t><<<grid, blockFor(), 0, s>>>(static_cast<uint16_t*>(dst),
            static_cast<const uint16_t*>(src), w, h, spitch, dpitch, radius, k, maxd,
            lerp, dither, maxv);
    } else {
        k_knn<uint8_t><<<grid, blockFor(), 0, s>>>(static_cast<uint8_t*>(dst),
            static_cast<const uint8_t*>(src), w, h, spitch, dpitch, radius, k, maxd,
            lerp, dither, maxv);
    }
}

void launchNlmeans(void* dst, const void* src, int w, int h, int spitch, int dpitch,
                   int radius, float sigma, float threNorm, float lerp, int dither,
                   float maxv, bool wide, void* stream)
{
    const dim3 grid = gridFor(w, h);
    const cudaStream_t s = reinterpret_cast<cudaStream_t>(stream);
    if (wide) {
        k_nlmeans<uint16_t><<<grid, blockFor(), 0, s>>>(static_cast<uint16_t*>(dst),
            static_cast<const uint16_t*>(src), w, h, spitch, dpitch, radius, sigma,
            threNorm, lerp, dither, maxv);
    } else {
        k_nlmeans<uint8_t><<<grid, blockFor(), 0, s>>>(static_cast<uint8_t*>(dst),
            static_cast<const uint8_t*>(src), w, h, spitch, dpitch, radius, sigma,
            threNorm, lerp, dither, maxv);
    }
}
void launchRotate(void* dst, const void* src, int dw, int dh, int sw, int sh,
                  int spitch, int dpitch, int angle, bool wide, void* stream)
{
    const dim3 grid = gridFor(dw, dh);
    const cudaStream_t s = reinterpret_cast<cudaStream_t>(stream);
    if (wide) {
        k_rotate<uint16_t><<<grid, blockFor(), 0, s>>>(static_cast<uint16_t*>(dst),
            static_cast<const uint16_t*>(src), dw, dh, sw, sh, spitch, dpitch, angle);
    } else {
        k_rotate<uint8_t><<<grid, blockFor(), 0, s>>>(static_cast<uint8_t*>(dst),
            static_cast<const uint8_t*>(src), dw, dh, sw, sh, spitch, dpitch, angle);
    }
}

void launchCopy(void* dst, const void* src, int w, int h, int spitch, int dpitch,
                bool wide, void* stream)
{
    const dim3 grid = gridFor(w, h);
    const cudaStream_t s = reinterpret_cast<cudaStream_t>(stream);
    if (wide) {
        k_copy<uint16_t><<<grid, blockFor(), 0, s>>>(static_cast<uint16_t*>(dst),
            static_cast<const uint16_t*>(src), w, h, spitch, dpitch);
    } else {
        k_copy<uint8_t><<<grid, blockFor(), 0, s>>>(static_cast<uint8_t*>(dst),
            static_cast<const uint8_t*>(src), w, h, spitch, dpitch);
    }
}

void launchLevel(void* dst, const void* src, int w, int h, int spitch, int dpitch,
                 float black, float white, float invGamma, float level, float maxv,
                 bool wide, void* stream)
{
    const dim3 grid = gridFor(w, h);
    const cudaStream_t s = reinterpret_cast<cudaStream_t>(stream);
    if (wide) {
        k_level<uint16_t><<<grid, blockFor(), 0, s>>>(static_cast<uint16_t*>(dst),
            static_cast<const uint16_t*>(src), w, h, spitch, dpitch, black, white,
            invGamma, level, maxv);
    } else {
        k_level<uint8_t><<<grid, blockFor(), 0, s>>>(static_cast<uint8_t*>(dst),
            static_cast<const uint8_t*>(src), w, h, spitch, dpitch, black, white,
            invGamma, level, maxv);
    }
}

void launchContrast(void* dst, const void* src, int w, int h, int spitch, int dpitch,
                    float contrast, int adaptive, float mid, float maxv,
                    bool wide, void* stream)
{
    const dim3 grid = gridFor(w, h);
    const cudaStream_t s = reinterpret_cast<cudaStream_t>(stream);
    if (wide) {
        k_contrast<uint16_t><<<grid, blockFor(), 0, s>>>(static_cast<uint16_t*>(dst),
            static_cast<const uint16_t*>(src), w, h, spitch, dpitch, contrast, adaptive, mid, maxv);
    } else {
        k_contrast<uint8_t><<<grid, blockFor(), 0, s>>>(static_cast<uint8_t*>(dst),
            static_cast<const uint8_t*>(src), w, h, spitch, dpitch, contrast, adaptive, mid, maxv);
    }
}

void launchShadow(void* dst, const void* src, int w, int h, int spitch, int dpitch,
                  float gain, float threshold, float maxv, bool wide, void* stream)
{
    const dim3 grid = gridFor(w, h);
    const cudaStream_t s = reinterpret_cast<cudaStream_t>(stream);
    if (wide) {
        k_shadow<uint16_t><<<grid, blockFor(), 0, s>>>(static_cast<uint16_t*>(dst),
            static_cast<const uint16_t*>(src), w, h, spitch, dpitch, gain, threshold, maxv);
    } else {
        k_shadow<uint8_t><<<grid, blockFor(), 0, s>>>(static_cast<uint8_t*>(dst),
            static_cast<const uint8_t*>(src), w, h, spitch, dpitch, gain, threshold, maxv);
    }
}

} // namespace cu
} // namespace vpp
