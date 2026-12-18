#include "Idstring.hpp"

#include <iomanip>
#include <sstream>

#include "Math/Hash64.hpp"

namespace core {
    Idstring::Idstring(const std::string& _string) {
        //m_hash = math::Hash64::hashString(_string, 0);
        m_hash = math::Hash64::swapBytes(math::Hash64::hashString(_string, 0));
        m_swapped_bytes = math::Hash64::hashString(_string, 0);
        m_original_string = _string;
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
