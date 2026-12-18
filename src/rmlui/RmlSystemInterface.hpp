#pragma once

#include <RmlUi/Core/SystemInterface.h>

#include <chrono>

namespace rmlui {

    class RmlSystemInterface final : public Rml::SystemInterface {
    public:
        RmlSystemInterface();
        ~RmlSystemInterface() override = default;

        double GetElapsedTime() override;
        bool LogMessage(Rml::Log::Type type, const Rml::String& message) override;

    private:
        std::chrono::steady_clock::time_point m_start;
    };

}
