# --vpp-curves tone curves, incl. the identity blend.
LoadPlugin("@CL@")
LoadPlugin("@NV@")

src = ColorBars(640, 360, "YUV420P8").Trim(0, 3)
c1 = Interleave(src.CLVppCurves("contrast"), src.CLVppCurves("negative", 0.35))
c2 = Interleave(src.NVVppCurves("contrast"), src.NVVppCurves("negative", 0.35))
Compare(c1, c2, logfile="@LOG@")
