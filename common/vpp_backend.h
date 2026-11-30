// AviSynthVPPFilters - backend abstraction.
//
// A Backend owns one GPU context and can create filters.  Frames that travel
// between filters stay resident on the device (DevFrame); the host <-> device
// round trip happens only at the edges of a Chain, so a chain such as
//     --vpp-deband range=20 --vpp-unsharp strength=0.8
// performs exactly one upload and one download.
#pragma once

#include <memory>
#include <string>
#include <vector>

#include "vpp_params.h"
#include "vpp_types.h"

namespace vpp {

struct DevFrame {
    virtual ~DevFrame() = default;
    void* plane[3] = { nullptr, nullptr, nullptr };
    int pitch[3] = { 0, 0, 0 };   // bytes per row
    int planes = 0;
    Format fmt;
    int index = 0;   // frame number, copied from the host Frame
};

class IFilter {
public:
    virtual ~IFilter() = default;
    virtual const char* name() const = 0;
    virtual Status init(const Format& in, const Format& out) = 0;
    virtual Status run(DevFrame& in, DevFrame& out) = 0;
};

class Backend {
public:
    virtual ~Backend() = default;
    // "CUDA" or "OpenCL"
    virtual const char* api() const = 0;
    virtual std::string deviceDescription() const = 0;
    // Creates the filter described by spec; out receives the output format.
    virtual std::unique_ptr<IFilter> create(const FilterSpec& spec, const Format& in,
                                            Format& out, std::string& err) = 0;
    virtual std::unique_ptr<DevFrame> allocDev(const Format& fmt, std::string& err) = 0;
    virtual Status upload(const Frame& host, DevFrame& dev) = 0;
    virtual Status download(const DevFrame& dev, Frame& host) = 0;
    virtual Status finish() = 0;
};

// A list of filters executed back to back on the device.
class Chain {
public:
    Status build(Backend& backend, const std::vector<FilterSpec>& specs,
                 const Format& in, std::string& err);
    Status process(const Frame& in, Frame& out);

    const Format& inFormat() const { return inFmt_; }
    const Format& outFormat() const { return outFmt_; }
    bool empty() const { return filters_.empty(); }
    std::string description() const;

private:
    Backend* backend_ = nullptr;
    std::vector<std::unique_ptr<IFilter>> filters_;
    std::vector<Format> stageFormat_;
    std::vector<std::unique_ptr<DevFrame>> stage_;
    Format inFmt_;
    Format outFmt_;
};

} // namespace vpp
