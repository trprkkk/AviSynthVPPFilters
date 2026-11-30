# 8 bit Y (planes = 1): luma only filters have to accept single plane input.
LoadPlugin("@CL@")
LoadPlugin("@NV@")

src = ColorBars(322, 242, "YV12").ConvertToY8().Trim(0, 5)
chain = "--vpp-hqdn3d spatial=4 temporal=6 --vpp-curves preset=contrast" + \
        " --vpp-knn radius=2 strength=0.2 --vpp-unsharp strength=0.6" + \
        " --vpp-sbmorph radius=2 thresh=14 --vpp-delogo x=20 y=16 w=80 h=40"
c1 = src.CLVppChain(chain)
c2 = src.NVVppChain(chain)
Compare(c1, c2, logfile="@LOG@")
