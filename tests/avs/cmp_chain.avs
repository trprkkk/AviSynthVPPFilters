# Several filters chained through --vpp-* strings.
LoadPlugin("@CL@")
LoadPlugin("@NV@")

src = ColorBars(640, 360, "YV12").Trim(0, 3)
chain = "--vpp-deband range=20 thre=12 --vpp-unsharp strength=0.8 threshold=5" + \
        " --vpp-tweak gamma=1.1 --vpp-knn radius=2 strength=0.2 thre=6" + \
        " --vpp-colorspace range=full --vpp-curves preset=contrast all=0.7" + \
        " --vpp-sbmorph radius=2 thresh=14 --vpp-delogo x=100 y=60 w=160 h=120" + \
        " --vpp-hqdn3d spatial=4 temporal=6"
c1 = src.CLVppChain(chain)
c2 = src.NVVppChain(chain)
Compare(c1, c2, logfile="@LOG@")
