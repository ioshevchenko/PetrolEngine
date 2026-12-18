#ifndef PETROLENGINE_PUGIXMLREADER_HPP
#define PETROLENGINE_PUGIXMLREADER_HPP

#include "XmlReader.hpp"

#include <pugixml.hpp>

namespace core::xml {

    class PugiXmlNode : public INodeImpl {
    public:
        PugiXmlNode(std::shared_ptr<const pugi::xml_document> document, pugi::xml_node node);

        std::string name() const override;
        std::string text() const override;
        bool hasAttribute(const std::string& key) const override;
        std::string attribute(const std::string& key) const override;
        std::optional<std::string> attributeOpt(const std::string& key) const override;
        bool hasChild(const std::string& name) const override;
        std::shared_ptr<INodeImpl> child(const std::string& name) const override;
        std::shared_ptr<INodeImpl> firstChild() const override;
        std::shared_ptr<INodeImpl> nextSibling() const override;
        bool valid() const override;

    private:
        std::shared_ptr<const pugi::xml_document> m_document;
        pugi::xml_node m_node;
    };

    class PugiXmlReader : public IXmlReader {
    public:
        PugiXmlReader();
        ~PugiXmlReader();

        bool loadBuffer(std::span<const uint8_t> data) override;
        bool loadFile(const std::string& path) override;
        bool valid() const override;
        std::string error() const override;
        XmlNode root() const override;

    private:
        std::shared_ptr<pugi::xml_document> m_doc;
        pugi::xml_parse_result m_result;
    };

}

#endif
