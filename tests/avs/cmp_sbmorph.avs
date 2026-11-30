# --vpp-sbmorph flat area smoothing and --vpp-delogo rectangle fill.
LoadPlugin("@CL@")
LoadPlugin("@NV@")

src = ColorBars(642, 362, "YUV420P10").Trim(0, 3)
c1 = Interleave(src.CLVppSbmorph(2, 20.0), src.CLVppDelogo(100, 60, 160, 120))
c2 = Interleave(src.NVVppSbmorph(2, 20.0), src.NVVppDelogo(100, 60, 160, 120))
Compare(c1, c2, logfile="@LOG@")
