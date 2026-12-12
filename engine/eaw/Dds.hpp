#pragma once
// DDS textures as the game ships them (Data\Art\Textures\*.dds): DXT1/DXT3/DXT5 block-compressed, plus the
// common uncompressed layouts (A8R8G8B8, X8R8G8B8, R8G8B8, R5G6B5, A1R5G5B5, A4R4G4B4, L8, A8L8, A8).
// Models reference "<name>.tga"; the game loads "<name>.dds" when it exists, and so does the viewer.
#include <cstdint>
#include <string>
#include <vector>

namespace foundry::eaw {

enum class DdsFormat { Unknown, BC1, BC2, BC3, RGBA8 };

struct DdsImage {
    int width = 0, height = 0, mipCount = 0;
    DdsFormat format = DdsFormat::Unknown;   // BC formats keep their blocks (for direct GPU upload); others become RGBA8
    std::vector<std::vector<uint8_t>> mips;  // mip 0 first
    bool cubemap = false;
};

bool parseDds(const std::vector<uint8_t>& bytes, DdsImage& out, std::string* error = nullptr);
// Decodes one mip level to tightly packed RGBA8 (width*height*4 bytes).
std::vector<uint8_t> ddsToRgba8(const DdsImage& img, int mip = 0);
// Block decoders (one 4x4 block -> 16 RGBA8 pixels, row-major).
void decodeBC1(const uint8_t* block, uint8_t* rgba16, bool allowAlpha = true);
void decodeBC2(const uint8_t* block, uint8_t* rgba16);
void decodeBC3(const uint8_t* block, uint8_t* rgba16);

}  // namespace foundry::eaw
