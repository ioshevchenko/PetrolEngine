#ifndef PETROLENGINE_MD5_HPP
#define PETROLENGINE_MD5_HPP

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace core::math {
    std::string md5_hash(const std::string &input);
    std::array<uint8_t, 16> md5_bytes(const uint8_t* data, size_t len);
    std::array<uint8_t, 16> md5_bytes(const std::vector<uint8_t>& data);
}

#endif
