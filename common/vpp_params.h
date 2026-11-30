// AviSynthVPPFilters - filter specification and parameter blocks.
#pragma once

#include <string>
#include <utility>
#include <vector>

#include "vpp_types.h"

namespace vpp {

// One " --vpp-xxx key=value ... " block.
struct FilterSpec {
    std::string name;
    std::vector<std::pair<std::string, std::string>> opts;

    bool has(const std::string& key) const;
    const std::string* find(const std::string& key) const;
    std::string str(const std::string& key, const std::string& def) const;
    int getInt(const std::string& key, int def) const;
    double getDouble(const std::string& key, double def) const;
    bool getBool(const std::string& key, bool def) const;
    std::string toString() const;
};

// Parses " --vpp-deband range=20 --vpp-unsharp strength=0.8 " into specs.
// A token that does not start with "--" is treated as key=value for the last
// filter, so both of these are accepted:
//     --vpp-deband range=20 thre=15
//     --vpp-deband range=20 --vpp-deband thre=15     (second block wins)
bool parseFilterChain(const std::string& text, std::vector<FilterSpec>& out, std::string& err);

struct ResizeParam {
    int width = 0;      // 0 = keep
    int height = 0;     // 0 = keep
    bool cubic = true;
    double b = 1.0 / 3.0;
    double c = 1.0 / 3.0;
};

struct DebandParam {
    int range = 15;
    int thre = 15;
    int dither = 15;
    int seed = 0;
};

struct SmoothParam {
    int strength = 15;
};

struct TweakParam {
    double bright = 0.0;
    double cont = 1.0;
    double gamma = 1.0;
    double sat = 1.0;
};

struct UnsharpParam {
    double strength = 0.5;
    int threshold = 8;
    int radius = 3;
};

struct EdgelevelParam {
    double strength = 5.0;
    int threshold = 20;
};

// --vpp-level: maps the input range [black, white] onto [0, level], with gamma.
// The values are fractions of the full range, so the filter is bit depth
// independent.
struct LevelParam {
    double level = 1.0;
    double black = 0.0;
    double white = 1.0;
    double gamma = 1.0;
};

// --vpp-contrast: global contrast around the mid point, or - with adaptive=1 -
// local contrast around the 3x3 neighbourhood mean.
struct ContrastParam {
    double contrast = 1.0;
    int adaptive = 0;
};

// --vpp-colorspace: matrix / range conversion. matrix/range are the target
// colorimetry, srcmatrix/srcrange what the input is assumed to use. Like
// NVEncC the input defaults to BT.709 / limited.
struct ColorSpaceParam {
    int matrix = 0;     // target: 0 = bt601, 1 = bt709, 2 = bt2020
    int range = 0;      // target: 0 = limited, 1 = full
    int srcMatrix = 1;  // source: 0 = bt601, 1 = bt709, 2 = bt2020
    int srcRange = 0;   // source: 0 = limited, 1 = full
};

// 3x3 matrix + offset that maps (Y,U,V) pixel values onto (Y,U,V) pixel values.
struct ColorSpaceCoeff {
    double m[9] = { 1, 0, 0, 0, 1, 0, 0, 0, 1 };
    double off[3] = { 0, 0, 0 };
};

// --vpp-curves: preset tone curve. 0 = none, 1 = lighter, 2 = darker,
// 3 = contrast, 4 = negative.  'all' blends the curve with the identity.
struct CurvesParam {
    int preset = 0;
    double all = 1.0;
};

// --vpp-sbmorph: smooths flat areas only. thresh is the maximum local range
// (in 8 bit units) that is still treated as flat.
struct SbmorphParam {
    int radius = 2;
    double thresh = 15.0;
};

// --vpp-delogo: fills the x/y/w/h rectangle by interpolating the surrounding
// rows and columns (luma only).
struct DelogoParam {
    int x = 0;
    int y = 0;
    int w = 0;
    int h = 0;
};

// --vpp-knn: edge preserving denoise. The k nearest neighbours by pixel value
// inside the radius window are averaged, where k = strength * neighbour count.
// lerp blends the result with the original pixel, thre (8 bit units, 0 = off)
// rejects neighbours whose difference is larger than the threshold.
struct KnnParam {
    int radius = 2;
    double strength = 0.08;
    double lerp = 1.0;
    double thre = 4.0;
    int dither = 0;
};

// --vpp-nlmeans: simplified non local means - the similarity weight is taken
// from the pixel difference instead of a patch distance. strength is the sigma
// of the gaussian weight (fraction of the full range).
struct NlmeansParam {
    int radius = 2;
    double strength = 0.05;
    double lerp = 1.0;
    double thre = 0.0;
    int dither = 0;
};

// --vpp-hqdn3d: 3x3 spatial prefilter plus a motion adaptive temporal blend
// against the previous output frame. spatial/temporal are 0..10; temporal is
// the largest difference (in 8 bit units) that is still averaged.
struct Hqdn3dParam {
    double spatial = 3.0;
    double temporal = 3.0;
};

// --vpp-rotate: clockwise rotation by 0/90/180/270 degrees.
struct RotateParam {
    int angle = 0;
};

// --vpp-shadow: lifts dark areas. depth is how much of the remaining head room
// is added at pure black, threshold (8 bit units) is where the lift fades out.
struct ShadowParam {
    int depth = 50;
    int threshold = 50;
};

bool parseResize(const FilterSpec& spec, const Format& in, ResizeParam& out, std::string& err);
bool parseDeband(const FilterSpec& spec, DebandParam& out, std::string& err);
bool parseSmooth(const FilterSpec& spec, SmoothParam& out, std::string& err);
bool parseTweak(const FilterSpec& spec, TweakParam& out, std::string& err);
bool parseUnsharp(const FilterSpec& spec, UnsharpParam& out, std::string& err);
bool parseEdgelevel(const FilterSpec& spec, EdgelevelParam& out, std::string& err);
bool parseLevel(const FilterSpec& spec, LevelParam& out, std::string& err);
bool parseContrast(const FilterSpec& spec, ContrastParam& out, std::string& err);
bool parseShadow(const FilterSpec& spec, ShadowParam& out, std::string& err);
bool parseRotate(const FilterSpec& spec, RotateParam& out, std::string& err);
bool parseHqdn3d(const FilterSpec& spec, Hqdn3dParam& out, std::string& err);
bool parseColorspace(const FilterSpec& spec, ColorSpaceParam& out, std::string& err);
bool computeColorSpace(double maxv, const ColorSpaceParam& prm, ColorSpaceCoeff& out);
bool parseCurves(const FilterSpec& spec, CurvesParam& out, std::string& err);
bool parseSbmorph(const FilterSpec& spec, SbmorphParam& out, std::string& err);
bool parseDelogo(const FilterSpec& spec, DelogoParam& out, std::string& err);
bool parseKnn(const FilterSpec& spec, KnnParam& out, std::string& err);
bool parseNlmeans(const FilterSpec& spec, NlmeansParam& out, std::string& err);

} // namespace vpp
