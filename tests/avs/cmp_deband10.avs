# 10-bit 4:2:0 with an odd (non block aligned) frame size.
LoadPlugin("@CL@")
LoadPlugin("@NV@")

src = ColorBars(642, 362, "YUV420P10").Trim(0, 5)
c1 = src.CLVppDeband(20, 12, 1, 7)
c2 = src.NVVppDeband(20, 12, 1, 7)
Compare(c1, c2, logfile="@LOG@")
