#include "FrameProfiler.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <deque>
#include <mutex>
#include <unordered_map>
#include <utility>

namespace core::diag {

    namespace {
        constexpr size_t kFrameHistory = 180;

        uint64_t nowNs() {
            using namespace std::chrono;
            return static_cast<uint64_t>(
                duration_cast<nanoseconds>(steady_clock::now().time_since_epoch()).count());
        }

        enum class EventKind : uint8_t {
            Zone,
            Record,
            Counter,
        };

        struct ThreadEvent {
            double value = 0.0; // zone/record: milliseconds; counter: value
            uint64_t aux = 0;   // record: calls; counter: unused
            ZoneId zone = InvalidZoneId;
            EventKind kind = EventKind::Zone;
            uint8_t padding[2] = {0, 0};
        };

        struct SectionAccum {
            double ms = 0.0;
            uint32_t calls = 0;
        };

        struct FrameSection {
            ZoneId zone = InvalidZoneId;
            double ms = 0.0;
            uint32_t calls = 0;
        };

        struct FrameRecord {
            double frameMs = 0.0;
            std::vector<FrameSection> sections;
        };

        struct ZoneInfo {
            std::string name;
            std::string category;
        };
    }

    struct FrameProfiler::Impl {
        static constexpr uint32_t kThreadEventCapacity = 2048;

        struct ThreadBuffer {
            Impl* owner = nullptr;
            alignas(64) std::atomic<uint32_t> head{0};
            alignas(64) std::atomic<uint32_t> tail{0};
            std::array<ThreadEvent, kThreadEventCapacity> events{};
            std::atomic<uint64_t> dropped{0};

            explicit ThreadBuffer(Impl* impl) : owner(impl) {
                if (owner) owner->registerBuffer(this);
            }

            ~ThreadBuffer() {
                if (owner) owner->unregisterBuffer(this);
            }

            ThreadBuffer(const ThreadBuffer&) = delete;
            ThreadBuffer& operator=(const ThreadBuffer&) = delete;

            // Single-producer (owner thread) / single-consumer (endFrame) bounded ring.
            // When full the new event is dropped instead of blocking or allocating.
            void push(const ThreadEvent& event) {
                const uint32_t write = head.load(std::memory_order_relaxed);
                const uint32_t read = tail.load(std::memory_order_acquire);
                if (write - read >= kThreadEventCapacity) {
                    dropped.fetch_add(1, std::memory_order_relaxed);
                    return;
                }
                events[write % kThreadEventCapacity] = event;
                head.store(write + 1, std::memory_order_release);
            }

            template<class Callback>
            void drain(Callback&& callback) {
                uint32_t read = tail.load(std::memory_order_relaxed);
                const uint32_t write = head.load(std::memory_order_acquire);
                while (read != write) {
                    callback(events[read % kThreadEventCapacity]);
                    ++read;
                }
                tail.store(read, std::memory_order_release);
            }
        };

        std::atomic<bool> enabled{true};

        mutable std::mutex zonesMutex;
        std::unordered_map<std::string, ZoneId> zoneIds;
        std::vector<ZoneInfo> zones;

        std::mutex buffersMutex;
        std::vector<ThreadBuffer*> buffers;

        mutable std::mutex dataMutex;
        std::deque<FrameRecord> history;
        bool frameActive = false;
        uint64_t frameStartNs = 0;
        std::unordered_map<std::string, double> counters;

        std::mutex observersMutex;
        uint64_t nextObserverId = 1;
        std::unordered_map<uint64_t, FrameObserver> observers;

        Impl() {
            zones.push_back({}); // ZoneId 0 is invalid.
        }

        ThreadBuffer& localBuffer() {
            thread_local ThreadBuffer buffer(this);
            return buffer;
        }

        void registerBuffer(ThreadBuffer* buffer) {
            std::lock_guard lock(buffersMutex);
            buffers.push_back(buffer);
        }

        void unregisterBuffer(ThreadBuffer* buffer) {
            std::lock_guard lock(buffersMutex);
            std::erase(buffers, buffer);
        }

        ZoneId findOrRegisterZone(std::string_view name, std::string_view category) {
            if (name.empty()) return InvalidZoneId;
            std::lock_guard lock(zonesMutex);
            const std::string key(name);
            if (const auto found = zoneIds.find(key); found != zoneIds.end())
                return found->second;
            if (zones.size() >= static_cast<size_t>(~ZoneId{0}))
                return InvalidZoneId;
            const ZoneId id = static_cast<ZoneId>(zones.size());
            zones.push_back({key, std::string(category)});
            zoneIds.emplace(key, id);
            return id;
        }

