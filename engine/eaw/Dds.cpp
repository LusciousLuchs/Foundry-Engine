#include "eaw/Dds.hpp"
#include "eaw/Common.hpp"
#include <algorithm>

namespace foundry::eaw {

namespace {
constexpr uint32_t fourcc(char a, char b, char c, char d) { return uint32_t(uint8_t(a)) | uint32_t(uint8_t(b)) << 8 | uint32_t(uint8_t(c)) << 16 | uint32_t(uint8_t(d)) << 24; }
constexpr uint32_t DDPF_ALPHAPIXELS = 0x1, DDPF_ALPHA = 0x2, DDPF_FOURCC = 0x4, DDPF_RGB = 0x40, DDPF_LUMINANCE = 0x20000;
constexpr uint32_t DDSCAPS2_CUBEMAP = 0x200;

void rgb565(uint16_t c, uint8_t* o) {
    uint8_t r = (c >> 11) & 31, g = (c >> 5) & 63, b = c & 31;
    o[0] = uint8_t((r << 3) | (r >> 2)); o[1] = uint8_t((g << 2) | (g >> 4)); o[2] = uint8_t((b << 3) | (b >> 2));
}

// Extract a channel given a bit mask, scaled to 8 bits.
uint8_t channel(uint32_t px, uint32_t mask) {
    if (!mask) return 0;
    int shift = 0; while (!((mask >> shift) & 1)) ++shift;
    uint32_t bits = 0; while (shift + bits < 32 && ((mask >> (shift + bits)) & 1)) ++bits;
    uint32_t v = (px & mask) >> shift, maxv = (bits >= 32) ? 0xFFFFFFFFu : ((1u << bits) - 1);
    return uint8_t((uint64_t(v) * 255 + maxv / 2) / maxv);
}
}  // namespace

void decodeBC1(const uint8_t* b, uint8_t* out, bool allowAlpha) {
    uint16_t c0 = uint16_t(b[0] | b[1] << 8), c1 = uint16_t(b[2] | b[3] << 8);
    uint8_t pal[4][4];
    rgb565(c0, pal[0]); rgb565(c1, pal[1]);
    pal[0][3] = pal[1][3] = 255;
    if (c0 > c1 || !allowAlpha) {
        for (int k = 0; k < 3; ++k) { pal[2][k] = uint8_t((2 * pal[0][k] + pal[1][k] + 1) / 3); pal[3][k] = uint8_t((pal[0][k] + 2 * pal[1][k] + 1) / 3); }
        pal[2][3] = pal[3][3] = 255;
    } else {
        for (int k = 0; k < 3; ++k) { pal[2][k] = uint8_t((pal[0][k] + pal[1][k]) / 2); pal[3][k] = 0; }
        pal[2][3] = 255; pal[3][3] = 0;
    }
    uint32_t idx = uint32_t(b[4] | b[5] << 8 | b[6] << 16 | uint32_t(b[7]) << 24);
    for (int i = 0; i < 16; ++i) std::copy_n(pal[(idx >> (2 * i)) & 3], 4, out + i * 4);
}

void decodeBC2(const uint8_t* b, uint8_t* out) {
    decodeBC1(b + 8, out, false);
    for (int i = 0; i < 16; ++i) {
        uint8_t a = (b[i / 2] >> ((i & 1) * 4)) & 0xF;
        out[i * 4 + 3] = uint8_t(a * 17);
    }
}

void decodeBC3(const uint8_t* b, uint8_t* out) {
    decodeBC1(b + 8, out, false);
    uint8_t a[8] = {b[0], b[1]};
    if (a[0] > a[1]) for (int i = 1; i < 7; ++i) a[i + 1] = uint8_t(((7 - i) * a[0] + i * a[1] + 3) / 7);
    else { for (int i = 1; i < 5; ++i) a[i + 1] = uint8_t(((5 - i) * a[0] + i * a[1] + 2) / 5); a[6] = 0; a[7] = 255; }
    uint64_t bits = 0;
    for (int i = 0; i < 6; ++i) bits |= uint64_t(b[2 + i]) << (8 * i);
    for (int i = 0; i < 16; ++i) out[i * 4 + 3] = a[(bits >> (3 * i)) & 7];
}

bool parseDds(const std::vector<uint8_t>& bytes, DdsImage& img, std::string* error) {
    auto fail = [&](const char* m) { if (error) *error = m; return false; };
    Reader r(bytes.data(), bytes.size());
    if (r.u32() != fourcc('D', 'D', 'S', ' ')) return fail("not a DDS file");
    uint32_t hsize = r.u32(), flags = r.u32(), height = r.u32(), width = r.u32();
    (void)flags;
    r.u32(); r.u32();   // pitch, depth
    uint32_t mips = r.u32();
    r.skip(44);
    uint32_t pfSize = r.u32(), pfFlags = r.u32(), four = r.u32(), bitCount = r.u32();
    uint32_t rm = r.u32(), gm = r.u32(), bm = r.u32(), am = r.u32();
    r.u32();            // caps
    uint32_t caps2 = r.u32();
    r.skip(12);
    if (!r.ok || hsize != 124 || pfSize != 32) return fail("bad DDS header");
    if (width == 0 || height == 0 || width > 16384 || height > 16384) return fail("bad DDS dimensions");
    img = {};
    img.width = int(width); img.height = int(height);
    img.mipCount = int(std::max(1u, mips));
    img.cubemap = (caps2 & DDSCAPS2_CUBEMAP) != 0;

    int blockBytes = 0;
    if (pfFlags & DDPF_FOURCC) {
        if (four == fourcc('D', 'X', 'T', '1')) { img.format = DdsFormat::BC1; blockBytes = 8; }
        else if (four == fourcc('D', 'X', 'T', '2') || four == fourcc('D', 'X', 'T', '3')) { img.format = DdsFormat::BC2; blockBytes = 16; }
        else if (four == fourcc('D', 'X', 'T', '4') || four == fourcc('D', 'X', 'T', '5')) { img.format = DdsFormat::BC3; blockBytes = 16; }
        else return fail("unsupported DDS FourCC");
    } else if (pfFlags & (DDPF_RGB | DDPF_LUMINANCE | DDPF_ALPHA)) {
        if (bitCount != 8 && bitCount != 16 && bitCount != 24 && bitCount != 32) return fail("unsupported DDS bit depth");
        img.format = DdsFormat::RGBA8;
    } else return fail("unsupported DDS pixel format");

    // Cubemaps: only the first face is kept (the faces follow each other with full mip chains).
    int w = img.width, h = img.height;
    for (int m = 0; m < img.mipCount; ++m) {
        if (img.format == DdsFormat::RGBA8) {
            size_t bpp = bitCount / 8, n = size_t(w) * h;
            const uint8_t* src = r.bytes(n * bpp);
            if (!src) break;
            std::vector<uint8_t> px(n * 4);
            bool hasAlpha = (pfFlags & (DDPF_ALPHAPIXELS | DDPF_ALPHA)) && am;
            for (size_t i = 0; i < n; ++i) {
                uint32_t v = 0;
                for (size_t k = 0; k < bpp; ++k) v |= uint32_t(src[i * bpp + k]) << (8 * k);
                uint8_t* o = &px[i * 4];
                if (pfFlags & DDPF_LUMINANCE) { o[0] = o[1] = o[2] = channel(v, rm); }
                else if (pfFlags & DDPF_ALPHA && !(pfFlags & DDPF_RGB)) { o[0] = o[1] = o[2] = 255; }
                else { o[0] = channel(v, rm); o[1] = channel(v, gm); o[2] = channel(v, bm); }
                o[3] = hasAlpha ? channel(v, am) : 255;
            }
            img.mips.push_back(std::move(px));
        } else {
            size_t n = size_t((w + 3) / 4) * ((h + 3) / 4) * blockBytes;
            const uint8_t* src = r.bytes(n);
            if (!src) break;
            img.mips.emplace_back(src, src + n);
        }
        w = std::max(1, w / 2); h = std::max(1, h / 2);
    }
    if (img.mips.empty()) return fail("DDS file is truncated");
    img.mipCount = int(img.mips.size());   // tolerate files whose header claims more mips than stored
    return true;
}

std::vector<uint8_t> ddsToRgba8(const DdsImage& img, int mip) {
    if (mip < 0 || mip >= int(img.mips.size())) return {};
    int w = std::max(1, img.width >> mip), h = std::max(1, img.height >> mip);
    if (img.format == DdsFormat::RGBA8) return img.mips[size_t(mip)];
    std::vector<uint8_t> out(size_t(w) * h * 4);
    const uint8_t* src = img.mips[size_t(mip)].data();
    int bw = (w + 3) / 4, bh = (h + 3) / 4, bb = img.format == DdsFormat::BC1 ? 8 : 16;
    uint8_t block[64];
    for (int by = 0; by < bh; ++by)
        for (int bx = 0; bx < bw; ++bx) {
            const uint8_t* b = src + (size_t(by) * bw + bx) * bb;
            if (img.format == DdsFormat::BC1) decodeBC1(b, block);
            else if (img.format == DdsFormat::BC2) decodeBC2(b, block);
            else decodeBC3(b, block);
            for (int y = 0; y < 4; ++y)
                for (int x = 0; x < 4; ++x) {
                    int px = bx * 4 + x, py = by * 4 + y;
                    if (px < w && py < h) std::copy_n(block + (y * 4 + x) * 4, 4, &out[(size_t(py) * w + px) * 4]);
                }
        }
    return out;
}

}  // namespace foundry::eaw
