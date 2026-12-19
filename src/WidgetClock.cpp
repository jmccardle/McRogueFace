// #730: see WidgetClock.h.
#include "WidgetClock.h"
#include <algorithm>

namespace mcrf {

namespace {
std::vector<ClockClient*>& registry()
{
    static std::vector<ClockClient*> clients;
    return clients;
}
int clock_now = 0;
}  // namespace

ClockClient::~ClockClient()
{
    stopTicking();
}

void ClockClient::startTicking()
{
    if (ticking_) return;
    ticking_ = true;
    registry().push_back(this);
}

void ClockClient::stopTicking()
{
    if (!ticking_) return;
    ticking_ = false;
    auto& reg = registry();
    reg.erase(std::remove(reg.begin(), reg.end(), this), reg.end());
}

void WidgetClock::tickAll(int now_ms)
{
    clock_now = now_ms;
    auto& reg = registry();
    if (reg.empty()) return;
    // A tick may start or stop clients (itself included, or destroy one), so walk a snapshot
    // and tick only those still registered.
    const std::vector<ClockClient*> snapshot = reg;
    for (ClockClient* c : snapshot) {
        if (std::find(reg.begin(), reg.end(), c) == reg.end()) continue;
        c->tick(now_ms);
    }
}

int WidgetClock::now()
{
    return clock_now;
}

std::size_t WidgetClock::count()
{
    return registry().size();
}

}  // namespace mcrf
