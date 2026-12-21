#include "MappedFile.h"

#include <stdexcept>
#include <string>

#ifdef _WIN32
#include <windows.h>
#else
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace core::package {
    MappedFile::MappedFile(const std::filesystem::path &fileName) {
#ifdef _WIN32
        m_file_handle = CreateFileW(fileName.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                                    FILE_ATTRIBUTE_NORMAL, nullptr);
        if (m_file_handle == INVALID_HANDLE_VALUE) {
            throw std::runtime_error(
                "CreateFileW failed for '" + fileName.string() +
                "', GetLastError=" + std::to_string(GetLastError())
            );
        }

        LARGE_INTEGER fileSize{};
        if (!GetFileSizeEx(m_file_handle, &fileSize)) {
            CloseHandle(m_file_handle);
            throw std::runtime_error("GetFileSizeEx failed: " + std::to_string(GetLastError()));
        }
        m_size = static_cast<size_t>(fileSize.QuadPart);

        if (m_size == 0) {
            CloseHandle(m_file_handle);
            m_file_handle = INVALID_HANDLE_VALUE;
            m_mapping = nullptr;
            m_view_file = nullptr;
            return;  // empty file — valid MappedFile with size 0
        }

        m_mapping = CreateFileMappingW(m_file_handle, nullptr, PAGE_READONLY, 0, 0, nullptr);
        if (m_mapping == nullptr) {
            CloseHandle(m_file_handle);

            throw std::runtime_error(
                "CreateFileMappingW failed for '" + fileName.string() +
                "', GetLastError=" + std::to_string(GetLastError())
            );
        }

        m_view_file = MapViewOfFile(m_mapping, FILE_MAP_READ, 0, 0, 0);
        if (m_view_file == nullptr) {
            CloseHandle(m_mapping);
            CloseHandle(m_file_handle);

            throw std::runtime_error(
                "MapViewOfFile failed for '" + fileName.string() +
                "', GetLastError=" + std::to_string(GetLastError())
            );
        }
#else
        const int fd = ::open(fileName.c_str(), O_RDONLY);
        if (fd < 0) {
            throw std::runtime_error(
                "open failed for '" + fileName.string() + "': " + std::strerror(errno)
            );
        }

        struct stat st{};
        if (::fstat(fd, &st) != 0) {
            const int err = errno;
            ::close(fd);
            throw std::runtime_error("fstat failed: " + std::string(std::strerror(err)));
        }
        m_size = static_cast<size_t>(st.st_size);
        if (m_size == 0) {
            ::close(fd);
            return;
        }

        void *mapped = ::mmap(nullptr, m_size, PROT_READ, MAP_PRIVATE, fd, 0);
        const int mapErr = errno;
        ::close(fd);
        if (mapped == MAP_FAILED) {
            m_size = 0;
            throw std::runtime_error(
                "mmap failed for '" + fileName.string() + "': " + std::strerror(mapErr)
            );
        }
        m_view_file = mapped;
#endif
    }

    size_t MappedFile::size() const {
        return m_size;
    }

    std::span<const uint8_t> MappedFile::bytes() const {
        return {static_cast<const uint8_t *>(m_view_file), m_size};
    }

    MappedFile::~MappedFile() {
#ifdef _WIN32
        if (m_view_file) UnmapViewOfFile(m_view_file);
        if (m_mapping) CloseHandle(m_mapping);
        if (m_file_handle && m_file_handle != INVALID_HANDLE_VALUE)
            CloseHandle(m_file_handle);
#else
        if (m_view_file && m_size > 0) {
            ::munmap(m_view_file, m_size);
        }
#endif
    }
}
