#include "DDSParser.hpp"

#include "other/BinaryReader.hpp"

namespace render {
    std::optional<DDSData> parseDDS(std::span<const uint8_t> data) {
        const auto ddsHeader = core::package::read_at<DDSHeader>(data, 0);
        if (ddsHeader.magic != 0x20534444) {
            return std::nullopt;
        }

        return DDSData {
            ddsHeader.width,
            ddsHeader.height,
            ddsHeader.mipMapCount,
            ddsHeader.pixelFormat,
            data.data() + sizeof(DDSHeader),
            data.size() - sizeof(DDSHeader)
        };
    }
}
