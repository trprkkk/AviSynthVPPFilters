#include "vpp_backend.h"

namespace vpp {

Status Chain::build(Backend& backend, const std::vector<FilterSpec>& specs,
                    const Format& in, std::string& err) {
    backend_ = &backend;
    filters_.clear();
    stage_.clear();
    stageFormat_.clear();
    inFmt_ = in;

    Format cur = in;
    for (const auto& spec : specs) {
        Format next;
        std::unique_ptr<IFilter> filter = backend.create(spec, cur, next, err);
        if (!filter) {
            if (err.empty()) err = "unknown filter '" + spec.name + "'";
            return Status::InvalidParam;
        }
        const Status st = filter->init(cur, next);
        if (st != Status::Ok) {
            if (err.empty()) {
                err = std::string("failed to initialise --vpp-") + spec.name
                    + ": " + statusName(st);
            }
            return st;
        }
        filters_.push_back(std::move(filter));
        stageFormat_.push_back(next);
        cur = next;
    }
    outFmt_ = cur;

    // One device frame per stage boundary.
    stageFormat_.insert(stageFormat_.begin(), in);
    for (const auto& fmt : stageFormat_) {
        std::unique_ptr<DevFrame> d = backend.allocDev(fmt, err);
        if (!d) {
            if (err.empty()) err = "failed to allocate device frame";
            return Status::OutOfMemory;
        }
        stage_.push_back(std::move(d));
    }
    return Status::Ok;
}

Status Chain::process(const Frame& in, Frame& out) {
    if (!backend_ || filters_.empty()) return Status::InvalidParam;

    Status st = backend_->upload(in, *stage_[0]);
    if (st != Status::Ok) return st;
    for (auto& s : stage_) s->index = in.index;

    DevFrame* cur = stage_[0].get();
    for (size_t i = 0; i < filters_.size(); ++i) {
        DevFrame* next = stage_[i + 1].get();
        st = filters_[i]->run(*cur, *next);
        if (st != Status::Ok) return st;
        cur = next;
    }
    return backend_->download(*cur, out);
}

std::string Chain::description() const {
    std::string s;
    for (const auto& f : filters_) {
        if (!s.empty()) s += " -> ";
        s += f->name();
    }
    return s;
}

} // namespace vpp
