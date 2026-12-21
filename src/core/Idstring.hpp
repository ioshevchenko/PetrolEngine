#ifndef PETROLENGINE_IDSTRING_H
#define PETROLENGINE_IDSTRING_H
#include <string>
#include <string_view>
#include <cstdint>

namespace core {
    class Idstring {
    public:
        explicit Idstring(const std::string& _string = "");
        explicit Idstring(uint64_t hash);

        Idstring(const Idstring& other);

        // Process-wide reverse-lookup registry for human-readable names of hashed identifiers.
        // Used by s() for diagnostics and inspectors; never affects key() or equality.
        static void intern(uint64_t rawHash, std::string_view text);
        [[nodiscard]] static std::string lookup(uint64_t rawHash);

        // Stable table key, derived ONLY from the hash. Two Idstrings that compare equal must
        // produce the same key — that is the whole point of a hash-derived key, which script
        // uses to index tables by object name. It must NOT return the source string: an Idstring
        // built from text and one built from a hash are equal, but would then key differently.
        // (That bug indexed a light table by name in one place and by hash in another, so the
        // lookup came back nil and the armour menu threw on its way back out.)
        [[nodiscard]] std::string key() const;

        // The source string an Idstring was built from, empty-hash fallback aside. This is
        // Human-readable source string — used for paths and names, never as a table key.
        [[nodiscard]] std::string s() const;

        [[nodiscard]] std::string tostring() const;

        [[nodiscard]] uint64_t raw_hash() const;

        [[nodiscard]] Idstring id() const;

        bool operator==(const Idstring& other) const;
        bool operator!=(const Idstring& other) const;

        [[nodiscard]] uint64_t hash() const;

        ~Idstring();
    private:
        uint64_t m_hash;
        uint64_t m_swapped_bytes;
        std::string m_original_string;
    };
}

#endif