#include "PugiXmlReader.hpp"

#include <pugixml.hpp>
#include <vector>

namespace core::xml {

    PugiXmlNode::PugiXmlNode(std::shared_ptr<const pugi::xml_document> document, pugi::xml_node node)
        : m_document(std::move(document)), m_node(node) {}

    std::string PugiXmlNode::name() const {
        return m_node.name();
    }

    std::string PugiXmlNode::text() const {
        return m_node.text().as_string();
    }

    bool PugiXmlNode::hasAttribute(const std::string& key) const {
        return !!m_node.attribute(key.c_str());
    }

    std::string PugiXmlNode::attribute(const std::string& key) const {
        return m_node.attribute(key.c_str()).value();
    }

    std::optional<std::string> PugiXmlNode::attributeOpt(const std::string& key) const {
        auto attr = m_node.attribute(key.c_str());
        return attr ? std::make_optional<std::string>(attr.value()) : std::nullopt;
    }

    bool PugiXmlNode::hasChild(const std::string& name) const {
        return !!m_node.child(name.c_str());
    }

    std::shared_ptr<INodeImpl> PugiXmlNode::child(const std::string& name) const {
        auto c = m_node.child(name.c_str());
        return c ? std::make_shared<PugiXmlNode>(m_document, c) : nullptr;
    }

    std::shared_ptr<INodeImpl> PugiXmlNode::firstChild() const {
        auto c = m_node.first_child();
        return c ? std::make_shared<PugiXmlNode>(m_document, c) : nullptr;
    }

    std::shared_ptr<INodeImpl> PugiXmlNode::nextSibling() const {
        auto s = m_node.next_sibling();
        return s ? std::make_shared<PugiXmlNode>(m_document, s) : nullptr;
    }

    bool PugiXmlNode::valid() const {
        return !!m_node;
    }

    PugiXmlReader::PugiXmlReader() = default;
    PugiXmlReader::~PugiXmlReader() = default;

    bool PugiXmlReader::loadBuffer(std::span<const uint8_t> data) {
        m_doc = std::make_shared<pugi::xml_document>();
        m_result = m_doc->load_buffer(data.data(), data.size());
        if (!m_result) {
            if (const auto preprocess = activeTextXmlPreprocessor()) {
                const auto processed = preprocess(data);
                if (!processed.empty()) {
                    pugi::xml_document retryDoc;
                    const auto retryResult =
                        retryDoc.load_buffer(processed.data(), processed.size());
                    if (retryResult) {
                        m_doc->reset(retryDoc);
                        m_result = retryResult;
                    }
                }
            }
        }
        return m_result;
    }

    bool PugiXmlReader::loadFile(const std::string& path) {
        m_doc = std::make_shared<pugi::xml_document>();
        m_result = m_doc->load_file(path.c_str());
        return m_result;
    }

    bool PugiXmlReader::valid() const {
        return m_result;
    }

    std::string PugiXmlReader::error() const {
        return m_result.description();
    }

    XmlNode PugiXmlReader::root() const {
        if (!m_doc) return {};
        auto c = m_doc->first_child();
        return XmlNode(c ? std::make_shared<PugiXmlNode>(m_doc, c) : nullptr);
    }

}
