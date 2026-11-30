// AviSynthVPPFilters - OpenCL kernels.
//
// T is supplied by the build options: uchar for 8 bit, ushort for >8 bit.
// The maths comes from vpp_math.h, which is prepended to this source by the
// build system, so this file and the CUDA kernels stay bit-for-bit aligned.

#define VPP_CLAMPX(v, hi) (((v) < 0) ? 0 : (((v) > (hi)) ? (hi) : (v)))

// ---------------------------------------------------------------- resize
// axis 0: horizontal pass (dst is dstW x srcH), axis 1: vertical pass.
__kernel void vpp_resize_axis(__global T* dst, __global const T* src,
                              int srcW, int srcH, int spitch,
                              int dstW, int dstH, int dpitch,
                              int axis, float scale, int cubic,
                              float b, float c, float maxv)
{
    const int x = get_global_id(0);
    const int y = get_global_id(1);
    if (x >= dstW || y >= dstH) return;

    float v;
    if (axis == 0) {
        const float sx = ((float)x + 0.5f) * scale - 0.5f;
        if (cubic) {
            const int x0 = (int)floor(sx) - 1;
            float sum = 0.0f, wsum = 0.0f;
            for (int k = 0; k < 4; ++k) {
                const int xi = VPP_CLAMPX(x0 + k, srcW - 1);
                const float w = vpp_cubic_weight(sx - (float)(x0 + k), b, c);
                sum += w * (float)src[y * spitch + xi];
                wsum += w;
            }
            v = (wsum != 0.0f) ? sum / wsum : sum;
        } else {
            const int x0 = (int)floor(sx);
            const float f = sx - (float)x0;
            const float a = (float)src[y * spitch + VPP_CLAMPX(x0, srcW - 1)];
            const float bb = (float)src[y * spitch + VPP_CLAMPX(x0 + 1, srcW - 1)];
            v = vpp_lerp(a, bb, f);
        }
    } else {
        const float sy = ((float)y + 0.5f) * scale - 0.5f;
        if (cubic) {
            const int y0 = (int)floor(sy) - 1;
            float sum = 0.0f, wsum = 0.0f;
            for (int k = 0; k < 4; ++k) {
                const int yi = VPP_CLAMPX(y0 + k, srcH - 1);
                const float w = vpp_cubic_weight(sy - (float)(y0 + k), b, c);
                sum += w * (float)src[yi * spitch + x];
                wsum += w;
            }
            v = (wsum != 0.0f) ? sum / wsum : sum;
        } else {
            const int y0 = (int)floor(sy);
            const float f = sy - (float)y0;
            const float a = (float)src[VPP_CLAMPX(y0, srcH - 1) * spitch + x];
            const float bb = (float)src[VPP_CLAMPX(y0 + 1, srcH - 1) * spitch + x];
            v = vpp_lerp(a, bb, f);
        }
    }
    dst[y * dpitch + x] = (T)vpp_round_clamp(v, maxv);
}

// ---------------------------------------------------------------- deband
__kernel void vpp_deband(__global T* dst, __global const T* src,
                         int w, int h, int spitch, int dpitch,
                         int r, float thre, float dither,
                         unsigned int seed, float maxv)
{
    const int x = get_global_id(0);
    const int y = get_global_id(1);
    if (x >= w || y >= h) return;

    const float p = (float)src[y * spitch + x];
    float sum = 0.0f;
    int cnt = 0;
    for (int dy = -r; dy <= r; ++dy) {
        const int yy = VPP_CLAMPX(y + dy, h - 1);
        for (int dx = -r; dx <= r; ++dx) {
            const int xx = VPP_CLAMPX(x + dx, w - 1);
            const float v = (float)src[yy * spitch + xx];
            if (fabs(v - p) <= thre) {
                sum += v;
                ++cnt;
            }
        }
    }
    float v = (cnt > 0) ? sum / (float)cnt : p;
    // Only dither pixels the filter actually smoothed, so a flat frame is
    // returned untouched.
    if (dither > 0.0f && (cnt < (2 * r + 1) * (2 * r + 1) || fabs(v - p) >= 0.5f)) {
        v += (vpp_noise01(x, y, seed) - 0.5f) * dither;
    }
    dst[y * dpitch + x] = (T)vpp_round_clamp(v, maxv);
}

