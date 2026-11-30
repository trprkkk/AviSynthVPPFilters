# --vpp-level is a luma only filter: the chroma planes must pass through
# untouched.  Assertions only, so there is no Compare() log for this case.
# (Do not compare a ScriptClip-wrapped clip: AviSynth itself perturbs such a
# clip slightly, which would show up as a false deviation.)
LoadPlugin("@CL@")
LoadPlugin("@NV@")

global SRC = ColorBars(640, 360, "YV12").Trim(0, 3)

function CheckChroma(clip c) {
    u  = AverageLuma(UToY(c))
    v  = AverageLuma(VToY(c))
    ur = AverageLuma(UToY(SRC))
    vr = AverageLuma(VToY(SRC))
    Assert(Abs(u - ur) < 0.5, "U plane changed: " + String(u) + " vs " + String(ur))
    Assert(Abs(v - vr) < 0.5, "V plane changed: " + String(v) + " vs " + String(vr))
    return c
}

cl = SRC.CLVppLevel(0.0, 0.05, 0.85, 1.3)
nv = SRC.NVVppLevel(0.0, 0.05, 0.85, 1.3)
Interleave(cl, nv).ScriptClip("CheckChroma(last)")
