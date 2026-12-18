#pragma once
#include <cstdint>
#include <functional>
#include <unordered_map>
#include <vector>

namespace core {

    class EventManager {
    public:
        using ListenerId = uint32_t;
        using EventCallback = std::function<void()>;

        ListenerId registerListener(uint64_t eventHash, EventCallback cb);
        void unregisterListener(ListenerId id);
        void triggerEvent(uint64_t eventHash);
        void reset();

    private:
        struct Listener {
            ListenerId id;
            EventCallback callback;
        };

        ListenerId m_nextId = 1;
        std::unordered_map<uint64_t, std::vector<Listener>> m_listeners;
        std::unordered_map<ListenerId, uint64_t> m_listenerToEvent;
    };

}
