#include "test_main.hpp"
#include "core/XmlReader.hpp"


#include <span>
#include <string>
#include <vector>

namespace {
    std::span<const uint8_t> bytesOf(const std::string& text) {
        return {reinterpret_cast<const uint8_t*>(text.data()), text.size()};
    }

    std::vector<uint8_t> addTestSeparator(std::span<const uint8_t> data) {
        std::vector<uint8_t> out;
        out.reserve(data.size() + 4);
        bool inQuotes = false;
        for (size_t i = 0; i < data.size(); ++i) {
            out.push_back(data[i]);
            if (data[i] != '"') continue;
            const bool wasClosing = inQuotes;
            inQuotes = !inQuotes;
            if (wasClosing && i + 1 < data.size() && data[i + 1] == 'e') out.push_back(' ');
        }
        return out;
    }
}

TEST_CASE(xml_reader_is_strict_without_a_registered_preprocessor) {
    const auto previous = core::xml::registerTextXmlPreprocessor(nullptr);
    const std::string malformed = R"(<unit name="dm_wood_frame"enabled="true"/>)";
    auto reader = core::xml::createXmlReader();
    CHECK(!reader->loadBuffer(bytesOf(malformed)));
    core::xml::registerTextXmlPreprocessor(previous);
}

TEST_CASE(xml_reader_runs_registered_preprocessor_only_after_failure) {
    const auto previous = core::xml::registerTextXmlPreprocessor(&addTestSeparator);
    const std::string malformed = R"(<unit name="dm_wood_frame"enabled="true"/>)";
    auto reader = core::xml::createXmlReader();
    CHECK(reader->loadBuffer(bytesOf(malformed)));
    CHECK_EQ(reader->root().attribute("name"), std::string("dm_wood_frame"));
    CHECK_EQ(reader->root().attribute("enabled"), std::string("true"));
    core::xml::registerTextXmlPreprocessor(previous);
}

