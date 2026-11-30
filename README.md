# AviSynthVPPFilters

[![build](https://github.com/trprkkk/AviSynthVPPFilters/actions/workflows/build.yml/badge.svg)](https://github.com/trprkkk/AviSynthVPPFilters/actions/workflows/build.yml)

**English** | [日本語](README.ja.md)

The VPP (video preprocessing) filters of [rigaya](https://github.com/rigaya)'s
NVEnc / QSVEnc, repackaged as a standalone AviSynth+ plugin so they can be used in
workflows that never touch a hardware encoder. Two plugins are built from the same
sources:

* `AvsNVVpp.dll` - CUDA backend
* `AvsCLVpp.dll` - OpenCL backend (runs on NVIDIA, AMD and Intel GPUs)

```avisynth
LoadPlugin("AvsNVVpp.dll")          # or AvsCLVpp.dll
Import("AviSynthVPPFilters.avsi")

VppUseBackend("nv")                # "nv" = CUDA, "cl" = OpenCL

VppDeband(range=20)
VppUnsharp(strength=0.8)
VppResize(1280, 720)

# or pass the same option string you would give NVEncC / QSVEncC
VppChain("--vpp-deband range=20 thre=15 --vpp-unsharp strength=0.8")
```

## Features

* **One chain = one upload + one download.** Frames are handed from filter to
  filter while staying on the device (`DevFrame`).
* **The same math on CPU, CUDA and OpenCL.** The shared header `common/vpp_math.h`
  is included by the CPU reference implementation, by nvcc and by OpenCL C, so all
  three paths agree numerically (verified by the self test).
* **Option names and ranges follow NVEncC / QSVEncC.** `--vpp-xxx` strings can be
  passed through unchanged, which keeps migration from an existing command line
  easy.

## Build

Requirements:

| Item | Notes |
| --- | --- |
| OS / compiler | Windows x64, Visual Studio 2022 or newer (tested with MSVC 19.44 and 19.51) |
| CMake | 3.20 or newer |
| CUDA | CUDA Toolkit, only for the CUDA plugin |
| OpenCL | Headers are bundled in `include/CL/*`. `OpenCL.dll` is loaded at runtime |
| AviSynth+ | 3.7 series (interface v11 table; tested with 3.7.6). Headers bundled in `include/avisynth` |

### OpenCL plugin (CMake + Visual Studio generator)

```bat
scripts\build.bat
```

This produces `build\Release\AvsCLVpp.dll` and `build\Release\vpp_selftest.exe`.
The default CMake generator is used, so the newest installed Visual Studio is picked
automatically; set `VPP_GENERATOR` (for example
`set VPP_GENERATOR=Visual Studio 17 2022`) to force a specific one.

The CMake option `ENABLE_CUDA` defaults to `OFF`. `scripts\build.bat -DENABLE_CUDA=ON`
also builds the CUDA plugin through CMake, but that requires **CUDA build integration
inside Visual Studio** (otherwise CMake stops with `No CUDA toolset found`).

### CUDA plugin (calling nvcc directly)

A fallback for machines without the Visual Studio CUDA integration.

```bat
scripts\build-direct.bat
```

This produces `build-direct\AvsNVVpp.dll` and `build-direct\vpp_selftest_cuda.exe`.
The paths to `vcvars64.bat` and the CUDA Toolkit at the top of the script can be
overridden with the `VCVARS`, `VSINSTALLER`, `CUDA` and `VPP_CUDA_ARCH` environment
variables (defaults: Visual Studio 2022 Community, CUDA `v13.3`, `sm_75`).

Note: nvcc from CUDA 11.8 rejects the STL of MSVC 19.44
(`STL1002: expected CUDA 12.4 or newer`). Use CUDA 12.4 or newer in that case.

### Self test

```bat
build\Release\vpp_selftest.exe
build-direct\vpp_selftest_cuda.exe
```

The self test runs every filter on synthetic 8-bit 4:2:0, 10-bit 4:2:0 and 16-bit
4:4:4 frames through the CPU reference implementation and through CUDA / OpenCL,
and prints the maximum absolute error. The tolerance is 2 LSB for 8-bit and 3 LSB
above that. The process exits with code 2 when no GPU is available.

Tested on: RTX 2060 SUPER (sm_75) / CUDA 13.3 / MSVC 19.44 and 19.51 / NVIDIA OpenCL.
102 cases (17 filters x 3 formats, plus variants for the unsharp radius/threshold,
contrast adaptive, shadow threshold 0, rotate 90/180/270 and
knn/nlmeans/curves/sbmorph/delogo/hqdn3d) pass on both backends with a maximum error
of 2 LSB.

Comparing against a reference implementation alone cannot catch an error that the
reference shares, so the self test also checks values that are known without any
reference:

* identity settings (`--vpp-tweak`, `--vpp-level`, `--vpp-rotate 90` + `270`,
  `--vpp-colorspace` with the same matrix/range) return the input unchanged
* a flat frame is left untouched by the denoisers (`knn`, `nlmeans`, `hqdn3d`,
  `sbmorph`, `deband`, `smooth`, `unsharp`, `delogo`), and a tone curve moves a flat
  frame to another flat level
* `--vpp-colorspace` hits the known values (limited 16 -> full 0, 235 -> 255,
  full 0 -> limited 16, 255 -> 235, neutral chroma stays at 128)
* the temporal part of `--vpp-hqdn3d` actually changes the second frame, and asking
  for the same frame twice returns the same result

### Validation inside AviSynth

```bat
scripts\test-avisynth.bat
```

`tools/avshost` starts a real AviSynth+ process and renders every case in
`tests/avs/*.avs`. Each case builds the same chain with the CUDA and the OpenCL
plugin and feeds both into AviSynth's `Compare()`; the maximum deviation in the log
must be zero.

* 25 cases: 8-bit 4:2:0, 10-bit 4:2:0, 16-bit 4:4:4, 8-bit Y8, 4:2:2 with odd
  dimensions, odd frame sizes (641x361), non-aligned frames after `Crop`, a
  `--vpp-*` string chain, the `.avsi` wrappers and an identity
  `--vpp-colorspace` conversion
* `chroma_neutral` asserts at runtime that saturation 0 yields 128 in both U and V
  (so the V plane is really processed)
* `level_chroma` asserts at runtime that luma-only filters do not change U/V
* wrapping a clip in `ScriptClip` and passing it to `Compare()` produces roughly
  1 LSB of difference on AviSynth's side, so numeric comparisons and runtime
  assertions live in separate cases

Tested with AviSynth+ 3.7.6 (interface v11): 25/25 pass, and both backends agree to
the last bit in every case.

## Filters

Version 1 implements the following 17 filters.

| Function | Option string | Main arguments |
| --- | --- | --- |
| `VppResize` | `--vpp-resize` | `width`, `height`, `cubic` (bool), `b`, `c` |
| `VppDeband` | `--vpp-deband` | `range` (1-63), `thre`, `dither`, `seed` |
| `VppSmooth` | `--vpp-smooth` | `strength` (0-100) |
| `VppTweak` | `--vpp-tweak` | `bright`, `cont`, `gamma`, `sat` |
| `VppUnsharp` | `--vpp-unsharp` | `strength`, `threshold`, `radius` (1-4) |
| `VppEdgelevel` | `--vpp-edgelevel` | `strength`, `threshold` |
| `VppLevel` | `--vpp-level` | `level`, `black`, `white`, `gamma` |
| `VppContrast` | `--vpp-contrast` | `contrast`, `adaptive` |
| `VppShadow` | `--vpp-shadow` | `depth`, `threshold` |
| `VppRotate` | `--vpp-rotate` | `angle` (0/90/180/270, clockwise) |
| `VppKnn` | `--vpp-knn` | `radius` (1-4), `strength`, `lerp`, `thre`, `dither` |
| `VppNlmeans` | `--vpp-nlmeans` | `radius` (1-4), `strength`, `lerp`, `thre`, `dither` |
| `VppColorspace` | `--vpp-colorspace` | `matrix` (bt601/bt709/bt2020), `range` (limited/full), `srcmatrix`, `srcrange` |
| `VppCurves` | `--vpp-curves` | `preset` (contrast/lighter/darker/negative/...), `all` (0-1) |
| `VppSbmorph` | `--vpp-sbmorph` | `radius` (1-3), `thresh` |
| `VppDelogo` | `--vpp-delogo` | `x`, `y`, `w`, `h` |
| `VppHqdn3d` | `--vpp-hqdn3d` | `spatial` (0-10), `temporal` (0-10) |

Every function takes a final `device` argument (default -1 = automatic).
`--vpp-resize` accepts `bilinear`, `bicubic`, `mitchell` and `sharpbicubic`.

The three tonal filters (`--vpp-level`, `--vpp-contrast`, `--vpp-shadow`) process
**luma only** and pass U/V through (scaling chroma by a level adjustment would shift
colors). `--vpp-contrast adaptive=1` is local contrast around the 3x3 neighbourhood
mean, and `--vpp-shadow` raises the remaining range by `depth`%/2 depending on how
dark the 3x3 mean is.

The two denoisers also process **luma only**.

* `--vpp-knn` averages the k neighbourhood pixels with the smallest value difference
  inside a window of radius `radius`. `strength` (0-1) selects the share of the
  neighbourhood that is used: `k = round(strength * neighbourhood size)`. Neighbours
  whose difference exceeds `thre` (0-255, 8-bit units) are dropped so smoothing never
  crosses an edge (`0` disables the limit). `lerp` blends the result, `dither` adds
  deterministic +-0.5 LSB noise
* `--vpp-nlmeans` is a simplified non-local means that weights neighbours with a
  gaussian of the value difference (`strength` = sigma). Real NL-means compares patch
  distances; this one uses the single-pixel difference (`strength` larger =
  smoother). `thre` is the difference above which the weight becomes zero

Both pick the k neighbours with a binary search over the integer range instead of a
per-pixel scratch array, which makes the three paths (CPU reference / CUDA / OpenCL)
produce exactly the same result.

The `dither` of `--vpp-deband` (default 15) is only added to pixels the filter
actually smoothed, so a uniform background stays clean.

* `--vpp-colorspace` converts between BT.601 / BT.709 / BT.2020 and limited/full
  with a 3x3 matrix plus offset. Without `srcmatrix`/`srcrange` the input is assumed
  to be BT.709 / limited, so repeating the same matrix/range is an identity
  conversion
* `--vpp-curves` blends a preset curve (contrast / lighter / darker / negative / ...)
  with the source by `all` (0-1). Luma only
* `--vpp-sbmorph` replaces only the flat areas, where the difference between the
  window maximum and minimum is below `thresh`, with the window mean; detail is kept
  while banding is flattened (luma only). `radius` is 1-3
* `--vpp-delogo` interpolates the inside of a rectangle (`x`, `y`, `w`, `h`) from the
  surrounding pixels (luma only). The rectangle has to stay inside the frame

`--vpp-hqdn3d` is a temporal denoiser. A 3x3 spatial prefilter (`spatial`) runs
first; if the difference to the previous output frame is within `temporal` (8-bit
units) the pixel moves halfway towards the previous frame. When frame numbers are not
consecutive (after a seek, for example) the temporal part is disabled automatically,
so random access stays correct. Unlike upstream hqdn3d there are no separate
luma/chroma x spatial/temporal coefficients, and chroma is passed through unchanged.
Requesting the same frame twice returns the previous result, so re-evaluating a frame
in AviSynth cannot change the output.

`--vpp-rotate` 90/270 swaps the output width and height. 4:2:0 and 4:4:4 rotate
directly; 4:2:2 fails because the chroma subsampling direction changes
(`--vpp-rotate: 90/270 needs 4:2:0 or 4:4:4 input`). The rotated dimensions have to
be a multiple of the chroma subsampling as well. In a chain string the angle can be a
bare number (`--vpp-rotate 90`) or `angle=90`.

The native functions (`CLVppUnsharp`, `NVVppUnsharp`, ...) accept **positional
arguments only**. Use the `.avsi` wrappers (`VppUnsharp`) for named arguments; the
`Vpp*` wrappers just forward the values, so the meaning is identical.

Helpers:

* `VppInfo()` - returns the active backend and device name
* `VppListDevices()` - lists the available devices

## Design

```
AviSynth frame (host)
        |  upload (once)
        v
  DevFrame -- IFilter::run --> DevFrame -- ... --> DevFrame
        |  download (once)
        v
AviSynth frame (host)
```

* `common/vpp_params.*` - parsing and range checking of `--vpp-xxx key=value`
* `common/vpp_backend.h` - the `Backend` / `IFilter` / `Chain` abstraction
* `common/vpp_chain.cpp` - allocates a `DevFrame` per stage, transfers only at the
  boundaries
* `common/vpp_cpu_ref.*` - CPU reference implementation (the expected values of the
  self test)
* `common/vpp_math.h` - the math shared by the CPU reference, nvcc and OpenCL C; one
  header keeps the three paths on the same formula and precision
* `opencl/` - dynamic loading (`LoadLibrary`/`dlopen`) plus kernels and backend
* `cuda/` - templated kernels plus backend
* `avs/` - VideoInfo/frame conversion and plugin registration; compiled twice with a
  different `VPP_FUNC_PREFIX`

Numerical conventions:

* 8-bit uses `uchar`, 10/12/16-bit use `ushort` (AviSynth+ LSB packing, no shift)
* thresholds and luminance-like options are given in 8-bit units and scaled by
  `maxv/255`
* border pixels are clamped (edge clamp, not reflect)
* planes are addressed with the AviSynth+ bit flags (`PLANAR_Y`/`PLANAR_U`/`PLANAR_V`);
  passing an index of 0/1/2 makes `1` mean Y and overwrites U without touching V
* the "flat, therefore skip" decision of unsharp uses the integer window sum. A
  floating-point `|p - blur| < threshold` test flips between backends depending on the
  lowest bit of `blur`, which shows up as a ~4 LSB difference on pixels exactly at the
  threshold

Build notes: the OpenCL kernels are embedded into `cl_source.h` at configure time
(OpenCL has no include mechanism). MSVC rejects a single string literal longer than
16380 characters with `C2026` and **silently drops the rest**, so the raw string is
split into 1500-character chunks that are concatenated. Re-run `cmake` after editing a
kernel; `--build` alone does not pick it up.

Threading: device contexts and kernels are shared by all instances, so
`SetCacheHints` reports `MT_SERIALIZED`.

## Limitations

* verified on Windows x64; Linux definitions exist but are untested
* input must be planar YUV (Y / YUV420 / YUV422 / YUV444, 8-16 bit)
* `device` is fixed for the whole process (the first choice is reused)
* `VppChain` runs one frame at a time (pipelining is future work)
* this is not a bit-exact port of the upstream kernels: the option semantics were
  reimplemented. `--vpp-hqdn3d`, `--vpp-nlmeans` and `--vpp-sbmorph` are simplified
* native functions take positional arguments only (named arguments via the `.avsi`
  wrappers)
* the temporal part of `--vpp-hqdn3d` assumes frames arrive in playback order. A clip
  that skips frames (`SelectEvery`, ...) may average non-adjacent frames (frames whose
  numbers are not consecutive disable the temporal filter)
* running the AviSynth validation suite needs a machine with AviSynth+ installed
  (the CI workflow only compiles)

## Roadmap

* nnedi3 / eedi2 style shader filters, deinterlacers such as yadif / nnedi
* ONNX (`--vpp-ocr` etc.), NVFX, libplacebo
* faithful ports of the upstream kernels (`-DENABLE_GPL=ON`)
* asynchronous CUDA / OpenCL pipelining

## License

MIT. See [LICENSE](LICENSE).

Bundled third-party headers keep their own licenses, see
[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

## Acknowledgements

* [rigaya/NVEnc](https://github.com/rigaya/NVEnc) and
  [rigaya/QSVEnc](https://github.com/rigaya/QSVEnc) for the VPP filter set and the
  option naming this project follows
* [AviSynth+](https://github.com/AviSynth/AviSynthPlus) for the plugin interface
* the [Khronos Group](https://www.khronos.org/) for the OpenCL headers
