#include "vpp_params.h"

#include <cctype>
#include <cstdlib>

namespace vpp {

bool FilterSpec::has(const std::string& key) const {
    return find(key) != nullptr;
}

const std::string* FilterSpec::find(const std::string& key) const {
    for (const auto& kv : opts) {
        if (kv.first == key) return &kv.second;
    }
    return nullptr;
}

std::string FilterSpec::str(const std::string& key, const std::string& def) const {
    const std::string* v = find(key);
    return v ? *v : def;
}

int FilterSpec::getInt(const std::string& key, int def) const {
    const std::string* v = find(key);
    if (!v) return def;
    char* end = nullptr;
    const long n = std::strtol(v->c_str(), &end, 10);
    return (end && *end == 0) ? static_cast<int>(n) : def;
}

double FilterSpec::getDouble(const std::string& key, double def) const {
    const std::string* v = find(key);
    if (!v) return def;
    char* end = nullptr;
    const double d = std::strtod(v->c_str(), &end);
    return (end && *end == 0) ? d : def;
}

bool FilterSpec::getBool(const std::string& key, bool def) const {
    const std::string* v = find(key);
    if (!v) return def;
    const std::string s = *v;
    if (s == "true" || s == "1" || s == "yes") return true;
    if (s == "false" || s == "0" || s == "no") return false;
    return def;
}

std::string FilterSpec::toString() const {
    std::string s = "--vpp-" + name;
    for (const auto& kv : opts) {
        s += " " + kv.first + "=" + kv.second;
    }
    return s;
}

bool parseFilterChain(const std::string& text, std::vector<FilterSpec>& out, std::string& err) {
    out.clear();
    size_t i = 0;
    while (i < text.size()) {
        while (i < text.size() && std::isspace(static_cast<unsigned char>(text[i]))) ++i;
        if (i >= text.size()) break;
        size_t j = i;
        while (j < text.size() && !std::isspace(static_cast<unsigned char>(text[j]))) ++j;
        const std::string tok = text.substr(i, j - i);
        i = j;
        if (tok.size() > 2 && tok[0] == 45 && tok[1] == 45) {
            std::string name = tok.substr(2);
            if (name.compare(0, 4, "vpp-") == 0) name = name.substr(4);
            FilterSpec spec;
            spec.name = name;
            out.push_back(spec);
            continue;
        }
        if (out.empty()) {
            err = "option '" + tok + "' appears before any filter";
            return false;
        }
        const size_t eq = tok.find(61);
        if (eq == std::string::npos) {
            out.back().opts.emplace_back(tok, "1");
        } else {
            out.back().opts.emplace_back(tok.substr(0, eq), tok.substr(eq + 1));
        }
    }
    if (out.empty()) {
        err = "no filter specified";
        return false;
    }
    return true;
}

static bool checkInt(const FilterSpec& spec, const char* key, int lo, int hi, int& value, std::string& err) {
    if (!spec.has(key)) return true;
    const int v = spec.getInt(key, value);
    if (v < lo || v > hi) {
        err = std::string("--vpp-") + spec.name + ": " + key + " must be in ["
            + std::to_string(lo) + "," + std::to_string(hi) + "]";
        return false;
    }
    value = v;
    return true;
}

static bool checkDouble(const FilterSpec& spec, const char* key, double lo, double hi, double& value, std::string& err) {
    if (!spec.has(key)) return true;
    const double v = spec.getDouble(key, value);
    if (v < lo || v > hi) {
        err = std::string("--vpp-") + spec.name + ": " + key + " must be in ["
            + std::to_string(lo) + "," + std::to_string(hi) + "]";
        return false;
    }
    value = v;
    return true;
}

bool parseResize(const FilterSpec& spec, const Format& in, ResizeParam& out, std::string& err) {
    out = ResizeParam();
    out.width = spec.getInt("width", in.width);
    out.height = spec.getInt("height", in.height);
    if (out.width <= 0 || out.height <= 0) {
        err = "--vpp-resize: width and height must be positive";
        return false;
    }
    const std::string algo = spec.str("algo", "bicubic");
    if (algo == "bilinear" || algo == "linear") {
        out.cubic = false;
    } else if (algo == "bicubic" || algo == "cubic") {
        out.cubic = true;
    } else if (algo == "mitchell") {
        out.cubic = true;
        out.b = 1.0 / 3.0;
        out.c = 1.0 / 3.0;
    } else if (algo == "sharpbicubic") {
        out.cubic = true;
        out.b = 0.0;
        out.c = 0.75;
    } else {
        err = "--vpp-resize: unknown algo '" + algo + "' (bilinear|bicubic|mitchell|sharpbicubic)";
        return false;
    }
    if (!checkDouble(spec, "b", 0.0, 1.0, out.b, err)) return false;
    if (!checkDouble(spec, "c", 0.0, 1.0, out.c, err)) return false;
    return true;
}

bool parseDeband(const FilterSpec& spec, DebandParam& out, std::string& err) {
    out = DebandParam();
    if (!checkInt(spec, "range", 1, 63, out.range, err)) return false;
    if (!checkInt(spec, "thre", 0, 255, out.thre, err)) return false;
    if (!checkInt(spec, "dither", 0, 255, out.dither, err)) return false;
    if (!checkInt(spec, "seed", 0, 65535, out.seed, err)) return false;
    return true;
}

bool parseSmooth(const FilterSpec& spec, SmoothParam& out, std::string& err) {
    out = SmoothParam();
    if (!checkInt(spec, "strength", 0, 100, out.strength, err)) return false;
    return true;
}

bool parseTweak(const FilterSpec& spec, TweakParam& out, std::string& err) {
    out = TweakParam();
    if (!checkDouble(spec, "bright", -255.0, 255.0, out.bright, err)) return false;
    if (!checkDouble(spec, "cont", 0.0, 10.0, out.cont, err)) return false;
    if (!checkDouble(spec, "gamma", 0.1, 10.0, out.gamma, err)) return false;
    if (!checkDouble(spec, "sat", 0.0, 10.0, out.sat, err)) return false;
    return true;
}

bool parseUnsharp(const FilterSpec& spec, UnsharpParam& out, std::string& err) {
    out = UnsharpParam();
    if (!checkDouble(spec, "strength", 0.0, 10.0, out.strength, err)) return false;
    if (!checkInt(spec, "threshold", 0, 255, out.threshold, err)) return false;
    if (!checkInt(spec, "radius", 1, 5, out.radius, err)) return false;
    return true;
}

bool parseEdgelevel(const FilterSpec& spec, EdgelevelParam& out, std::string& err) {
    out = EdgelevelParam();
    if (!checkDouble(spec, "strength", 0.0, 100.0, out.strength, err)) return false;
    if (!checkInt(spec, "threshold", 0, 255, out.threshold, err)) return false;
    return true;
}

bool parseLevel(const FilterSpec& spec, LevelParam& out, std::string& err) {
    out = LevelParam();
    if (!checkDouble(spec, "level", 0.0, 1.0, out.level, err)) return false;
    if (!checkDouble(spec, "black", 0.0, 1.0, out.black, err)) return false;
    if (!checkDouble(spec, "white", 0.0, 1.0, out.white, err)) return false;
    if (!checkDouble(spec, "gamma", 0.1, 10.0, out.gamma, err)) return false;
    if (out.white <= out.black) {
        err = "--vpp-level: white must be greater than black";
        return false;
    }
    return true;
}

bool parseContrast(const FilterSpec& spec, ContrastParam& out, std::string& err) {
    out = ContrastParam();
    if (!checkDouble(spec, "contrast", 0.0, 2.0, out.contrast, err)) return false;
    if (!checkInt(spec, "adaptive", 0, 1, out.adaptive, err)) return false;
    return true;
}

bool parseRotate(const FilterSpec& spec, RotateParam& out, std::string& err) {
    out = RotateParam();
    int angle = 0;
    for (const auto& kv : spec.opts) {
        if (kv.first == "angle") {
            angle = spec.getInt("angle", 0);
        } else if (!kv.first.empty()
                   && std::isdigit(static_cast<unsigned char>(kv.first[0]))) {
            // "--vpp-rotate 90": a bare number is stored as an option name.
            angle = std::atoi(kv.first.c_str());
        } else {
            err = "--vpp-rotate: unknown option '" + kv.first + "'";
            return false;
        }
    }
    if (angle != 0 && angle != 90 && angle != 180 && angle != 270) {
        err = "--vpp-rotate: angle must be 0, 90, 180 or 270";
        return false;
    }
    out.angle = angle;
    return true;
}

namespace {

bool matrixFromName(const std::string& s, int& out) {
    if (s == "bt601" || s == "smpte170m" || s == "bt470bg") { out = 0; return true; }
    if (s == "bt709") { out = 1; return true; }
    if (s == "bt2020" || s == "bt2020nc" || s == "bt2020c") { out = 2; return true; }
    return false;
}

bool rangeFromName(const std::string& s, int& out) {
    if (s == "limited" || s == "tv") { out = 0; return true; }
    if (s == "full" || s == "pc") { out = 1; return true; }
    return false;
}

} // namespace

bool parseColorspace(const FilterSpec& spec, ColorSpaceParam& out, std::string& err) {
    out = ColorSpaceParam();
    bool haveTarget = false;
    for (const auto& kv : spec.opts) {
        const std::string& k = kv.first;
        if (k == "matrix") {
            if (!matrixFromName(kv.second, out.matrix)) {
                err = "--vpp-colorspace: unknown matrix '" + kv.second + "'";
                return false;
            }
            haveTarget = true;
        } else if (k == "range") {
            if (!rangeFromName(kv.second, out.range)) {
                err = "--vpp-colorspace: unknown range '" + kv.second + "'";
                return false;
            }
            haveTarget = true;
        } else if (k == "srcmatrix") {
            if (!matrixFromName(kv.second, out.srcMatrix)) {
                err = "--vpp-colorspace: unknown srcmatrix '" + kv.second + "'";
                return false;
            }
        } else if (k == "srcrange") {
            if (!rangeFromName(kv.second, out.srcRange)) {
                err = "--vpp-colorspace: unknown srcrange '" + kv.second + "'";
                return false;
            }
        } else {
            err = "--vpp-colorspace: unknown option '" + k + "'";
            return false;
        }
    }
    if (!haveTarget) {
        err = "--vpp-colorspace: needs a target matrix= or range=";
        return false;
    }
    return true;
}

bool computeColorSpace(double maxv, const ColorSpaceParam& prm, ColorSpaceCoeff& out) {
    // Luma coefficients per matrix (Kr, Kb).
    static const double kKr[3] = { 0.299, 0.2126, 0.2627 };
    static const double kKb[3] = { 0.114, 0.0722, 0.0593 };
    if (prm.matrix < 0 || prm.matrix > 2 || prm.srcMatrix < 0 || prm.srcMatrix > 2) return false;

    const double sc = maxv / 255.0;
    // Source normalisation: pixel value -> 0..1 (Y) and -0.5..0.5 (U,V).
    const double sy0 = (prm.srcRange ? 0.0 : 16.0 * sc);
    const double syr = (prm.srcRange ? 255.0 : 219.0) * sc;
    const double sc0 = 128.0 * sc;
    const double scr = (prm.srcRange ? 255.0 : 224.0) * sc;
    // Target scaling back to pixels.
    const double ty0 = (prm.range ? 0.0 : 16.0 * sc);
    const double tyr = (prm.range ? 255.0 : 219.0) * sc;
    const double tc0 = 128.0 * sc;
    const double tcr = (prm.range ? 255.0 : 224.0) * sc;

    const double kr = kKr[prm.srcMatrix], kb = kKb[prm.srcMatrix];
    const double kg = 1.0 - kr - kb;
    // YUV -> RGB in normalised units: R = y + 2(1-Kr) v, B = y + 2(1-Kb) u.
    const double rv = 2.0 * (1.0 - kr);
    const double bu = 2.0 * (1.0 - kb);
    const double gu = -2.0 * kb * (1.0 - kb) / kg;
    const double gv = -2.0 * kr * (1.0 - kr) / kg;
    // rows are R, G, B over (y, u, v)
    const double fwd[9] = { 1, 0, rv,
                            1, gu, gv,
                            1, bu, 0 };

    const double Kr = kKr[prm.matrix], Kb = kKb[prm.matrix];
    // RGB -> YUV: y2 = Kr r + Kg g + Kb b
    const double Kg = 1.0 - Kr - Kb;
    const double ub = 1.0 / (2.0 * (1.0 - Kb));
    const double vr = 1.0 / (2.0 * (1.0 - Kr));
    // rows are Y, U, V over (r, g, b)
    const double inv[9] = { Kr, Kg, Kb,
                            -Kr * ub, -Kg * ub, (1.0 - Kb) * ub,
                            (1.0 - Kr) * vr, -Kg * vr, -Kb * vr };

    // mix = inv * fwd  (3x3) on normalised channels, so identity when the
    // matrices match.
    double mix[9];
    for (int i = 0; i < 3; ++i) {
        for (int j = 0; j < 3; ++j) {
            mix[i * 3 + j] = inv[i * 3 + 0] * fwd[0 * 3 + j]
                           + inv[i * 3 + 1] * fwd[1 * 3 + j]
                           + inv[i * 3 + 2] * fwd[2 * 3 + j];
        }
    }
    // The kernels work on raw pixel values, so column j has to carry the source
    // range (1/syr for luma, 1/scr for chroma) and row i the target range.
    for (int i = 0; i < 3; ++i) {
        const double tr = (i == 0) ? tyr : tcr;
        out.m[i * 3 + 0] = mix[i * 3 + 0] * tr / syr;
        out.m[i * 3 + 1] = mix[i * 3 + 1] * tr / scr;
        out.m[i * 3 + 2] = mix[i * 3 + 2] * tr / scr;
    }
    // Black / centre levels of the source, in normalised units.
    const double srcOff[3] = { -sy0 / syr, -sc0 / scr, -sc0 / scr };
    double oy[3] = { 0, 0, 0 };
    for (int i = 0; i < 3; ++i) {
        oy[i] = mix[i * 3 + 0] * srcOff[0] + mix[i * 3 + 1] * srcOff[1]
              + mix[i * 3 + 2] * srcOff[2];
    }
    // Offset back in pixel units, including the target levels.
    out.off[0] = oy[0] * tyr + ty0;
    out.off[1] = oy[1] * tcr + tc0;
    out.off[2] = oy[2] * tcr + tc0;
    return true;
}

bool parseHqdn3d(const FilterSpec& spec, Hqdn3dParam& out, std::string& err) {
    out = Hqdn3dParam();
    if (!checkDouble(spec, "spatial", 0.0, 10.0, out.spatial, err)) return false;
    if (!checkDouble(spec, "temporal", 0.0, 10.0, out.temporal, err)) return false;
    return true;
}

bool parseCurves(const FilterSpec& spec, CurvesParam& out, std::string& err) {
    out = CurvesParam();
    for (const auto& kv : spec.opts) {
        if (kv.first == "preset") {
            const std::string& v = kv.second;
            if (v == "none") out.preset = 0;
            else if (v == "lighter") out.preset = 1;
            else if (v == "darker") out.preset = 2;
            else if (v == "contrast") out.preset = 3;
            else if (v == "negative") out.preset = 4;
            else {
                err = "--vpp-curves: unknown preset '" + v + "'";
                return false;
            }
        } else if (kv.first == "all") {
            if (!checkDouble(spec, "all", 0.0, 1.0, out.all, err)) return false;
        } else {
            err = "--vpp-curves: unknown option '" + kv.first + "'";
            return false;
        }
    }
    if (out.preset == 0 && out.all == 1.0) {
        err = "--vpp-curves: preset= is required";
        return false;
    }
    return true;
}

bool parseSbmorph(const FilterSpec& spec, SbmorphParam& out, std::string& err) {
    out = SbmorphParam();
    if (!checkInt(spec, "radius", 1, 3, out.radius, err)) return false;
    if (!checkDouble(spec, "thresh", 0.0, 255.0, out.thresh, err)) return false;
    return true;
}

bool parseDelogo(const FilterSpec& spec, DelogoParam& out, std::string& err) {
    out = DelogoParam();
    if (!checkInt(spec, "x", 0, 65535, out.x, err)) return false;
    if (!checkInt(spec, "y", 0, 65535, out.y, err)) return false;
    if (!checkInt(spec, "w", 0, 65535, out.w, err)) return false;
    if (!checkInt(spec, "h", 0, 65535, out.h, err)) return false;
    if (out.w <= 0 || out.h <= 0) {
        err = "--vpp-delogo: w= and h= are required";
        return false;
    }
    return true;
}

bool parseKnn(const FilterSpec& spec, KnnParam& out, std::string& err) {
    out = KnnParam();
    if (!checkInt(spec, "radius", 1, 4, out.radius, err)) return false;
    if (!checkDouble(spec, "strength", 0.0, 1.0, out.strength, err)) return false;
    if (!checkDouble(spec, "lerp", 0.0, 1.0, out.lerp, err)) return false;
    if (!checkDouble(spec, "thre", 0.0, 255.0, out.thre, err)) return false;
    if (!checkInt(spec, "dither", 0, 1, out.dither, err)) return false;
    return true;
}

bool parseNlmeans(const FilterSpec& spec, NlmeansParam& out, std::string& err) {
    out = NlmeansParam();
    if (!checkInt(spec, "radius", 1, 4, out.radius, err)) return false;
    if (!checkDouble(spec, "strength", 0.001, 1.0, out.strength, err)) return false;
    if (!checkDouble(spec, "lerp", 0.0, 1.0, out.lerp, err)) return false;
    if (!checkDouble(spec, "thre", 0.0, 255.0, out.thre, err)) return false;
    if (!checkInt(spec, "dither", 0, 1, out.dither, err)) return false;
    return true;
}

bool parseShadow(const FilterSpec& spec, ShadowParam& out, std::string& err) {
    out = ShadowParam();
    if (!checkInt(spec, "depth", 0, 100, out.depth, err)) return false;
    if (!checkInt(spec, "threshold", 0, 100, out.threshold, err)) return false;
    return true;
}

} // namespace vpp