// ---------------------------------------------------------------- smooth
__kernel void vpp_smooth(__global T* dst, __global const T* src,
                         int w, int h, int spitch, int dpitch,
                         float weight, float maxv)
{
    const int x = get_global_id(0);
    const int y = get_global_id(1);
    if (x >= w || y >= h) return;

    const float p = (float)src[y * spitch + x];
    float sum = 0.0f;
    for (int dy = -1; dy <= 1; ++dy) {
        const int yy = VPP_CLAMPX(y + dy, h - 1);
        for (int dx = -1; dx <= 1; ++dx) {
            const int xx = VPP_CLAMPX(x + dx, w - 1);
            sum += (float)src[yy * spitch + xx];
        }
    }
    const float mean = sum / 9.0f;
    dst[y * dpitch + x] = (T)vpp_round_clamp(vpp_smooth_mix(p, mean, weight), maxv);
}

// ----------------------------------------------------------------- tweak
__kernel void vpp_tweak_luma_px(__global T* dst, __global const T* src,
                             int w, int h, int spitch, int dpitch,
                             float bright, float cont, float mid,
                             float invGamma, float maxv)
{
    const int x = get_global_id(0);
    const int y = get_global_id(1);
    if (x >= w || y >= h) return;
    const float v = vpp_tweak_luma((float)src[y * spitch + x], bright, cont, mid, invGamma, maxv);
    dst[y * dpitch + x] = (T)vpp_round_clamp(v, maxv);
}

__kernel void vpp_tweak_chroma_px(__global T* dst, __global const T* src,
                               int w, int h, int spitch, int dpitch,
                               float mid, float sat, float maxv)
{
    const int x = get_global_id(0);
    const int y = get_global_id(1);
    if (x >= w || y >= h) return;
    const float v = vpp_tweak_chroma((float)src[y * spitch + x], mid, sat);
    dst[y * dpitch + x] = (T)vpp_round_clamp(v, maxv);
}

// --------------------------------------------------------------- unsharp
__kernel void vpp_unsharp(__global T* dst, __global const T* src,
                          int w, int h, int spitch, int dpitch,
                          int radius, float strength, float threshold, float maxv)
{
    const int x = get_global_id(0);
    const int y = get_global_id(1);
    if (x >= w || y >= h) return;

    const int p = (int)src[y * spitch + x];
    int sum = 0;
    for (int dy = -radius; dy <= radius; ++dy) {
        const int yy = VPP_CLAMPX(y + dy, h - 1);
        for (int dx = -radius; dx <= radius; ++dx) {
            const int xx = VPP_CLAMPX(x + dx, w - 1);
            sum += (int)src[yy * spitch + xx];
        }
    }
    const int count = (2 * radius + 1) * (2 * radius + 1);
    dst[y * dpitch + x] = (T)vpp_round_clamp(
        vpp_unsharp_apply(p, sum, count, strength, threshold), maxv);
}





