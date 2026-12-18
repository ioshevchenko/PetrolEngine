#include "XmlReader.hpp"
#include "PugiXmlReader.hpp"

#include <atomic>
#include <cstdlib>
#include <string_view>

namespace core::xml {
    namespace {
        std::atomic<BinaryXmlDecoder> binaryXmlDecoder{nullptr};
        std::atomic<TextXmlPreprocessor> textXmlPreprocessor{nullptr};
    }

    std::optional<std::string> INodeImpl::stringAttribute(const std::string& key) const {
        return attributeOpt(key);
    }

    std::optional<float> INodeImpl::floatAttribute(const std::string& key) const {
        const auto text = stringAttribute(key);
        if (!text || text->empty()) return std::nullopt;
        return std::strtof(text->c_str(), nullptr);
    }

    XmlNode::XmlNode() = default;

    XmlNode::XmlNode(std::shared_ptr<INodeImpl> impl) : m_impl(std::move(impl)) {}

    std::string XmlNode::name() const {
        return m_impl ? m_impl->name() : "";
    }

    std::string XmlNode::text() const {
        return m_impl ? m_impl->text() : "";
    }

    bool XmlNode::hasAttribute(const std::string& key) const {
        return m_impl && m_impl->hasAttribute(key);
    }

    std::string XmlNode::attribute(const std::string& key) const {
        return m_impl ? m_impl->attribute(key) : "";
    }

    std::optional<std::string> XmlNode::attributeOpt(const std::string& key) const {
        return m_impl ? m_impl->attributeOpt(key) : std::nullopt;
    }

    std::optional<std::string> XmlNode::stringAttribute(const std::string& key) const {
        return m_impl ? m_impl->stringAttribute(key) : std::nullopt;
    }

    std::optional<float> XmlNode::floatAttribute(const std::string& key) const {
        return m_impl ? m_impl->floatAttribute(key) : std::nullopt;
    }

    bool XmlNode::hasChild(const std::string& name) const {
        return m_impl && m_impl->hasChild(name);
    }

    XmlNode XmlNode::child(const std::string& name) const {
        return m_impl ? XmlNode(m_impl->child(name)) : XmlNode{};
    }

    XmlNode XmlNode::firstChild() const {
        return m_impl ? XmlNode(m_impl->firstChild()) : XmlNode{};
    }

    XmlNode XmlNode::nextSibling() const {
        return m_impl ? XmlNode(m_impl->nextSibling()) : XmlNode{};
    }

    XmlNode::Iterator::Iterator() = default;

    XmlNode::Iterator::Iterator(std::shared_ptr<INodeImpl> impl) : m_impl(std::move(impl)) {}

    XmlNode XmlNode::Iterator::operator*() const {
        return m_impl ? XmlNode(m_impl) : XmlNode{};
    }

    XmlNode::Iterator& XmlNode::Iterator::operator++() {
        if (m_impl) m_impl = m_impl->nextSibling();
        return *this;
    }

    bool XmlNode::Iterator::operator!=(const Iterator& other) const {
        if (!m_impl && !other.m_impl) return false;
        if (!m_impl || !other.m_impl) return true;
        return m_impl.get() != other.m_impl.get();
    }

    bool XmlNode::Iterator::operator==(const Iterator& other) const {
        return !(*this != other);
    }

    XmlNode::Iterator XmlNode::begin() const {
        return m_impl ? Iterator(m_impl->firstChild()) : Iterator{};
    }

    XmlNode::Iterator XmlNode::end() const {
        return {};
    }

    bool XmlNode::valid() const {
        return m_impl && m_impl->valid();
    }

    BinaryXmlDecoder registerBinaryXmlDecoder(BinaryXmlDecoder decoder) {
        return binaryXmlDecoder.exchange(decoder);
    }

    TextXmlPreprocessor registerTextXmlPreprocessor(TextXmlPreprocessor preprocessor) {
        return textXmlPreprocessor.exchange(preprocessor);
    }

    TextXmlPreprocessor activeTextXmlPreprocessor() {
        return textXmlPreprocessor.load();
    }

    bool looksLikeTextXml(std::span<const uint8_t> data) {
        if (data.empty()) return false;
        std::string_view bytes(reinterpret_cast<const char*>(data.data()), data.size());
        using namespace std::literals;
        // Let pugixml select the encoding for wide XML with a BOM or a leading '<'.
        if (bytes.starts_with("\xFE\xFF"sv) || bytes.starts_with("\xFF\xFE"sv) ||
            bytes.starts_with("\0\0\xFE\xFF"sv) || bytes.starts_with("\0\0\0<"sv) ||
            bytes.starts_with("\0<"sv) || bytes.starts_with("<\0"sv)) return true;

        if (bytes.starts_with("\xEF\xBB\xBF"sv)) bytes.remove_prefix(3);
        const auto start = bytes.find_first_not_of(" \t\r\n");
        return start != std::string_view::npos && bytes[start] == '<';
    }

    XmlNode parseXmlOrBinary(std::span<const uint8_t> data, bool* decodedBinary) {
        if (decodedBinary) *decodedBinary = false;
        if (looksLikeTextXml(data)) {
            const auto reader = createXmlReader();
            return reader->loadBuffer(data) ? reader->root() : XmlNode{};
        }
        if (!data.empty()) {
            if (const auto decoder = binaryXmlDecoder.load()) {
                auto root = decoder(data);
                if (decodedBinary) *decodedBinary = root.valid();
                return root;
            }
        }
        return {};
    }

    std::unique_ptr<IXmlReader> createXmlReader() {
        return std::make_unique<PugiXmlReader>();
    }

}
