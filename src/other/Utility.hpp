#ifndef PETROLENGINE_UTILITY_HPP
#define PETROLENGINE_UTILITY_HPP

#include <string>

namespace other {
    class Utility {
    public:
        // AccelByte — пустые, скрипты идут по error-пути
        std::string getCurrentClientId() const { return ""; }
        std::string getCurrentClientSecret() const { return ""; }
        std::string getCurrentBaseUrl() const { return ""; }
        std::string getCurrentNamespace() const { return ""; }
        std::string getCurrentPublisherNamespace() const { return ""; }
        std::string getCurrentLambdaUrl() const { return ""; }
        std::string getTelemetryUrl() const { return ""; }
        std::string getTelemetryNamespace() const { return ""; }

        // System info — заглушки
        std::string getOsVersion() const { return "10.0"; }
        std::string getOsName() const { return "Windows"; }
        std::string getOsArchitecture() const { return "x64"; }
        std::string getCpuVendor() const { return "Unknown"; }
        std::string getCpuModel() const { return "Unknown"; }
        float getCpuFreqGhz() const { return 0.0f; }
        float getRamGb() const { return 0.0f; }
        std::string getGpuBrand() const { return "Unknown"; }
        std::string getGpuModel() const { return "Unknown"; }
        float getGpuMemoryGb() const { return 0.0f; }
        std::string getCurrentTimezone() const { return "UTC"; }
        std::string getCurrentLanguage() const { return "en"; }

        // Утилиты
        std::string generateUuid() const { return "00000000-0000-0000-0000-000000000000"; }
        std::string generateToken() const { return ""; }
        std::string splitString(const std::string& str, const std::string& delim) const { return str; }
    };
}

#endif