// --------------------------------------------------------------- hqdn3d
__kernel void vpp_hqdn3d(__global T* dst, __global const T* src, __global const T* prev,
                         int w, int h, int spitch, int dpitch, int ppitch,
                         float spatialK, float thre, int useTemporal, float maxv)
{
    const int x = get_global_id(0);
    const int y = get_global_id(1);
    if (x >= w || y >= h) return;

    float sum = 0.0f;
    for (int dy = -1; dy <= 1; ++dy) {
        const int yy = VPP_CLAMPX(y + dy, h - 1);
        for (int dx = -1; dx <= 1; ++dx) {
            sum += (float)src[yy * spitch + VPP_CLAMPX(x + dx, w - 1)];
        }
    }
    const float cur = (float)src[y * spitch + x];
    const float spatial = cur + (sum / 9.0f - cur) * spatialK;
    const float pv = useTemporal ? (float)prev[y * ppitch + x] : 0.0f;
    dst[y * dpitch + x] = (T)vpp_round_clamp(
        vpp_hqdn3d_temporal(spatial, pv, thre, useTemporal), maxv);
}
// ---------------------------------------------------------------- curves
__kernel void vpp_curves(__global T* dst, __global const T* src, int w, int h,
                         int spitch, int dpitch, int preset, float amount, float maxv)
{
    const int x = get_global_id(0);
    const int y = get_global_id(1);
    if (x >= w || y >= h) return;
    const float v = vpp_curves_apply((float)src[y * spitch + x], maxv, preset, amount);
    dst[y * dpitch + x] = (T)vpp_round_clamp(v, maxv);
}

// --------------------------------------------------------------- sbmorph
__kernel void vpp_sbmorph(__global T* dst, __global const T* src, int w, int h,
                          int spitch, int dpitch, int radius, float thre, float maxv)
{
    const int x = get_global_id(0);
    const int y = get_global_id(1);
    if (x >= w || y >= h) return;
    const float p = (float)src[y * spitch + x];
    float sum = 0.0f, lo = 1e30f, hi = -1e30f;
    int cnt = 0;
    for (int dy = -radius; dy <= radius; ++dy) {
        const int yy = VPP_CLAMPX(y + dy, h - 1);
        for (int dx = -radius; dx <= radius; ++dx) {
            const float v = (float)src[yy * spitch + VPP_CLAMPX(x + dx, w - 1)];
            sum += v;
            lo = v < lo ? v : lo;
            hi = v > hi ? v : hi;
            ++cnt;
        }
    }
    const float mean = sum / (float)cnt;
    dst[y * dpitch + x] = (T)vpp_round_clamp(vpp_sbmorph_apply(p, mean, lo, hi, thre), maxv);
}

// ---------------------------------------------------------------- delogo
__kernel void vpp_delogo(__global T* dst, __global const T* src, int w, int h,
                         int spitch, int dpitch, int dx0, int dy0, int dw, int dh,
                         float maxv)
{
    const int x = get_global_id(0);
    const int y = get_global_id(1);
    if (x >= w || y >= h) return;
    if (x < dx0 || x >= dx0 + dw || y < dy0 || y >= dy0 + dh) {
        dst[y * dpitch + x] = src[y * spitch + x];
        return;
    }
    const int lx = VPP_CLAMPX(dx0 - 1, w - 1);
    const int rx = VPP_CLAMPX(dx0 + dw, w - 1);
    const int ty = VPP_CLAMPX(dy0 - 1, h - 1);
    const int by = VPP_CLAMPX(dy0 + dh, h - 1);
    const float v = vpp_delogo_apply((float)src[y * spitch + lx], (float)src[y * spitch + rx],
                                     (float)src[ty * spitch + x], (float)src[by * spitch + x],
                                     x - dx0, y - dy0, dw, dh);
    dst[y * dpitch + x] = (T)vpp_round_clamp(v, maxv);
}
// ------------------------------------------------------------ colorspace
__kernel void vpp_cs_luma(__global T* dst, __global const T* sy, __global const T* su,
                          __global const T* sv, int w, int h, int spitchY, int spitchC,
                          int dpitch, int subX, int subY, int hasC,
                          float m0, float m1, float m2, float off, float neutral, float maxv)
{
    const int x = get_global_id(0);
    const int y = get_global_id(1);
    if (x >= w || y >= h) return;

    const int cx = x >> subX, cy = y >> subY;
    const float yy = (float)sy[y * spitchY + x];
    const float u = hasC ? (float)su[cy * spitchC + cx] : neutral;
    const float v = hasC ? (float)sv[cy * spitchC + cx] : neutral;
    dst[y * dpitch + x] = (T)vpp_round_clamp(vpp_colorspace_mix(yy, u, v, m0, m1, m2, off), maxv);
}

