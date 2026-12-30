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
    v.erase(std::remove(v.begin(), v.end(), src), v.end());   // `src` keeps it alive here
    v.push_back(std::move(src));
}

void sweep()
{
    auto& v = reg().retained;
    if (v.empty()) return;
    // Move the stopped ones out first: destroying a Source erases it from `live`,
    // and must not happen while `retained` is mid-erase.
    std::vector<std::shared_ptr<Source>> done;
    auto keep = std::stable_partition(v.begin(), v.end(),
                                      [](const std::shared_ptr<Source>& s) { return s->active(); });
    std::move(keep, v.end(), std::back_inserter(done));
    v.erase(keep, v.end());
}

std::vector<std::shared_ptr<Source>> playing()
{
    std::vector<std::shared_ptr<Source>> out;
    for (const auto& s : reg().retained)
        if (s->active()) out.push_back(s);
    return out;
}

std::size_t stop_all()
{
    // Over `live`, not `retained`: a paused source is not retained. stop() only touches
    // device objects, so no Source is made or destroyed while this runs.
    std::size_t stopped = 0;
    for (Source* s : reg().live) {
        if (s->idle()) continue;
        s->stop();
        ++stopped;
    }
    sweep();
    return stopped;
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
