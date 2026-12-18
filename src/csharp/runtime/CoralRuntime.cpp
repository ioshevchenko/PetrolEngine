#include "CoralRuntime.hpp"

#include <stdexcept>
#include <string>

namespace csharp {
    namespace {
        std::string utf8Path(const std::filesystem::path& path) {
            const auto utf8 = path.u8string();
            return {utf8.begin(), utf8.end()};
        }
    }

    CoralRuntime::CoralRuntime(const std::filesystem::path& directory) : directory(directory) {
        const auto status = host.Initialize({
            .CoralDirectory = directory.string(),
            .MessageFilter = Coral::MessageLevel::Warning | Coral::MessageLevel::Error,
        });
        if (status != Coral::CoralInitStatus::Success)
            throw std::runtime_error("Could not start Coral from " + utf8Path(directory));
    }

    CoralRuntime::~CoralRuntime() { host.Shutdown(); }

    std::shared_ptr<CoralRuntime> acquireCoralRuntime(const std::filesystem::path& directory) {
        static std::weak_ptr<CoralRuntime> runtime;
        if (auto active = runtime.lock()) {
            if (active->directory != directory)
                throw std::runtime_error("The active Coral host uses a different runtime directory");
            return active;
        }
        auto active = std::make_shared<CoralRuntime>(directory);
        runtime = active;
        return active;
    }
}
