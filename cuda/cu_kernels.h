// AviSynthVPPFilters - CUDA kernel launchers (internal header).
#pragma once

namespace vpp {
namespace cu {

// All pitches are expressed in pixels. `wide` selects the 16 bit kernel,
// `stream` is a cudaStream_t passed as void* so that this header stays free of
// CUDA headers.

void launchResizeAxis(void* dst, const void* src, int srcW, int srcH, int spitch,
                      int dstW, int dstH, int dpitch, int axis, float scale,
                      int cubic, float b, float c, float maxv, bool wide, void* stream);

void launchDeband(void* dst, const void* src, int w, int h, int spitch, int dpitch,
                  int r, float thre, float dither, unsigned int seed, float maxv,
                  bool wide, void* stream);

void launchSmooth(void* dst, const void* src, int w, int h, int spitch, int dpitch,
                  float weight, float maxv, bool wide, void* stream);

void launchTweakLuma(void* dst, const void* src, int w, int h, int spitch, int dpitch,
                     float bright, float cont, float mid, float invGamma, float maxv,
                     bool wide, void* stream);

void launchTweakChroma(void* dst, const void* src, int w, int h, int spitch, int dpitch,
                       float mid, float sat, float maxv, bool wide, void* stream);

void launchUnsharp(void* dst, const void* src, int w, int h, int spitch, int dpitch,
                   int radius, float strength, float threshold, float maxv,
                   bool wide, void* stream);

void launchEdgelevel(void* dst, const void* src, int w, int h, int spitch, int dpitch,
                     float strength, float threshold, float maxv, bool wide, void* stream);

void launchHqdn3d(void* dst, const void* src, const void* prev, int w, int h, int spitch,
                  int dpitch, int ppitch, float spatialK, float thre, int useTemporal,
                  float maxv, bool wide, void* stream);

void launchCurves(void* dst, const void* src, int w, int h, int spitch, int dpitch,
                  int preset, float amount, float maxv, bool wide, void* stream);

void launchSbmorph(void* dst, const void* src, int w, int h, int spitch, int dpitch,
                   int radius, float thre, float maxv, bool wide, void* stream);

void launchDelogo(void* dst, const void* src, int w, int h, int spitch, int dpitch,
                  int dx0, int dy0, int dw, int dh, float maxv, bool wide, void* stream);

void launchColorSpaceLuma(void* dst, const void* sy, const void* su, const void* sv,
                          int w, int h, int spitchY, int spitchC, int dpitch, int subX,
                          int subY, int hasC, float m0, float m1, float m2, float off,
                          float neutral, float maxv, bool wide, void* stream);

void launchColorSpaceChroma(void* du, void* dv, const void* sy, const void* su, const void* sv,
                            int cw, int ch, int spitchY, int spitchC, int dpitchC, int subX,
                            int subY, float u0, float u1, float u2, float uoff, float v0,
                            float v1, float v2, float voff, float maxv, bool wide, void* stream);

void launchKnn(void* dst, const void* src, int w, int h, int spitch, int dpitch,
               int radius, int k, int maxd, float lerp, int dither, float maxv,
               bool wide, void* stream);

void launchNlmeans(void* dst, const void* src, int w, int h, int spitch, int dpitch,
                   int radius, float sigma, float threNorm, float lerp, int dither,
                   float maxv, bool wide, void* stream);

void launchRotate(void* dst, const void* src, int dw, int dh, int sw, int sh,
                  int spitch, int dpitch, int angle, bool wide, void* stream);

void launchCopy(void* dst, const void* src, int w, int h, int spitch, int dpitch,
                bool wide, void* stream);

void launchLevel(void* dst, const void* src, int w, int h, int spitch, int dpitch,
                 float black, float white, float invGamma, float level, float maxv,
                 bool wide, void* stream);

void launchContrast(void* dst, const void* src, int w, int h, int spitch, int dpitch,
                    float contrast, int adaptive, float mid, float maxv,
                    bool wide, void* stream);

void launchShadow(void* dst, const void* src, int w, int h, int spitch, int dpitch,
                  float gain, float threshold, float maxv, bool wide, void* stream);

} // namespace cu
} // namespace vpp
