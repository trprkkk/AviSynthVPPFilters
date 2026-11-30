# Bilinear upscale of a 4:2:0 frame.
LoadPlugin("@CL@")
LoadPlugin("@NV@")

src = ColorBars(720, 480, "YV12").Trim(0, 3)
c1 = src.CLVppResize(1280, 720, true, 0.0, 0.75)
c2 = src.NVVppResize(1280, 720, true, 0.0, 0.75)
Compare(c1, c2, logfile="@LOG@")
