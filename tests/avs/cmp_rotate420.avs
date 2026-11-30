# --vpp-rotate 270 on 4:2:0 (8 bit) and 180 on 4:2:0 (10 bit).
LoadPlugin("@CL@")
LoadPlugin("@NV@")

src8 = ColorBars(640, 360, "YV12").Trim(0, 3)
src10 = ColorBars(642, 362, "YUV420P10").Trim(0, 3)
a1 = src8.CLVppRotate(270)
a2 = src8.NVVppRotate(270)
b1 = src10.CLVppRotate(180)
b2 = src10.NVVppRotate(180)
Compare(a1, a2, logfile="@LOG@")
