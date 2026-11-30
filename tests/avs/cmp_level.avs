# --vpp-level, 8 bit, with a compressed input range and gamma.
LoadPlugin("@CL@")
LoadPlugin("@NV@")

src = ColorBars(640, 360, "YV12").Trim(0, 5)
c1 = src.CLVppLevel(0.0, 0.05, 0.85, 1.3)
c2 = src.NVVppLevel(0.0, 0.05, 0.85, 1.3)
Compare(c1, c2, logfile="@LOG@")
