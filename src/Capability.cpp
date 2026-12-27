#include "Capability.h"

#include <iostream>
#include <mutex>
#include <set>
#include <string>

namespace mcrf {

namespace {
std::mutex& warnedMutex() { static std::mutex m; return m; }
std::set<std::string, std::less<>>& warned() { static std::set<std::string, std::less<>> s; return s; }
} // namespace

void warnOnce(std::string_view capability, std::string_view what)
{
    {
        std::lock_guard<std::mutex> lock(warnedMutex());
        if (!warned().emplace(capability).second) return;
    }
    std::cerr << "[McRogueFace] Warning: this build has no " << capability << ": " << what
              << std::endl;
}

void warnOnceAbout(std::string_view key, std::string_view message)
{
    {
        std::lock_guard<std::mutex> lock(warnedMutex());
        if (!warned().emplace(key).second) return;
    }
    std::cerr << "[McRogueFace] Warning: " << message << std::endl;
}

bool warnedAbout(std::string_view capability)
{
    std::lock_guard<std::mutex> lock(warnedMutex());
    return warned().find(capability) != warned().end();
}

} // namespace mcrf
