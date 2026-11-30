# 4:2:2 (odd chroma size): chroma aware filters have to handle it as well.
LoadPlugin("@CL@")
LoadPlugin("@NV@")

src = ColorBars(322, 242, "YV12").ConvertToYV16().Trim(0, 5)
chain = "--vpp-colorspace range=full --vpp-deband range=16 thre=10" + \
        " --vpp-hqdn3d spatial=3 temporal=8 --vpp-delogo x=10 y=10 w=50 h=30"
c1 = src.CLVppChain(chain)
c2 = src.NVVppChain(chain)
Compare(c1, c2, logfile="@LOG@")
