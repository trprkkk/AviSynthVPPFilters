# Global and adaptive (3x3 mean) contrast, 10 bit.
LoadPlugin("@CL@")
LoadPlugin("@NV@")

src = ColorBars(642, 362, "YUV420P10").Trim(0, 3)
c1 = src.CLVppContrast(0.6, 0)
c2 = src.NVVppContrast(0.6, 0)
a1 = src.CLVppContrast(1.8, 1)
a2 = src.NVVppContrast(1.8, 1)
Compare(Interleave(c1, a1), Interleave(c2, a2), logfile="@LOG@")
