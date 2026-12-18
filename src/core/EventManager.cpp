#include "EventManager.hpp"
#include <algorithm>

namespace core {

    EventManager::ListenerId EventManager::registerListener(uint64_t eventHash, EventCallback cb) {
        ListenerId id = m_nextId++;
        m_listeners[eventHash].push_back({id, std::move(cb)});
        m_listenerToEvent[id] = eventHash;
        return id;
    }

    void EventManager::unregisterListener(ListenerId id) {
        auto it = m_listenerToEvent.find(id);
        if (it == m_listenerToEvent.end()) return;

        uint64_t eventHash = it->second;
        auto& vec = m_listeners[eventHash];
        vec.erase(std::remove_if(vec.begin(), vec.end(),
            [id](const Listener& l) { return l.id == id; }), vec.end());

        if (vec.empty()) m_listeners.erase(eventHash);
        m_listenerToEvent.erase(it);
    }

    void EventManager::triggerEvent(uint64_t eventHash) {
        auto it = m_listeners.find(eventHash);
        if (it == m_listeners.end()) return;

        auto listeners = it->second;
        for (auto& listener : listeners)
            listener.callback();
    }

    void EventManager::reset() {
        m_listeners.clear();
        m_listenerToEvent.clear();
        m_nextId = 1;
    }

}
