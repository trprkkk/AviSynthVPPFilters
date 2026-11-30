# --vpp-knn denoise, incl. the offset dither, 10 bit.
LoadPlugin("@CL@")
LoadPlugin("@NV@")

src = ColorBars(642, 362, "YUV420P10").Trim(0, 3)
c1 = Interleave(src.CLVppKnn(2, 0.25, 1.0, 8.0, 0), src.CLVppKnn(1, 0.60, 0.75, 0.0, 1))
c2 = Interleave(src.NVVppKnn(2, 0.25, 1.0, 8.0, 0), src.NVVppKnn(1, 0.60, 0.75, 0.0, 1))
Compare(c1, c2, logfile="@LOG@")