        ZoneInfo zoneInfo(ZoneId id) {
            std::lock_guard lock(zonesMutex);
            if (id < zones.size()) return zones[id];
            return {};
        }

        void pushEvent(const ThreadEvent& event) {
            localBuffer().push(event);
        }

        void discardAll() {
            std::lock_guard lock(buffersMutex);
            for (auto* buffer : buffers)
                buffer->drain([](const ThreadEvent&) {});
        }

        FrameSnapshot buildSnapshotLocked() const {
            FrameSnapshot snapshot;
            const size_t frameCount = history.size();
            if (frameCount == 0) return snapshot;

            double sum = 0.0;
            double maxFrame = 0.0;
            for (const auto& frame : history) {
                sum += frame.frameMs;
                maxFrame = std::max(maxFrame, frame.frameMs);
            }
            snapshot.frameLastMs = history.back().frameMs;
            snapshot.frameAvgMs = sum / static_cast<double>(frameCount);
            snapshot.frameMaxMs = maxFrame;

            struct Aggregate {
                double sum = 0.0;
                double max = 0.0;
                double last = 0.0;
                uint32_t calls = 0;
                bool inLast = false;
            };
            std::unordered_map<ZoneId, Aggregate> aggregates;
            for (size_t frameIndex = 0; frameIndex < frameCount; ++frameIndex) {
                const bool isLast = frameIndex + 1 == frameCount;
                for (const auto& section : history[frameIndex].sections) {
                    auto& aggregate = aggregates[section.zone];
                    aggregate.sum += section.ms;
                    aggregate.max = std::max(aggregate.max, section.ms);
                    if (isLast) {
                        aggregate.last = section.ms;
                        aggregate.calls = section.calls;
                        aggregate.inLast = true;
                    }
                }
            }

            snapshot.sections.reserve(aggregates.size());
            {
                std::lock_guard lock(zonesMutex);
                for (const auto& [zone, aggregate] : aggregates) {
                    ProfileSectionSnapshot section;
                    if (zone < zones.size()) {
                        section.name = zones[zone].name;
                        section.category = zones[zone].category;
                    }
                    section.lastMs = aggregate.inLast ? aggregate.last : 0.0;
                    section.avgMs = aggregate.sum / static_cast<double>(frameCount);
                    section.maxMs = aggregate.max;
                    section.calls = aggregate.inLast ? aggregate.calls : 0;
                    if (!section.name.empty()) snapshot.sections.push_back(std::move(section));
                }
            }
            std::sort(snapshot.sections.begin(), snapshot.sections.end(),
                      [](const ProfileSectionSnapshot& a, const ProfileSectionSnapshot& b) {
                          if (a.avgMs != b.avgMs) return a.avgMs > b.avgMs;
                          if (a.lastMs != b.lastMs) return a.lastMs > b.lastMs;
                          return a.name < b.name;
                      });
            return snapshot;
        }
    };

    FrameProfiler& FrameProfiler::instance() {
        // Intentionally leaked: thread-local buffers unregister during thread teardown, which
        // can happen after static destruction on process exit.
        static FrameProfiler* profiler = new FrameProfiler();
        return *profiler;
    }

    FrameProfiler::FrameProfiler() : m_impl(std::make_unique<Impl>()) {}

    FrameProfiler::~FrameProfiler() = default;

    void FrameProfiler::beginFrame() {
        auto& impl = *m_impl;
        if (!impl.enabled.load(std::memory_order_acquire)) {
            impl.frameActive = false;
            return;
        }
        impl.frameStartNs = nowNs();
        impl.frameActive = true;
    }

    void FrameProfiler::endFrame() {
        auto& impl = *m_impl;
        if (!impl.enabled.load(std::memory_order_acquire)) {
            impl.discardAll();
            impl.frameActive = false;
            return;
        }

        const uint64_t endNs = nowNs();
        double frameMs = 0.0;
        if (impl.frameActive && endNs >= impl.frameStartNs)
            frameMs = static_cast<double>(endNs - impl.frameStartNs) * 1e-6;

        std::unordered_map<ZoneId, SectionAccum> sectionAccum;
        {
            std::lock_guard lock(impl.buffersMutex);
            for (auto* buffer : impl.buffers) {
                buffer->drain([&](const ThreadEvent& event) {
                    if (event.kind == EventKind::Counter || event.zone == InvalidZoneId) return;
                    auto& accum = sectionAccum[event.zone];
                    accum.ms += event.value;
                    if (event.kind == EventKind::Record)
                        accum.calls += static_cast<uint32_t>(std::min<uint64_t>(
                            event.aux, static_cast<uint64_t>(~uint32_t{0})));
                    else
                        accum.calls += 1;
                });
            }
        }

        FrameRecord record;
        record.frameMs = frameMs;
        record.sections.reserve(sectionAccum.size());
        for (const auto& [zone, accum] : sectionAccum)
            record.sections.push_back({zone, accum.ms, accum.calls});

        FrameSnapshot snapshot;
        {
            std::lock_guard lock(impl.dataMutex);
            impl.history.push_back(std::move(record));
            while (impl.history.size() > kFrameHistory)
                impl.history.pop_front();
            impl.frameActive = false;
            snapshot = impl.buildSnapshotLocked();
        }

        std::vector<FrameObserver> observers;
        {
            std::lock_guard lock(impl.observersMutex);
            observers.reserve(impl.observers.size());
            for (const auto& [id, observer] : impl.observers)
                if (observer) observers.push_back(observer);
        }
        for (auto& observer : observers) {
            try {
                observer(snapshot);
            } catch (...) {
                // Observers (I/O exporters, managed hooks) must never take down the game loop.
            }
        }
    }

