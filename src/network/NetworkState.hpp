#pragma once
#include <cstdint>
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

namespace network {

    enum class NetworkRole { Disconnected, Server, Client };

    class NetworkPeer {
        int m_id = 0;
        std::string m_userId;
        std::string m_name;
        bool m_local = false;

    public:
        NetworkPeer() = default;
        NetworkPeer(int id, std::string userId, std::string name, bool local)
            : m_id(id), m_userId(std::move(userId)), m_name(std::move(name)), m_local(local) {}

        [[nodiscard]] int id() const { return m_id; }
        [[nodiscard]] const std::string &userId() const { return m_userId; }
        [[nodiscard]] const std::string &name() const { return m_name; }
        [[nodiscard]] bool isLocal() const { return m_local; }

        void setId(int id) { m_id = id; }
        void setUserId(const std::string &v) { m_userId = v; }
        void setName(const std::string &v) { m_name = v; }
    };

    class NetworkState {
        NetworkRole m_role = NetworkRole::Disconnected;
        bool m_multiplayer = false;
        bool m_playing = false;
        int m_nextPeerId = 1;

        NetworkPeer m_localPeer;
        std::unordered_map<int, NetworkPeer> m_peers;

    public:
        static NetworkState &instance();

        void setRole(NetworkRole role) { m_role = role; }
        [[nodiscard]] NetworkRole role() const { return m_role; }

        [[nodiscard]] bool isServer() const { return m_role == NetworkRole::Server; }
        [[nodiscard]] bool isClient() const { return m_role == NetworkRole::Client; }
        [[nodiscard]] bool isDisconnected() const { return m_role == NetworkRole::Disconnected; }

        void setMultiplayer(bool v) { m_multiplayer = v; }
        [[nodiscard]] bool multiplayer() const { return m_multiplayer; }

        void setPlaying(bool v) { m_playing = v; }
        [[nodiscard]] bool playing() const { return m_playing; }

        NetworkPeer &localPeer() { return m_localPeer; }
        [[nodiscard]] const NetworkPeer &localPeer() const { return m_localPeer; }

        int addPeer(const std::string &userId, const std::string &name) {
            int id = m_nextPeerId++;
            m_peers.emplace(id, NetworkPeer(id, userId, name, false));
            return id;
        }

        void removePeer(int id) { m_peers.erase(id); }

        NetworkPeer *peer(int id) {
            auto it = m_peers.find(id);
            return it != m_peers.end() ? &it->second : nullptr;
        }

        [[nodiscard]] const std::unordered_map<int, NetworkPeer> &peers() const { return m_peers; }

        std::vector<NetworkPeer *> clientPeers() {
            std::vector<NetworkPeer *> result;
            for (auto &[id, p] : m_peers)
                if (!p.isLocal()) result.push_back(&p);
            return result;
        }

        void reset() {
            m_role = NetworkRole::Disconnected;
            m_multiplayer = false;
            m_playing = false;
            m_peers.clear();
            m_nextPeerId = 1;
        }
    };

}
