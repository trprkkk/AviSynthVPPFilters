# AviSynthVPPFilters - backend independent wrappers for AvsCLVpp.dll / AvsNVVpp.dll.
#
#   LoadPlugin("AvsCLVpp.dll")   # and/or LoadPlugin("AvsNVVpp.dll")
#   Import("AviSynthVPPFilters.avsi")
#   VppUseBackend("cl")         # "cl" = OpenCL, "nv" = CUDA (default)
#   ColorBars(1280, 720, "YV12")
#   VppUnsharp(strength=0.8, threshold=5, radius=3)
#
# The wrappers only add backend selection: every filter argument is passed
# through positionally to the native filter or to the --vpp-* chain parser.

global VPP_BACKEND = "nv"

function VppUseBackend(string backend) {
    backend = LCase(backend)
    Assert(backend == "cl" || backend == "nv", "VppUseBackend: argument must be cl or nv")
    global VPP_BACKEND = backend
    return 0
}

function VppIsCL() {
    return VPP_BACKEND == "cl"
}

function VppInfo() {
    if (VppIsCL()) {
        return CLVppInfo()
    }
    return NVVppInfo()
}

function VppListDevices() {
    if (VppIsCL()) {
        return CLVppListDevices()
    }
    return NVVppListDevices()
}

function VppResize(clip c, int width, int height, bool "cubic", float "b", float "c", int "device") {
    if (VppIsCL()) {
        return CLVppResize(c, width, height, cubic, b, c, device)
    }
    return NVVppResize(c, width, height, cubic, b, c, device)
}

function VppDeband(clip c, int "range", int "thre", int "dither", int "seed", int "device") {
    if (VppIsCL()) {
        return CLVppDeband(c, range, thre, dither, seed, device)
    }
    return NVVppDeband(c, range, thre, dither, seed, device)
}

function VppSmooth(clip c, int "strength", int "device") {
    if (VppIsCL()) {
        return CLVppSmooth(c, strength, device)
    }
    return NVVppSmooth(c, strength, device)
}

function VppTweak(clip c, float "bright", float "cont", float "gamma", float "sat", int "device") {
    if (VppIsCL()) {
        return CLVppTweak(c, bright, cont, gamma, sat, device)
    }
    return NVVppTweak(c, bright, cont, gamma, sat, device)
}

function VppUnsharp(clip c, float "strength", int "threshold", int "radius", int "device") {
    if (VppIsCL()) {
        return CLVppUnsharp(c, strength, threshold, radius, device)
    }
    return NVVppUnsharp(c, strength, threshold, radius, device)
}

function VppEdgelevel(clip c, float "strength", int "threshold", int "device") {
    if (VppIsCL()) {
        return CLVppEdgelevel(c, strength, threshold, device)
    }
    return NVVppEdgelevel(c, strength, threshold, device)
}

function VppHqdn3d(clip c, float "spatial", float "temporal", int "device") {
    if (VppIsCL()) {
        return CLVppHqdn3d(c, spatial, temporal, device)
    }
    return NVVppHqdn3d(c, spatial, temporal, device)
}

function VppCurves(clip c, string "preset", float "all", int "device") {
    if (VppIsCL()) {
        return CLVppCurves(c, preset, all, device)
    }
    return NVVppCurves(c, preset, all, device)
}

function VppSbmorph(clip c, int "radius", float "thresh", int "device") {
    if (VppIsCL()) {
        return CLVppSbmorph(c, radius, thresh, device)
    }
    return NVVppSbmorph(c, radius, thresh, device)
}

function VppDelogo(clip c, int "x", int "y", int "w", int "h", int "device") {
    if (VppIsCL()) {
        return CLVppDelogo(c, x, y, w, h, device)
    }
    return NVVppDelogo(c, x, y, w, h, device)
}

function VppColorspace(clip c, string "matrix", string "range", string "srcmatrix", string "srcrange", int "device") {
    if (VppIsCL()) {
        return CLVppColorspace(c, matrix, range, srcmatrix, srcrange, device)
    }
    return NVVppColorspace(c, matrix, range, srcmatrix, srcrange, device)
}

function VppKnn(clip c, int "radius", float "strength", float "lerp", float "thre", int "dither", int "device") {
    if (VppIsCL()) {
        return CLVppKnn(c, radius, strength, lerp, thre, dither, device)
    }
    return NVVppKnn(c, radius, strength, lerp, thre, dither, device)
}

function VppNlmeans(clip c, int "radius", float "strength", float "lerp", float "thre", int "dither", int "device") {
    if (VppIsCL()) {
        return CLVppNlmeans(c, radius, strength, lerp, thre, dither, device)
    }
    return NVVppNlmeans(c, radius, strength, lerp, thre, dither, device)
}
function VppRotate(clip c, int "angle", int "device") {
    if (VppIsCL()) {
        return CLVppRotate(c, angle, device)
    }
    return NVVppRotate(c, angle, device)
}

function VppLevel(clip c, float "level", float "black", float "white", float "gamma", int "device") {
    if (VppIsCL()) {
        return CLVppLevel(c, level, black, white, gamma, device)
    }
    return NVVppLevel(c, level, black, white, gamma, device)
}

function VppContrast(clip c, float "contrast", int "adaptive", int "device") {
    if (VppIsCL()) {
        return CLVppContrast(c, contrast, adaptive, device)
    }
    return NVVppContrast(c, contrast, adaptive, device)
}

function VppShadow(clip c, int "depth", int "threshold", int "device") {
    if (VppIsCL()) {
        return CLVppShadow(c, depth, threshold, device)
    }
    return NVVppShadow(c, depth, threshold, device)
}

function VppChain(clip c, string chain, int "device") {
    if (VppIsCL()) {
        return CLVppChain(c, chain, device)
    }
    return NVVppChain(c, chain, device)
}
