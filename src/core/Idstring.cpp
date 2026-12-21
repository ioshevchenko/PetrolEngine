#include "Idstring.hpp"

#include <iomanip>
#include <mutex>
#include <shared_mutex>
#include <sstream>
#include <unordered_map>

#include "Math/Hash64.hpp"

namespace core {
    namespace {
        struct InternTable {
            std::shared_mutex mutex;
            std::unordered_map<uint64_t, std::string> names;
        };

        InternTable& internTable() {
            static InternTable* table = new InternTable();
            return *table;
        }
    }

    void Idstring::intern(uint64_t rawHash, std::string_view text) {
        if (rawHash == 0 || text.empty() || text.size() > 192)
            return;
        auto& table = internTable();
        {
            std::shared_lock lock(table.mutex);
            if (table.names.find(rawHash) != table.names.end())
                return;
        }
        std::unique_lock lock(table.mutex);
        table.names.try_emplace(rawHash, text);
    }

    std::string Idstring::lookup(uint64_t rawHash) {
        if (rawHash == 0)
            return {};
        auto& table = internTable();
        std::shared_lock lock(table.mutex);
        if (const auto it = table.names.find(rawHash); it != table.names.end())
            return it->second;
        return {};
    }

    Idstring::Idstring(const std::string& _string) {
        //m_hash = math::Hash64::hashString(_string, 0);
        m_swapped_bytes = math::Hash64::hashString(_string, 0);
        m_hash = math::Hash64::swapBytes(m_swapped_bytes);
        m_original_string = _string;
        intern(m_swapped_bytes, _string);
    }

    Idstring::Idstring(uint64_t hash)
        : m_hash(math::Hash64::swapBytes(hash)), m_swapped_bytes(hash) {}

    Idstring::Idstring(const Idstring& other) = default;

    std::string Idstring::key() const {
        std::ostringstream ss;
        ss << std::hex << std::setw(16) << std::setfill('0') << m_hash;
        return ss.str();
    }

    std::string Idstring::s() const {
        if (!m_original_string.empty())
            return m_original_string;
        if (auto resolved = lookup(m_swapped_bytes); !resolved.empty())
            return resolved;
        return key();
    }

    std::string Idstring::tostring() const {
        char buf[32];
        snprintf(buf, sizeof(buf), "@ID%016llx@", m_hash);
        return buf;
    }

    uint64_t Idstring::raw_hash() const {
        return m_swapped_bytes;
    }

    Idstring Idstring::id() const { return *this; }

    bool Idstring::operator==(const Idstring &other) const {
        return m_hash == other.m_hash;
    }

    bool Idstring::operator!=(const Idstring &other) const {
        return m_hash != other.m_hash;
    }

    uint64_t Idstring::hash() const {
        return m_hash;
    }

    Idstring::~Idstring() = default;
}
