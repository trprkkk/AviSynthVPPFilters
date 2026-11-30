// AviSynthVPPFilters - shared, backend independent filter math.
// This header is C99 clean so that it can be included by:
//   * the CPU reference implementation  (plain C++)
//   * the CUDA kernels                  (nvcc, __host__ __device__)
//   * the OpenCL kernels                (OpenCL C, via -I include path)
// Keeping one implementation of the math guarantees that the CPU reference,
// the CUDA path and the OpenCL path stay numerically comparable.
#ifndef VPP_MATH_H
#define VPP_MATH_H

#if defined(__CUDACC__)
#  define VPP_FN __host__ __device__ __forceinline__
#elif defined(__OPENCL_VERSION__)
#  define VPP_FN static inline
#else
#  define VPP_FN static inline
#endif

// OpenCL C only has the unsuffixed float maths functions, C/C++/CUDA want the
// C99 float suffix.
#if defined(__OPENCL_VERSION__)
#  define VPP_POW pow
#  define VPP_FLOOR floor
#  define VPP_EXP exp
#else
#  define VPP_POW powf
#  define VPP_FLOOR floorf
#  define VPP_EXP expf
#endif

VPP_FN float vpp_clampf(float v, float lo, float hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

VPP_FN float vpp_sat(float v) {
    return vpp_clampf(v, 0.0f, 1.0f);
}

VPP_FN int vpp_clampi(int v, int lo, int hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

VPP_FN float vpp_lerp(float a, float b, float t) {
    return a + (b - a) * t;
}

// Round to nearest and clamp into [0, maxv]; result is used as a pixel value.
VPP_FN int vpp_round_clamp(float v, float maxv) {
    const float c = vpp_clampf(v, 0.0f, maxv) + 0.5f;
    return (int)c;
}

// Deterministic integer hash (lowbias32).
VPP_FN unsigned int vpp_hash32(unsigned int x) {
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    x ^= x >> 16;
    return x;
}

// Deterministic per-pixel noise in [0,1].
VPP_FN float vpp_noise01(int x, int y, unsigned int seed) {
    const unsigned int h = vpp_hash32((unsigned int)(x * 1973 + y * 9277)
                                      + seed * 26699u + 0x9e3779b9u);
    return (float)(h & 0x00ffffffu) * (1.0f / 16777215.0f);
}

// Keys cubic convolution weight (Mitchell-Netravali family).
VPP_FN float vpp_cubic_weight(float t, float b, float c) {
    const float a = t < 0.0f ? -t : t;
    if (a < 1.0f) {
        const float t2 = a * a;
        const float t3 = t2 * a;
        return ((12.0f - 9.0f * b - 6.0f * c) * t3
              + (-18.0f + 12.0f * b + 6.0f * c) * t2
              + (6.0f - 2.0f * b)) * (1.0f / 6.0f);
    }
    if (a < 2.0f) {
        const float t2 = a * a;
        const float t3 = t2 * a;
        return ((-b - 6.0f * c) * t3
              + (6.0f * b + 30.0f * c) * t2
              + (-12.0f * b - 48.0f * c) * a
              + (8.0f * b + 24.0f * c)) * (1.0f / 6.0f);
    }
    return 0.0f;
}

// ---- parameter normalisation (shared by every backend) --------------------

// NVEncC/QSVEncC --vpp-deband range (1..63) -> sampling radius in pixels.
VPP_FN int vpp_deband_radius(int range) {
    int r = range / 8;
    if (r < 1) r = 1;
    if (r > 4) r = 4;
    return r;
}

// ---- per pixel formulas --------------------------------------------------

VPP_FN float vpp_smooth_mix(float p, float mean, float weight) {
    return p + (mean - p) * weight;
}

VPP_FN float vpp_tweak_luma(float v, float bright, float cont, float mid,
                            float invGamma, float maxv) {
    float x = v + bright;
    x = (x - mid) * cont + mid;
    x = vpp_sat(x / maxv);
    return maxv * VPP_POW(x, invGamma);
}

VPP_FN float vpp_tweak_chroma(float v, float mid, float sat) {
    return mid + (v - mid) * sat;
}

// Unsharp mask: the "flat enough to skip" test is made on the integer window
// sum, so every backend takes exactly the same branch. Comparing
// |p - sum/count| against the threshold in floating point would depend on the
// last bit of the division and could flip per compiler.
VPP_FN float vpp_unsharp_apply(int p, int isum, int count, float strength,
                               float threshold) {
    const int pc = p * count;
    const int ad = isum >= pc ? isum - pc : pc - isum;
    if ((float)ad < threshold * (float)count) return (float)p;
    const float blur = (float)isum / (float)count;
    return (float)p + ((float)p - blur) * strength;
}

// --vpp-level: maps [black, white] onto [0, level] in gamma space.
VPP_FN float vpp_level_apply(float v, float black, float white, float invGamma,
                             float level, float maxv) {
    const float range = white - black;
    if (range <= 0.0f) return v;
    float t = vpp_sat((v - black) / range);
    t = VPP_POW(t, invGamma);
    return t * level * maxv;
}

// --vpp-contrast: contrast > 1 pushes values away from mid (adaptive == 0) or
// away from the local neighbourhood mean (adaptive != 0).
VPP_FN float vpp_contrast_apply(float v, float mean, float contrast, int adaptive,
                                float mid) {
    if (adaptive != 0) return v + (v - mean) * (contrast - 1.0f);
    return mid + (v - mid) * contrast;
}

// --vpp-shadow: t falls from 1 at the darkest local mean to 0 at threshold and
// gain is the fraction of the remaining head room added at pure black.
VPP_FN float vpp_shadow_apply(float v, float mean, float gain, float threshold,
                              float maxv) {
    if (threshold <= 0.0f || gain <= 0.0f) return v;
    const float t = vpp_sat((threshold - mean) / threshold);
    return v + t * t * gain * (maxv - v);
}

// --vpp-hqdn3d: spatial strength (0..10) -> blend factor towards the 3x3 mean.
VPP_FN float vpp_hqdn3d_spatial_k(float spatial) {
    return vpp_clampf(spatial * 0.1f, 0.0f, 1.0f);
}

// --vpp-hqdn3d: motion adaptive temporal blend against the previous output.
VPP_FN float vpp_hqdn3d_temporal(float cur, float prev, float thre, int useTemporal) {
    if (useTemporal == 0) return cur;
    const float d = cur - prev;
    if (d > thre || d < -thre) return cur;
    return prev + d * 0.5f;
}

// --vpp-curves: preset tone curve, 'amount' blends it with the identity.
VPP_FN float vpp_curves_apply(float v, float maxv, int preset, float amount) {
    const float x = v / maxv;
    float y = x;
    if (preset == 1) y = VPP_POW(x, 0.85f);
    else if (preset == 2) y = VPP_POW(x, 1.15f);
    else if (preset == 3) y = x * x * (3.0f - 2.0f * x);
    else if (preset == 4) y = 1.0f - x;
    return (x + (y - x) * amount) * maxv;
}

// --vpp-sbmorph: average flat areas, leave anything with a larger range alone.
VPP_FN float vpp_sbmorph_apply(float v, float mean, float lo, float hi, float thresh) {
    if (hi - lo > thresh) return v;
    return mean;
}

// --vpp-delogo: blend the horizontal and vertical interpolation between the
// pixels that surround the rectangle.
VPP_FN float vpp_delogo_apply(float left, float right, float top, float bottom,
                              int x, int y, int w, int h) {
    const float tx = (float)(x + 1) / (float)(w + 2);
    const float ty = (float)(y + 1) / (float)(h + 2);
    return 0.5f * ((left + (right - left) * tx) + (top + (bottom - top) * ty));
}

// --vpp-colorspace: one row of the YUV -> YUV matrix.
VPP_FN float vpp_colorspace_mix(float y, float u, float v, float m0, float m1, float m2,
                                float off) {
    return m0 * y + m1 * u + m2 * v + off;
}

VPP_FN float vpp_absf(float v) {
    return v < 0.0f ? -v : v;
}

// ---- denoise --------------------------------------------------------------

// Number of neighbours inside a radius window, centre excluded.
VPP_FN int vpp_window_count(int radius) {
    const int n = radius * 2 + 1;
    return n * n - 1;
}

// --vpp-knn: strength is the fraction of the neighbourhood that is averaged.
VPP_FN int vpp_knn_count(float strength, int neighbours) {
    int k = (int)(strength * (float)neighbours + 0.5f);
    if (k < 1) k = 1;
    if (k > neighbours) k = neighbours;
    return k;
}

// --vpp-knn: thre is given in 8 bit units; 0 disables the cutoff.
VPP_FN int vpp_knn_maxdiff(float thre, float maxv) {
    const int limit = (int)maxv;
    if (thre <= 0.0f) return limit;
    int t = (int)(thre * (maxv / 255.0f) + 0.5f);
    if (t > limit) t = limit;
    if (t < 0) t = 0;
    return t;
}

// Gaussian similarity weight on the pixel difference. thre <= 0 disables the
// hard cutoff.
VPP_FN float vpp_nlmeans_weight(float diff, float sigma, float invMax, float threNorm) {
    const float d = vpp_absf(diff) * invMax;
    if (threNorm > 0.0f && d > threNorm) return 0.0f;
    const float t = d / sigma;
    return VPP_EXP(-0.5f * t * t);
}

// Shared tail of the denoisers: blend with the original pixel and apply the
// optional offset dither (deterministic per pixel, so every backend agrees).
VPP_FN float vpp_denoise_blend(float v, float avg, float lerp, int x, int y, int dither) {
    float r = v + (avg - v) * lerp;
    if (dither != 0) r += vpp_noise01(x, y, 0x51ed2701u) - 0.5f;
    return r;
}

VPP_FN float vpp_edgelevel_apply(float p, float mean, float strength, float threshold) {
    const float d = p - mean;
    const float ad = d < 0.0f ? -d : d;
    if (ad <= threshold) return p;
    const float ex = (ad - threshold) * strength;
    return d > 0.0f ? p + ex : p - ex;
}

#endif // VPP_MATH_H

