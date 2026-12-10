#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace nimbus::demo {
struct Options {
    std::uint64_t seed = 20261209;
    std::string flavor = "standard-1";
    std::string faultHost;
};
struct Evidence {
    std::string category;
    std::string label;
    std::string detail;
    bool passed = false;
};
struct SceneReport {
    int scene = 0;
    std::string title;
    bool passed = false;
    std::vector<Evidence> evidence;
    std::vector<std::string> limitations;
};
struct Report {
    std::uint64_t seed = 0;
    bool passed = false;
    std::vector<SceneReport> scenes;
};
using Callback = std::function<void(const Evidence&)>;
// Synchronous: call from a worker, with an existing QCoreApplication (or
// QApplication). Each invocation owns and destroys its private fixture.
[[nodiscard]] SceneReport runScene(int scene, const Options& options = {}, Callback callback = {});
[[nodiscard]] Report runAll(const Options& options = {}, Callback callback = {});
} // namespace nimbus::demo
