# --vpp-colorspace: full range 4:4:4 and a 4:2:0 matrix change.
LoadPlugin("@CL@")
LoadPlugin("@NV@")

src = ColorBars(640, 360, "YUV444P8").Trim(0, 3)
c1 = Interleave(src.CLVppColorspace("bt709", "full", "bt709", "limited"), src.CLVppColorspace("bt601", "limited", "bt709"))
c2 = Interleave(src.NVVppColorspace("bt709", "full", "bt709", "limited"), src.NVVppColorspace("bt601", "limited", "bt709"))
Compare(c1, c2, logfile="@LOG@")
# Identity has to come back bit exact, otherwise the matrix scaling is off.
id1 = src.CLVppColorspace("bt709", "limited", "bt709", "limited")
id2 = src.NVVppColorspace("bt709", "limited", "bt709", "limited")
Compare(id1, id2, logfile="@LOG@")
Compare(src, id1, logfile="@LOG@")
