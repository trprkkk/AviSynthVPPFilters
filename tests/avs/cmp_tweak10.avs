# Saturation change on 10-bit: exercises the chroma planes.
LoadPlugin("@CL@")
LoadPlugin("@NV@")

src = ColorBars(642, 362, "YUV420P10").Trim(0, 3)
c1 = src.CLVppTweak(0.0, 1.0, 1.0, 0.5)
c2 = src.NVVppTweak(0.0, 1.0, 1.0, 0.5)
Compare(c1, c2, logfile="@LOG@")
