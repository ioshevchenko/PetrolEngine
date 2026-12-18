// <dependencies>/<depends_on> and <network> parsing. Samples below are copied from unit
// fixtures covering prop declarations and character network declarations.
#include "test_main.hpp"
#include "core/XmlReader.hpp"

#include <string>
#include <string_view>

TEST_CASE(parse_xml_or_binary_keeps_text_nodes_alive) {
    const std::string xml = "\xEF\xBB\xBF \n<unit><network sync='client' /></unit>";
    const std::span data(reinterpret_cast<const uint8_t*>(xml.data()), xml.size());
    const auto node = core::xml::parseXmlOrBinary(data).child("network");
    CHECK(node.valid());
    CHECK_EQ(node.attribute("sync"), std::string("client"));
}

TEST_CASE(parse_xml_or_binary_only_decodes_binary_with_a_registered_decoder) {
    using namespace core::xml;
    const auto previous = registerBinaryXmlDecoder(nullptr);
    constexpr uint8_t binary[] = {0, 1, 2};
    CHECK(!parseXmlOrBinary(binary).valid());

    registerBinaryXmlDecoder([](std::span<const uint8_t> data) -> XmlNode {
        CHECK_EQ(data.size(), size_t(3));
        constexpr std::string_view xml = "<decoded/>";
        return parseXmlOrBinary({reinterpret_cast<const uint8_t*>(xml.data()), xml.size()});
    });
    bool decodedBinary = false;
    CHECK_EQ(parseXmlOrBinary(binary, &decodedBinary).name(), std::string("decoded"));
    CHECK(decodedBinary);
    const std::string malformed = " <broken>";
    CHECK(!parseXmlOrBinary({reinterpret_cast<const uint8_t*>(malformed.data()), malformed.size()},
                            &decodedBinary).valid());
    CHECK(!decodedBinary);
    registerBinaryXmlDecoder(previous);
}
