# Both backends must process the V plane: with saturation 0 the chroma of a
# fully saturated source has to become exactly neutral (128) in U AND V.
LoadPlugin("@CL@")
LoadPlugin("@NV@")

function CheckNeutral(clip c) {
    u = AverageLuma(UToY(c))
    v = AverageLuma(VToY(c))
    Assert(u > 127.5 && u < 128.5, "U plane is not neutral: " + String(u))
    Assert(v > 127.5 && v < 128.5, "V plane is not neutral: " + String(v))
    return c
}

src = BlankClip(width=320, height=240, pixel_type="YV12", color=$FF0000).Trim(0, 3)
cl = src.CLVppTweak(0.0, 1.0, 1.0, 0.0)
nv = src.NVVppTweak(0.0, 1.0, 1.0, 0.0)
Interleave(cl, nv).ScriptClip("CheckNeutral(last)")
