# bright/contrast/gamma/saturation on 8-bit.
LoadPlugin("@CL@")
LoadPlugin("@NV@")

src = ColorBars(720, 480, "YV12").Trim(0, 3)
c1 = src.CLVppTweak(10, 1.1, 0.9, 0.9)
c2 = src.NVVppTweak(10, 1.1, 0.9, 0.9)
Compare(c1, c2, logfile="@LOG@")
