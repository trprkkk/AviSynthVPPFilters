// AviSynthVPPFilters - CUDA backend entry points.
#pragma once

#include <memory>
#include <string>

#include "vpp_backend.h"

namespace vpp {

std::unique_ptr<Backend> createCUDABackend(int deviceIndex, std::string& err);

// Human readable list of all CUDA devices, one per line.
std::string listCUDADevices();

} // namespace vpp