__kernel void vpp_cs_chroma(__global T* du, __global T* dv, __global const T* sy,
                            __global const T* su, __global const T* sv,
                            int cw, int ch, int spitchY, int spitchC, int dpitchC,
                            int subX, int subY,
                            float u0, float u1, float u2, float uoff,
                            float v0, float v1, float v2, float voff, float maxv)
{
    const int x = get_global_id(0);
    const int y = get_global_id(1);
    if (x >= cw || y >= ch) return;

    const float yy = (float)sy[(y << subY) * spitchY + (x << subX)];
    const float u = (float)su[y * spitchC + x];
    const float v = (float)sv[y * spitchC + x];
    du[y * dpitchC + x] = (T)vpp_round_clamp(vpp_colorspace_mix(yy, u, v, u0, u1, u2, uoff), maxv);
    dv[y * dpitchC + x] = (T)vpp_round_clamp(vpp_colorspace_mix(yy, u, v, v0, v1, v2, voff), maxv);
}
// ------------------------------------------------------------------- knn
__kernel void vpp_knn(__global T* dst, __global const T* src,
                      int w, int h, int spitch, int dpitch,
                      int radius, int k, int maxd, float lerp, int dither, float maxv)
{
    const int x = get_global_id(0);
    const int y = get_global_id(1);
    if (x >= w || y >= h) return;

    const int p = (int)src[y * spitch + x];
    int lo = 0, hi = maxd;
    while (lo < hi) {
        const int mid = (lo + hi) / 2;
        int cnt = 0;
        for (int dy = -radius; dy <= radius; ++dy) {
            const int yy = VPP_CLAMPX(y + dy, h - 1);
            for (int dx = -radius; dx <= radius; ++dx) {
                if (dx == 0 && dy == 0) continue;
                const int xx = VPP_CLAMPX(x + dx, w - 1);
                const int diff = (int)src[yy * spitch + xx] - p;
                if ((diff < 0 ? -diff : diff) <= mid) ++cnt;
            }
        }
        if (cnt >= k) hi = mid; else lo = mid + 1;
    }

    int sum = 0, cnt = 0;
    for (int dy = -radius; dy <= radius; ++dy) {
        const int yy = VPP_CLAMPX(y + dy, h - 1);
        for (int dx = -radius; dx <= radius; ++dx) {
            if (dx == 0 && dy == 0) continue;
            const int xx = VPP_CLAMPX(x + dx, w - 1);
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

// -------------------------------------------------------------- nlmeans
__kernel void vpp_nlmeans(__global T* dst, __global const T* src,
                          int w, int h, int spitch, int dpitch,
                          int radius, float sigma, float threNorm, float lerp,
                          int dither, float maxv)
{
    const int x = get_global_id(0);
    const int y = get_global_id(1);
    if (x >= w || y >= h) return;

    const float p = (float)src[y * spitch + x];
    const float invMax = 1.0f / maxv;
    float wsum = 1.0f, vsum = p;
    for (int dy = -radius; dy <= radius; ++dy) {
        const int yy = VPP_CLAMPX(y + dy, h - 1);
        for (int dx = -radius; dx <= radius; ++dx) {
            if (dx == 0 && dy == 0) continue;
            const int xx = VPP_CLAMPX(x + dx, w - 1);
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
// ---------------------------------------------------------------- rotate
// sx/sy are derived from the destination position; dw/dh are the destination
// plane size, sw/sh the source plane size (swapped for 90 and 270).
__kernel void vpp_rotate(__global T* dst, __global const T* src,
                         int dw, int dh, int sw, int sh, int spitch, int dpitch,
                         int angle)
{
    const int x = get_global_id(0);
    const int y = get_global_id(1);
    if (x >= dw || y >= dh) return;

    int sx = x, sy = y;
    if (angle == 90) { sx = y; sy = dw - 1 - x; }
    else if (angle == 180) { sx = sw - 1 - x; sy = sh - 1 - y; }
    else if (angle == 270) { sx = sw - 1 - y; sy = x; }
    dst[y * dpitch + x] = src[sy * spitch + sx];
}

// ------------------------------------------------------------------ copy
__kernel void vpp_copy(__global T* dst, __global const T* src,
                       int w, int h, int spitch, int dpitch)
{
    const int x = get_global_id(0);
    const int y = get_global_id(1);
    if (x >= w || y >= h) return;
    dst[y * dpitch + x] = src[y * spitch + x];
}

// ----------------------------------------------------------------- level
__kernel void vpp_level(__global T* dst, __global const T* src,
                        int w, int h, int spitch, int dpitch,
                        float black, float white, float invGamma, float level, float maxv)
{
    const int x = get_global_id(0);
    const int y = get_global_id(1);
    if (x >= w || y >= h) return;
    const float v = vpp_level_apply((float)src[y * spitch + x], black, white, invGamma,
                                    level, maxv);
    dst[y * dpitch + x] = (T)vpp_round_clamp(v, maxv);
}

// -------------------------------------------------------------- contrast
__kernel void vpp_contrast(__global T* dst, __global const T* src,
                           int w, int h, int spitch, int dpitch,
                           float contrast, int adaptive, float mid, float maxv)
{
    const int x = get_global_id(0);
    const int y = get_global_id(1);
    if (x >= w || y >= h) return;

    const float p = (float)src[y * spitch + x];
    float mean = p;
    if (adaptive != 0) {
        float sum = 0.0f;
        for (int dy = -1; dy <= 1; ++dy) {
            const int yy = VPP_CLAMPX(y + dy, h - 1);
            for (int dx = -1; dx <= 1; ++dx) {
                const int xx = VPP_CLAMPX(x + dx, w - 1);
                sum += (float)src[yy * spitch + xx];
            }
        }
        mean = sum / 9.0f;
    }
    dst[y * dpitch + x] = (T)vpp_round_clamp(
        vpp_contrast_apply(p, mean, contrast, adaptive, mid), maxv);
}

// ---------------------------------------------------------------- shadow
__kernel void vpp_shadow(__global T* dst, __global const T* src,
                         int w, int h, int spitch, int dpitch,
                         float gain, float threshold, float maxv)
{
    const int x = get_global_id(0);
    const int y = get_global_id(1);
    if (x >= w || y >= h) return;

    const float p = (float)src[y * spitch + x];
    float sum = 0.0f;
    for (int dy = -1; dy <= 1; ++dy) {
        const int yy = VPP_CLAMPX(y + dy, h - 1);
        for (int dx = -1; dx <= 1; ++dx) {
            const int xx = VPP_CLAMPX(x + dx, w - 1);
            sum += (float)src[yy * spitch + xx];
        }
    }
    dst[y * dpitch + x] = (T)vpp_round_clamp(
        vpp_shadow_apply(p, sum / 9.0f, gain, threshold, maxv), maxv);
}

// ------------------------------------------------------------- edgelevel
__kernel void vpp_edgelevel(__global T* dst, __global const T* src,
                            int w, int h, int spitch, int dpitch,
                            float strength, float threshold, float maxv)
{
    const int x = get_global_id(0);
    const int y = get_global_id(1);
    if (x >= w || y >= h) return;

    const float p = (float)src[y * spitch + x];
    float sum = 0.0f;
    for (int dy = -1; dy <= 1; ++dy) {
        const int yy = VPP_CLAMPX(y + dy, h - 1);
        for (int dx = -1; dx <= 1; ++dx) {
            const int xx = VPP_CLAMPX(x + dx, w - 1);
            sum += (float)src[yy * spitch + xx];
        }
    }
    const float mean = sum / 9.0f;
    dst[y * dpitch + x] = (T)vpp_round_clamp(
        vpp_edgelevel_apply(p, mean, strength, threshold), maxv);
}

