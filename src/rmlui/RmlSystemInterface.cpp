#include "RmlSystemInterface.hpp"

#include <cstdio>

namespace rmlui {

    RmlSystemInterface::RmlSystemInterface()
        : m_start(std::chrono::steady_clock::now()) {}

    double RmlSystemInterface::GetElapsedTime() {
        const auto now = std::chrono::steady_clock::now();
        return std::chrono::duration<double>(now - m_start).count();
    }

    bool RmlSystemInterface::LogMessage(Rml::Log::Type type, const Rml::String& message) {
        const char* label = "info";
        switch (type) {
            case Rml::Log::LT_ALWAYS:  label = "always"; break;
            case Rml::Log::LT_ERROR:   label = "error"; break;
            case Rml::Log::LT_ASSERT:  label = "assert"; break;
            case Rml::Log::LT_WARNING: label = "warning"; break;
            case Rml::Log::LT_INFO:    label = "info"; break;
            case Rml::Log::LT_DEBUG:   label = "debug"; break;
            default: break;
        }
        if (type == Rml::Log::LT_ERROR || type == Rml::Log::LT_ASSERT || type == Rml::Log::LT_WARNING)
            std::fprintf(stderr, "[RmlUi][%s] %s\n", label, message.c_str());
        else
            std::printf("[RmlUi][%s] %s\n", label, message.c_str());
        return true;
    }

}
