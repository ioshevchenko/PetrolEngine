#include "MappedFile.h"
#include <windows.h>

namespace core::package {
    MappedFile::MappedFile(const std::filesystem::path &fileName) {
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
    }

    size_t MappedFile::size() const {
        return m_size;
    }

    std::span<const uint8_t> MappedFile::bytes() const {
        return {static_cast<const uint8_t *>(m_view_file), m_size};
    }

    MappedFile::~MappedFile() {
        if (m_view_file) UnmapViewOfFile(m_view_file);
        if (m_mapping) CloseHandle(m_mapping);
        if (m_file_handle && m_file_handle != INVALID_HANDLE_VALUE)
            CloseHandle(m_file_handle);
    }
}
