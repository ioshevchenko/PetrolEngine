#ifndef PETROLENGINE_XMLREADER_HPP
#define PETROLENGINE_XMLREADER_HPP

#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace core::xml {

    class INodeImpl {
    public:
        virtual ~INodeImpl() = default;
        virtual std::string name() const = 0;
        virtual std::string text() const = 0;
        virtual bool hasAttribute(const std::string& key) const = 0;
        virtual std::string attribute(const std::string& key) const = 0;
        virtual std::optional<std::string> attributeOpt(const std::string& key) const = 0;
        // Typed readers can preserve scalar attributes from binary documents.
        virtual std::optional<std::string> stringAttribute(const std::string& key) const;
        virtual std::optional<float> floatAttribute(const std::string& key) const;
        virtual bool hasChild(const std::string& name) const = 0;
        virtual std::shared_ptr<INodeImpl> child(const std::string& name) const = 0;
        virtual std::shared_ptr<INodeImpl> firstChild() const = 0;
        virtual std::shared_ptr<INodeImpl> nextSibling() const = 0;
        virtual bool valid() const = 0;
    };

    class XmlNode {
    public:
        XmlNode();

        std::string name() const;
        std::string text() const;

        bool hasAttribute(const std::string& key) const;
        std::string attribute(const std::string& key) const;
        std::optional<std::string> attributeOpt(const std::string& key) const;
        std::optional<std::string> stringAttribute(const std::string& key) const;
        std::optional<float> floatAttribute(const std::string& key) const;

        bool hasChild(const std::string& name) const;
        XmlNode child(const std::string& name) const;
        XmlNode firstChild() const;
        XmlNode nextSibling() const;

        class Iterator {
        public:
            Iterator();
            Iterator& operator++();
            bool operator!=(const Iterator& other) const;
            bool operator==(const Iterator& other) const;
            XmlNode operator*() const;
        private:
            friend class XmlNode;
            explicit Iterator(std::shared_ptr<INodeImpl> impl);
            std::shared_ptr<INodeImpl> m_impl;
        };

        Iterator begin() const;
        Iterator end() const;

        bool valid() const;

        explicit XmlNode(std::shared_ptr<INodeImpl> impl);

    private:
        std::shared_ptr<INodeImpl> m_impl;
    };

    class IXmlReader {
    public:
        virtual ~IXmlReader() = default;

        virtual bool loadBuffer(std::span<const uint8_t> data) = 0;
        virtual bool loadFile(const std::string& path) = 0;
        virtual bool valid() const = 0;
        virtual std::string error() const = 0;
        virtual XmlNode root() const = 0;
    };

    std::unique_ptr<IXmlReader> createXmlReader();

    using BinaryXmlDecoder = XmlNode (*)(std::span<const uint8_t>);

    // Registers a process-wide decoder with static lifetime. nullptr disables binary decoding.
    // Returns the previous decoder.
    BinaryXmlDecoder registerBinaryXmlDecoder(BinaryXmlDecoder decoder);

    using TextXmlPreprocessor = std::vector<uint8_t> (*)(std::span<const uint8_t>);

    // Optional process-wide text-XML preprocessor invoked only after a strict parse failure.
    // nullptr (the default) keeps strict parsing. Returns the previous preprocessor.
    TextXmlPreprocessor registerTextXmlPreprocessor(TextXmlPreprocessor preprocessor);
    TextXmlPreprocessor activeTextXmlPreprocessor();
    bool looksLikeTextXml(std::span<const uint8_t> data);
    XmlNode parseXmlOrBinary(std::span<const uint8_t> data, bool* decodedBinary = nullptr);

}

#endif
