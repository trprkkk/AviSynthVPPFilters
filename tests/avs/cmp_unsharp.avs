# YV12: luma unsharp mask, 8-bit path.
LoadPlugin("@CL@")
LoadPlugin("@NV@")

src = ColorBars(640, 480, "YV12").Trim(0, 5)
c1 = src.CLVppUnsharp(0.8, 5, 3)
c2 = src.NVVppUnsharp(0.8, 5, 3)
Compare(c1, c2, logfile="@LOG@")
