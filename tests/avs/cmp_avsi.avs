# Backend independent wrappers from AviSynthVPPFilters.avsi, with named arguments.
# The asserts make sure VppUseBackend() really switches the plugin that runs,
# and every wrapper is exercised in one long chain.
LoadPlugin("@CL@")
LoadPlugin("@NV@")
Import("@AVSI@")

function ApplyChain(clip c) {
    c = c.VppDeband(range=20)
    c = c.VppUnsharp(strength=0.8, threshold=5, radius=3)
    c = c.VppKnn(radius=2, strength=0.25, thre=8)
    c = c.VppNlmeans(radius=2, strength=0.08)
    c = c.VppColorspace(matrix="bt709", range="full", srcmatrix="bt709", srcrange="limited")
    c = c.VppCurves(preset="contrast", all=0.8)
    c = c.VppSbmorph(radius=2, thresh=12.0)
    c = c.VppDelogo(x=40, y=30, w=100, h=60)
    c = c.VppHqdn3d(spatial=4.0, temporal=6.0)
    return c
}

src = ColorBars(320, 240, "YV12").Trim(0, 3)

VppUseBackend("cl")
info = VppInfo()
expect = "AviSynthVPPFilters OpenCL"
Assert(LeftStr(info, StrLen(expect)) == expect, "cl backend not selected: " + info)
c1 = ApplyChain(src)

VppUseBackend("nv")
info = VppInfo()
expect = "AviSynthVPPFilters CUDA"
Assert(LeftStr(info, StrLen(expect)) == expect, "nv backend not selected: " + info)
c2 = ApplyChain(src)

Compare(c1, c2, logfile="@LOG@")
