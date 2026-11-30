# 16-bit 4:4:4 with odd dimensions.
LoadPlugin("@CL@")
LoadPlugin("@NV@")

src = ColorBars(641, 361, "YUV444P16").Trim(0, 3)
c1 = src.CLVppEdgelevel(0.5, 30)
c2 = src.NVVppEdgelevel(0.5, 30)
Compare(c1, c2, logfile="@LOG@")
