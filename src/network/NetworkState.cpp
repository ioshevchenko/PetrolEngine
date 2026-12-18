#include "network/NetworkState.hpp"

namespace network {
    NetworkState& NetworkState::instance() {
        static NetworkState state;
        return state;
    }
} // namespace network
