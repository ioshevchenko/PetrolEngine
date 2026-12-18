#pragma once

#include <RmlUi/Core/FileInterface.h>

#include <cstdint>
#include <memory>
#include <vector>

namespace core::package {
    class IPackageSource;
}

namespace rmlui {

    // RmlUi file interface backed by the local filesystem and, optionally, the engine's
    // package/mount source. Plain relative paths are resolved locally first and then fall
    // back to package lookup; "mount://<path>" forces package lookup.
    //
    // Package lookup follows the engine convention used by DirectoryPackageSource:
    //   path/to/file.ext -> (Hash64("path/to/file"), Hash64("ext"))
    // with lowercase, forward-slash normalized path and extension without the dot.
    class RmlFileInterface final : public Rml::FileInterface {
    public:
        explicit RmlFileInterface(core::package::IPackageSource* packageSource = nullptr);
        ~RmlFileInterface() override = default;

        RmlFileInterface(const RmlFileInterface&) = delete;
        RmlFileInterface& operator=(const RmlFileInterface&) = delete;

        void setPackageSource(core::package::IPackageSource* packageSource) {
            m_packageSource = packageSource;
        }
        [[nodiscard]] core::package::IPackageSource* packageSource() const {
            return m_packageSource;
        }

        Rml::FileHandle Open(const Rml::String& path) override;
        void Close(Rml::FileHandle file) override;
        size_t Read(void* buffer, size_t size, Rml::FileHandle file) override;
        bool Seek(Rml::FileHandle file, long offset, int origin) override;
        size_t Tell(Rml::FileHandle file) override;
        size_t Length(Rml::FileHandle file) override;
        bool LoadFile(const Rml::String& path, Rml::String& out_data) override;

    private:
        struct OpenFile {
            std::vector<uint8_t> data;
            size_t offset = 0;
        };

        static OpenFile* fromHandle(Rml::FileHandle handle);

        bool readAll(const Rml::String& path, std::vector<uint8_t>& out) const;
        bool readLocal(const Rml::String& path, std::vector<uint8_t>& out) const;
        bool readFromMount(const Rml::String& path, std::vector<uint8_t>& out) const;

        core::package::IPackageSource* m_packageSource = nullptr;
    };

}
