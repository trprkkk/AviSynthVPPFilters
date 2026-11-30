// AviSynthVPPFilters - CPU reference implementations.
//
// These mirror the CUDA and OpenCL kernels one to one (same maths, same
// evaluation order) and serve two purposes:
//   * they are the ground truth used by tools/selftest
//   * they double as the fallback when no GPU is available
#pragma once

#include "vpp_params.h"
#include "vpp_types.h"

namespace vpp {
namespace cpu {

Status resize(const Frame& in, Frame& out, const ResizeParam& prm);
Status deband(const Frame& in, Frame& out, const DebandParam& prm);
Status smooth(const Frame& in, Frame& out, const SmoothParam& prm);
Status tweak(const Frame& in, Frame& out, const TweakParam& prm);
Status unsharp(const Frame& in, Frame& out, const UnsharpParam& prm);
Status edgelevel(const Frame& in, Frame& out, const EdgelevelParam& prm);
Status level(const Frame& in, Frame& out, const LevelParam& prm);
Status contrast(const Frame& in, Frame& out, const ContrastParam& prm);
Status shadow(const Frame& in, Frame& out, const ShadowParam& prm);
Status rotate(const Frame& in, Frame& out, const RotateParam& prm);
Status colorspace(const Frame& in, Frame& out, const ColorSpaceParam& prm);
Status hqdn3d(const Frame& in, Frame& out, Frame& prev, bool useTemporal,
              const Hqdn3dParam& prm);
Status curves(const Frame& in, Frame& out, const CurvesParam& prm);
Status sbmorph(const Frame& in, Frame& out, const SbmorphParam& prm);
Status delogo(const Frame& in, Frame& out, const DelogoParam& prm);
Status knn(const Frame& in, Frame& out, const KnnParam& prm);
Status nlmeans(const Frame& in, Frame& out, const NlmeansParam& prm);

} // namespace cpu
} // namespace vpp
