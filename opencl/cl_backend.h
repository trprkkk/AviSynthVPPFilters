// AviSynthVPPFilters - OpenCL backend entry points.
#pragma once

#include <memory>
#include <string>

#include "vpp_backend.h"

namespace vpp {

// deviceIndex selects among all GPU devices found on all platforms; when no
// GPU is present CPU devices are enumerated instead.
std::unique_ptr<Backend> createOpenCLBackend(int deviceIndex, std::string& err);

// Human readable list of all OpenCL devices, one per line.
std::string listOpenCLDevices();

} // namespace vpp
