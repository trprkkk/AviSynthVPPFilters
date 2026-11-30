# --vpp-rotate 90: the destination size is swapped, 16 bit 4:4:4.
LoadPlugin("@CL@")
LoadPlugin("@NV@")

src = ColorBars(641, 361, "YUV444P16").Trim(0, 3)
c1 = src.CLVppRotate(90)
c2 = src.NVVppRotate(90)
Compare(c1, c2, logfile="@LOG@")
