# Shadow lift, 16 bit 4:4:4.
LoadPlugin("@CL@")
LoadPlugin("@NV@")

src = ColorBars(641, 361, "YUV444P16").Trim(0, 3)
c1 = src.CLVppShadow(70, 45)
c2 = src.NVVppShadow(70, 45)
Compare(c1, c2, logfile="@LOG@")
