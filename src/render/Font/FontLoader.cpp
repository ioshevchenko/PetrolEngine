#include "FontLoader.hpp"

#include <algorithm>
#include <mutex>
#include <string>
#include <vector>

namespace render::font {

namespace {

struct DecoderEntry {
    std::string id;
    FontDecoder decoder;
    int priority;
    uint64_t sequence;
};

struct DecoderRegistry {
    std::mutex mutex;
    std::vector<DecoderEntry> decoders;
    uint64_t nextSequence = 0;
};

DecoderRegistry& registry() {
    static DecoderRegistry instance;
    return instance;
}

void sortDecoders(std::vector<DecoderEntry>& decoders) {
    std::stable_sort(decoders.begin(), decoders.end(),
                     [](const DecoderEntry& a, const DecoderEntry& b) {
                         if (a.priority != b.priority) return a.priority > b.priority;
                         return a.sequence < b.sequence;
                     });
}

} // namespace

void registerFontDecoder(std::string_view id, FontDecoder decoder, int priority) {
    if (!decoder) {
        unregisterFontDecoder(id);
        return;
    }
    auto& reg = registry();
    std::lock_guard lock(reg.mutex);
    for (auto& entry : reg.decoders) {
        if (entry.id == id) {
            entry.decoder = decoder;
            entry.priority = priority;
            sortDecoders(reg.decoders);
            return;
        }
    }
    reg.decoders.push_back({std::string(id), decoder, priority, reg.nextSequence++});
    sortDecoders(reg.decoders);
}

bool unregisterFontDecoder(std::string_view id) {
    auto& reg = registry();
    std::lock_guard lock(reg.mutex);
    const auto it = std::find_if(reg.decoders.begin(), reg.decoders.end(),
                                 [id](const DecoderEntry& entry) { return entry.id == id; });
    if (it == reg.decoders.end()) return false;
    reg.decoders.erase(it);
    return true;
}

std::optional<Font> parseFont(std::span<const uint8_t> data) {
    std::vector<FontDecoder> snapshot;
    {
        auto& reg = registry();
        std::lock_guard lock(reg.mutex);
        snapshot.reserve(reg.decoders.size());
        for (const auto& entry : reg.decoders)
            snapshot.push_back(entry.decoder);
    }
    for (const auto decoder : snapshot) {
        if (auto result = decoder(data))
            return result;
    }
    return std::nullopt;
}

} // namespace render::font