    ZoneId FrameProfiler::zoneId(std::string_view name, std::string_view category) {
        return m_impl->findOrRegisterZone(name, category);
    }

    void FrameProfiler::setEnabled(const bool newEnabled) {
        m_impl->enabled.store(newEnabled, std::memory_order_release);
        if (!newEnabled) {
            m_impl->discardAll();
            std::lock_guard lock(m_impl->dataMutex);
            m_impl->frameActive = false;
        }
    }

    bool FrameProfiler::enabled() const {
        return m_impl->enabled.load(std::memory_order_acquire);
    }

    void FrameProfiler::record(const std::string_view name, const double ms, const uint32_t calls) {
        if (!enabled()) return;
        const ZoneId zone = zoneId(name);
        if (zone == InvalidZoneId) return;
        ThreadEvent event;
        event.kind = EventKind::Record;
        event.zone = zone;
        event.value = ms;
        event.aux = calls;
        m_impl->pushEvent(event);
    }

    void FrameProfiler::setCounter(const std::string_view name, const double value) {
        if (!enabled() || name.empty()) return;
        std::lock_guard lock(m_impl->dataMutex);
        m_impl->counters[std::string(name)] = value;
    }

    double FrameProfiler::counterValue(const std::string_view name) const {
        std::lock_guard lock(m_impl->dataMutex);
        if (const auto found = m_impl->counters.find(std::string(name)); found != m_impl->counters.end())
            return found->second;
        return 0.0;
    }

    void FrameProfiler::reset() {
        auto& impl = *m_impl;
        impl.discardAll();
        std::lock_guard lock(impl.dataMutex);
        impl.history.clear();
        impl.counters.clear();
        impl.frameActive = false;
        impl.frameStartNs = 0;
    }

    FrameSnapshot FrameProfiler::snapshot() const {
        auto& impl = *m_impl;
        std::lock_guard lock(impl.dataMutex);
        return impl.buildSnapshotLocked();
    }

    uint64_t FrameProfiler::addObserver(FrameObserver observer) {
        std::lock_guard lock(m_impl->observersMutex);
        const uint64_t id = m_impl->nextObserverId++;
        if (observer) m_impl->observers.emplace(id, std::move(observer));
        return id;
    }

    void FrameProfiler::removeObserver(const uint64_t id) {
        std::lock_guard lock(m_impl->observersMutex);
        m_impl->observers.erase(id);
    }

    void FrameProfiler::recordZoneMs(const ZoneId zone, const double ms) {
        if (zone == InvalidZoneId) return;
        ThreadEvent event;
        event.kind = EventKind::Zone;
        event.zone = zone;
        event.value = ms;
        m_impl->pushEvent(event);
    }

    FrameProfiler::Scope::Scope(const ZoneId zone) {
        if (zone == InvalidZoneId) return;
        auto& profiler = FrameProfiler::instance();
        if (!profiler.enabled()) return;
        m_profiler = &profiler;
        m_zone = zone;
        m_startNs = nowNs();
        m_active = true;
    }

    FrameProfiler::Scope::Scope(const std::string_view name, const std::string_view category) {
        auto& profiler = FrameProfiler::instance();
        if (!profiler.enabled()) return;
        const ZoneId zone = profiler.zoneId(name, category);
        if (zone == InvalidZoneId) return;
        m_profiler = &profiler;
        m_zone = zone;
        m_startNs = nowNs();
        m_active = true;
    }

    FrameProfiler::Scope::~Scope() {
        if (!m_active || !m_profiler) return;
        const uint64_t endNs = nowNs();
        const double ms = endNs >= m_startNs
            ? static_cast<double>(endNs - m_startNs) * 1e-6
            : 0.0;
        if (m_profiler->enabled())
            m_profiler->recordZoneMs(m_zone, ms);
    }
}
