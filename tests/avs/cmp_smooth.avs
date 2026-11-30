# Large frame, smoothing only.
LoadPlugin("@CL@")
LoadPlugin("@NV@")

src = ColorBars(1280, 720, "YV12").Trim(0, 3)
c1 = src.CLVppSmooth(40)
c2 = src.NVVppSmooth(40)
Compare(c1, c2, logfile="@LOG@")
