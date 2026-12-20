#include "Audio.h"
#include "Python.h"
#include <algorithm>
#include <unordered_set>
#include <vector>

namespace mcrf::audio {

namespace {

struct Registry {
    bool enabled = true;
    bool shut_down = false;
    std::unordered_set<Source*> live;
    std::vector<std::shared_ptr<Source>> retained;
};

// Never destroyed: a static destructor would run after Py_Finalize, and releasing a
// retained Sound frees its SoundBuffer, which touches the (finalized) wrapper cache.
Registry& reg()
{
    static Registry* r = new Registry();
    return *r;
}

} // namespace

Source::Source()
{
    reg().live.insert(this);
}

Source::~Source()
{
    reg().live.erase(this);
}

void configure(bool enabled)
{
    reg().enabled = enabled;
}

bool enabled()
{
    const Registry& r = reg();
    return r.enabled && !r.shut_down;
}

void retain(std::shared_ptr<Source> src)
{
    if (!src) return;
    auto& v = reg().retained;
    if (std::find(v.begin(), v.end(), src) == v.end()) v.push_back(std::move(src));
}

void sweep()
{
    auto& v = reg().retained;
    if (v.empty()) return;
    // Move the stopped ones out first: destroying a Source erases it from `live`,
    // and must not happen while `retained` is mid-erase.
    std::vector<std::shared_ptr<Source>> done;
    auto keep = std::partition(v.begin(), v.end(),
                               [](const std::shared_ptr<Source>& s) { return s->active(); });
    std::move(keep, v.end(), std::back_inserter(done));
    v.erase(keep, v.end());
}

Backend& backend()
{
    return enabled() ? platform_backend() : null_backend();
}

std::size_t live_count() { return reg().live.size(); }
std::size_t retained_count() { return reg().retained.size(); }

void shutdown()
{
    Registry& r = reg();
    if (r.shut_down) return;
    r.shut_down = true;
    for (Source* s : r.live) s->releaseDevice();
    // Moved out first: destroying a Source erases it from `live` (see sweep()).
    std::vector<std::shared_ptr<Source>> done;
    done.swap(r.retained);
}

} // namespace mcrf::audio
