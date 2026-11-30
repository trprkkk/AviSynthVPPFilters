# --vpp-hqdn3d temporal denoise (needs consecutive source frames).
LoadPlugin("@CL@")
LoadPlugin("@NV@")

src = ColorBars(640, 360, "YUV420P8").Trim(0, 5)
c1 = Interleave(src.CLVppHqdn3d(4.0, 6.0), src.CLVppHqdn3d(6.0, 10.0))
c2 = Interleave(src.NVVppHqdn3d(4.0, 6.0), src.NVVppHqdn3d(6.0, 10.0))
Compare(c1, c2, logfile="@LOG@")
