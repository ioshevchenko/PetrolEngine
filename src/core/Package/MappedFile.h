#ifndef PETROLENGINE_MAPPEDFILE_H
#define PETROLENGINE_MAPPEDFILE_H
#include <filesystem>
#include <span>

namespace core::package {
    class MappedFile {
        void *m_file_handle = nullptr;
        void *m_mapping = nullptr;
        void *m_view_file = nullptr;
        size_t m_size = 0;

    public:
        explicit MappedFile(const std::filesystem::path &fileName);

        MappedFile(const MappedFile &mf) = delete;

        [[nodiscard]] size_t size() const;

        [[nodiscard]] std::span<const uint8_t> bytes() const;

        MappedFile(MappedFile &&) = delete;

        MappedFile &operator=(MappedFile &&) = delete;

        ~MappedFile();
    };
}

#endif
