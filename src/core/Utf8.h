#ifndef PETROLENGINE_UTF8_H
#define PETROLENGINE_UTF8_H
#include <string>
#include <vector>

namespace core {
    class Utf8 {
    public:
        static std::vector<int> byte(std::string_view text, size_t start = 1, size_t end = 1);

        static std::vector<std::string> characters(std::string_view text);

        static std::string toLower(std::string_view text);
        static std::string toUpper(std::string_view text);
        static size_t len(std::string_view text);
        static std::string sub(std::string_view text, int i, int j);
    };
}

#endif
