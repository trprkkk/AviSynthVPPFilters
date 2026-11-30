# --vpp-nlmeans denoise, 16 bit 4:4:4 with an odd size.
LoadPlugin("@CL@")
LoadPlugin("@NV@")

src = ColorBars(641, 361, "YUV444P16").Trim(0, 3)
c1 = src.CLVppNlmeans(2, 0.08, 1.0, 6.0, 0)
c2 = src.NVVppNlmeans(2, 0.08, 1.0, 6.0, 0)
Compare(c1, c2, logfile="@LOG@")
