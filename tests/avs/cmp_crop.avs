# Cropped source: the frame rows no longer start on an aligned column.
LoadPlugin("@CL@")
LoadPlugin("@NV@")

src = ColorBars(1280, 720, "YV12").Crop(2, 2, -2, -2).Trim(0, 3)
c1 = src.CLVppUnsharp(0.8, 5, 3)
c2 = src.NVVppUnsharp(0.8, 5, 3)
Compare(c1, c2, logfile="@LOG@")
