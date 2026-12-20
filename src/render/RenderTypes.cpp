#include "render/RenderTypes.h"

#include <deque>
#include <mutex>
#include <stdexcept>
#include <unordered_map>

namespace mcrf::render {

namespace {
// Uniforms are named from Python, possibly on a thread holding mcrfpy.lock(): the table is
// guarded. Id 0 is never assigned, so a zero-initialised Uniform names nothing.
struct UniformTable {
    std::mutex mutex;
    std::unordered_map<std::string, std::uint32_t> ids;
    std::deque<std::string> names{std::string()};   // a deque: references stay valid as it grows
};
UniformTable& table() {
    static UniformTable t;
    return t;
}
} // namespace

std::uint32_t internUniform(std::string_view name) {
    auto& t = table();
    std::lock_guard<std::mutex> lock(t.mutex);
    const std::string key(name);
    auto it = t.ids.find(key);
    if (it != t.ids.end()) return it->second;
    const auto id = static_cast<std::uint32_t>(t.names.size());
    t.names.push_back(key);
    t.ids.emplace(key, id);
    return id;
}

const std::string& uniformName(std::uint32_t id) {
    auto& t = table();
    std::lock_guard<std::mutex> lock(t.mutex);
    if (id == 0 || id >= t.names.size())
        throw std::out_of_range("render::uniformName: no uniform has id " + std::to_string(id));
    return t.names[id];   // never moved: names only grow, and std::string storage is stable...
}

} // namespace mcrf::render
