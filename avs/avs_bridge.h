// AviSynthVPPFilters - AviSynth+ <-> VPP frame bridge.
#pragma once

#include <string>

#include "avisynth.h"
#include "vpp_types.h"

namespace vpp {
namespace avs {

// Maps a VideoInfo to a VPP format. Only planar YUV (Y / YUV420 / YUV422 /
// YUV444, 8..16 bit) is supported.
bool formatFromVideoInfo(const VideoInfo& vi, Format& fmt, std::string& err);

// Zero copy views of an AviSynth frame laid out according to fmt. The read view
// is only ever read; the write view is used for the filter destination frame.
bool wrapFrameRead(const PVideoFrame& src, const Format& fmt, Frame& out);
bool wrapFrameWrite(PVideoFrame& dst, const Format& fmt, Frame& out);

} // namespace avs
} // namespace vpp
