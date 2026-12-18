#ifndef PETROLENGINE_FRAMEPROFILER_HPP
#define PETROLENGINE_FRAMEPROFILER_HPP

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace core::diag {

    using ZoneId = uint32_t;
    inline constexpr ZoneId InvalidZoneId = 0;

    struct ProfileSectionSnapshot {
        std::string name;
        std::string category;
        double lastMs = 0.0;
        double avgMs = 0.0;
        double maxMs = 0.0;
        uint32_t calls = 0;
    };

    struct FrameSnapshot {
        double frameLastMs = 0.0;
        double frameAvgMs = 0.0;
        double frameMaxMs = 0.0;
        std::vector<ProfileSectionSnapshot> sections;
    };

    // Lightweight, dependency-free frame profiler modeled on the event/frame model of
    // Tracy/Optick/Chrome trace: hot scopes write completed events into a fixed thread-local
    // ring buffer (no allocation, no lock), and endFrame() drains those buffers into a ring of
    // recent frame aggregates. Names are registered once and referenced by ZoneId afterwards.
    class FrameProfiler {
    public:
        using FrameObserver = std::function<void(const FrameSnapshot&)>;

        static FrameProfiler& instance();

        void beginFrame();
        void endFrame();

        ZoneId zoneId(std::string_view name, std::string_view category = {});
        void setEnabled(bool enabled);
        bool enabled() const;

        // External/GPU/managed measurements. `ms` is the time spent by the section this call,
        // `calls` is the number of logical calls represented by that measurement.
        void record(std::string_view name, double ms, uint32_t calls = 1);
        void setCounter(std::string_view name, double value);
        double counterValue(std::string_view name) const;

        void reset();

        // All sections present in the retained frame window, sorted by avgMs (desc), then lastMs.
        FrameSnapshot snapshot() const;

        uint64_t addObserver(FrameObserver observer);
        void removeObserver(uint64_t id);

        class Scope {
        public:
            explicit Scope(ZoneId zone);
            Scope(std::string_view name, std::string_view category = {});
            ~Scope();

            Scope(const Scope&) = delete;
            Scope& operator=(const Scope&) = delete;
            Scope(Scope&&) = delete;
            Scope& operator=(Scope&&) = delete;

        private:
            FrameProfiler* m_profiler = nullptr;
            ZoneId m_zone = InvalidZoneId;
            uint64_t m_startNs = 0;
            bool m_active = false;
        };

    private:
        FrameProfiler();
        ~FrameProfiler();
        FrameProfiler(const FrameProfiler&) = delete;
        FrameProfiler& operator=(const FrameProfiler&) = delete;

        void recordZoneMs(ZoneId zone, double ms);

        struct Impl;
        std::unique_ptr<Impl> m_impl;
    };

    inline constexpr ZoneId invalidZoneId() { return InvalidZoneId; }
}

#define PETROL_PROFILE_CONCAT_INNER(a, b) a##b
#define PETROL_PROFILE_CONCAT(a, b) PETROL_PROFILE_CONCAT_INNER(a, b)

#define PETROL_PROFILE_SCOPE_IMPL(name, id)                                                          \
    static const ::core::diag::ZoneId PETROL_PROFILE_CONCAT(petrol_profile_zone_, id) =              \
        ::core::diag::FrameProfiler::instance().zoneId(name);                                        \
    ::core::diag::FrameProfiler::Scope PETROL_PROFILE_CONCAT(petrol_profile_scope_, id)(             \
        PETROL_PROFILE_CONCAT(petrol_profile_zone_, id))

#define PETROL_PROFILE_SCOPE(name) PETROL_PROFILE_SCOPE_IMPL(name, __COUNTER__)
#define PETROL_PROFILE_FUNCTION() PETROL_PROFILE_SCOPE(__FUNCTION__)

#endif
