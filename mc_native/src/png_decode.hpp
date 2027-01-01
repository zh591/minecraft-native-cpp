#pragma once
// Pure C++ PNG -> RGBA8 decoder backed by zlib (zero Windows/GDI+ dependencies).
// Supports color types 0/2/3/4/6, bit depths 1/2/4/8/16, PLTE, tRNS, all 5 filters, and Adam7 interlacing.
#include <zlib.h>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace mc_png {

namespace detail {

inline uint32_t read_be32(const uint8_t* p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

inline uint8_t paeth_predictor(int a, int b, int c) {
    int p = a + b - c;
    int pa = std::abs(p - a);
    int pb = std::abs(p - b);
    int pc = std::abs(p - c);
    if (pa <= pb && pa <= pc) return (uint8_t)a;
    if (pb <= pc) return (uint8_t)b;
    return (uint8_t)c;
}

inline bool valid_ihdr(uint32_t w, uint32_t h, uint8_t depth, uint8_t ctype, uint8_t comp, uint8_t filt, uint8_t inter, int max_dim) {
    if (w == 0 || h == 0 || (int)w > max_dim || (int)h > max_dim) return false;
    if (comp != 0 || filt != 0 || inter > 1) return false;
    switch (ctype) {
        case 0: return depth == 1 || depth == 2 || depth == 4 || depth == 8 || depth == 16;
        case 2: return depth == 8 || depth == 16;
        case 3: return depth == 1 || depth == 2 || depth == 4 || depth == 8;
        case 4: return depth == 8 || depth == 16;
        case 6: return depth == 8 || depth == 16;
        default: return false;
    }
}

inline int channel_count(uint8_t ctype) {
    switch (ctype) {
        case 0: return 1;
        case 2: return 3;
        case 3: return 1;
        case 4: return 2;
        case 6: return 4;
        default: return 0;
    }
}

inline uint8_t read_sample_8(const uint8_t* row, uint32_t x, int ch, int channels, uint8_t depth) {
    if (depth == 8) {
        return row[(size_t)x * (size_t)channels + (size_t)ch];
    }
    if (depth == 16) {
        return row[((size_t)x * (size_t)channels + (size_t)ch) * 2];
    }
    // Packed 1/2/4-bit samples (grayscale or indexed)
    size_t bit_pos = (size_t)x * (size_t)depth;
    uint8_t byte = row[bit_pos >> 3];
    int shift = 8 - (int)depth - (int)(bit_pos & 7);
    uint8_t mask = (uint8_t)((1u << depth) - 1u);
    return (uint8_t)((byte >> shift) & mask);
}

inline uint8_t scale_gray_to_8(uint8_t v, uint8_t depth) {
    if (depth == 1) return v ? 255 : 0;
    if (depth == 2) return (uint8_t)(v * 85);
    if (depth == 4) return (uint8_t)(v * 17);
    return v;
}

inline bool unfilter_rows(const uint8_t* src, uint32_t w, uint32_t h, size_t bpp, size_t stride, std::vector<uint8_t>& out) {
    out.assign((size_t)h * stride, 0);
    for (uint32_t y = 0; y < h; y++) {
        uint8_t f = src[(size_t)y * (stride + 1)];
        if (f > 4) return false;
        const uint8_t* in_row = src + (size_t)y * (stride + 1) + 1;
        uint8_t* cur = out.data() + (size_t)y * stride;
        const uint8_t* prev = (y > 0) ? (out.data() + (size_t)(y - 1) * stride) : nullptr;
        for (size_t i = 0; i < stride; i++) {
            uint8_t x = in_row[i];
            int a = (i >= bpp) ? (int)cur[i - bpp] : 0;
            int b = prev ? (int)prev[i] : 0;
            int c = (prev && i >= bpp) ? (int)prev[i - bpp] : 0;
            switch (f) {
                case 0: cur[i] = x; break;
                case 1: cur[i] = (uint8_t)(x + a); break;
                case 2: cur[i] = (uint8_t)(x + b); break;
                case 3: cur[i] = (uint8_t)(x + ((a + b) >> 1)); break;
                case 4: cur[i] = (uint8_t)(x + paeth_predictor(a, b, c)); break;
            }
        }
    }
    return true;
}

inline void write_pixel_rgba(const uint8_t* row, uint32_t sx, uint8_t* dst,
                             uint8_t ctype, uint8_t depth, int channels,
                             const std::vector<uint8_t>& plte,
                             const std::vector<uint8_t>& trns,
                             bool has_trns_key, uint16_t tk_r, uint16_t tk_g, uint16_t tk_b) {
    if (ctype == 6) {
        dst[0] = read_sample_8(row, sx, 0, channels, depth);
        dst[1] = read_sample_8(row, sx, 1, channels, depth);
        dst[2] = read_sample_8(row, sx, 2, channels, depth);
        dst[3] = read_sample_8(row, sx, 3, channels, depth);
    } else if (ctype == 2) {
        dst[0] = read_sample_8(row, sx, 0, channels, depth);
        dst[1] = read_sample_8(row, sx, 1, channels, depth);
        dst[2] = read_sample_8(row, sx, 2, channels, depth);
        if (has_trns_key) {
            uint16_t r = (depth == 16) ? (((uint16_t)row[(size_t)sx * 6] << 8) | row[(size_t)sx * 6 + 1]) : dst[0];
            uint16_t g = (depth == 16) ? (((uint16_t)row[(size_t)sx * 6 + 2] << 8) | row[(size_t)sx * 6 + 3]) : dst[1];
            uint16_t b = (depth == 16) ? (((uint16_t)row[(size_t)sx * 6 + 4] << 8) | row[(size_t)sx * 6 + 5]) : dst[2];
            dst[3] = (r == tk_r && g == tk_g && b == tk_b) ? 0 : 255;
        } else {
            dst[3] = 255;
        }
    } else if (ctype == 3) {
        uint8_t idx = read_sample_8(row, sx, 0, 1, depth);
        size_t po = (size_t)idx * 3;
        if (po + 3 <= plte.size()) {
            dst[0] = plte[po + 0];
            dst[1] = plte[po + 1];
            dst[2] = plte[po + 2];
        } else {
            dst[0] = dst[1] = dst[2] = 0;
        }
        dst[3] = (idx < trns.size()) ? trns[idx] : 255;
    } else if (ctype == 0) {
        uint8_t raw = read_sample_8(row, sx, 0, 1, depth);
        uint8_t g8 = (depth < 8) ? scale_gray_to_8(raw, depth) : raw;
        dst[0] = dst[1] = dst[2] = g8;
        if (has_trns_key) {
            uint16_t gv = (depth == 16) ? (((uint16_t)row[(size_t)sx * 2] << 8) | row[(size_t)sx * 2 + 1]) : raw;
            dst[3] = (gv == tk_r) ? 0 : 255;
        } else {
            dst[3] = 255;
        }
    } else if (ctype == 4) {
        uint8_t g8 = read_sample_8(row, sx, 0, 2, depth);
        uint8_t a8 = read_sample_8(row, sx, 1, 2, depth);
        dst[0] = dst[1] = dst[2] = g8;
        dst[3] = a8;
    }
}

} // namespace detail

inline bool decode_rgba(const uint8_t* data, size_t len, int& out_w, int& out_h,
                        std::vector<uint8_t>& out_rgba, int max_dim = 2048) {
    out_w = out_h = 0;
    out_rgba.clear();
    static const uint8_t kSig[8] = {137, 80, 78, 71, 13, 10, 26, 10};
    if (!data || len < 8 + 12 + 13 || std::memcmp(data, kSig, 8) != 0) return false;

    bool got_ihdr = false;
    bool got_iend = false;
    uint32_t w = 0, h = 0;
    uint8_t depth = 0, ctype = 0, comp = 0, filt = 0, inter = 0;
    std::vector<uint8_t> plte;
    std::vector<uint8_t> trns;
    std::vector<uint8_t> idat;
    bool has_trns_key = false;
    uint16_t tk_r = 0, tk_g = 0, tk_b = 0;

    size_t pos = 8;
    while (pos + 12 <= len) {
        uint32_t clen = detail::read_be32(data + pos);
        const char* tag = (const char*)(data + pos + 4);
        pos += 8;
        if ((uint64_t)pos + (uint64_t)clen + 4 > (uint64_t)len) return false;
        const uint8_t* cdata = data + pos;

        if (std::memcmp(tag, "IHDR", 4) == 0) {
            if (clen != 13 || got_ihdr) return false;
            w = detail::read_be32(cdata + 0);
            h = detail::read_be32(cdata + 4);
            depth = cdata[8];
            ctype = cdata[9];
            comp = cdata[10];
            filt = cdata[11];
            inter = cdata[12];
            if (!detail::valid_ihdr(w, h, depth, ctype, comp, filt, inter, max_dim)) return false;
            got_ihdr = true;
        } else if (std::memcmp(tag, "PLTE", 4) == 0) {
            if (clen % 3 != 0 || clen > 768) return false;
            plte.assign(cdata, cdata + clen);
        } else if (std::memcmp(tag, "tRNS", 4) == 0) {
            if (ctype == 3) {
                trns.assign(cdata, cdata + std::min<uint32_t>(clen, 256));
            } else if (ctype == 0 && clen == 2) {
                has_trns_key = true;
                tk_r = (uint16_t)((cdata[0] << 8) | cdata[1]);
            } else if (ctype == 2 && clen == 6) {
                has_trns_key = true;
                tk_r = (uint16_t)((cdata[0] << 8) | cdata[1]);
                tk_g = (uint16_t)((cdata[2] << 8) | cdata[3]);
                tk_b = (uint16_t)((cdata[4] << 8) | cdata[5]);
            }
        } else if (std::memcmp(tag, "IDAT", 4) == 0) {
            if (!got_ihdr) return false;
            if (idat.size() + clen > 32u * 1024u * 1024u) return false;
            idat.insert(idat.end(), cdata, cdata + clen);
        } else if (std::memcmp(tag, "IEND", 4) == 0) {
            got_iend = true;
            break;
        }
        pos += clen + 4;
    }

    if (!got_ihdr || !got_iend || idat.empty()) return false;
    if (ctype == 3 && plte.empty()) return false;

    int channels = detail::channel_count(ctype);
    size_t bits_per_pixel = (size_t)channels * (size_t)depth;
    size_t bpp = std::max<size_t>(1, (bits_per_pixel + 7) / 8);

    // Compute exact expected decompressed byte count (guards against decompression bombs)
    static const int kX0[7] = {0, 4, 0, 2, 0, 1, 0};
    static const int kY0[7] = {0, 0, 4, 0, 2, 0, 1};
    static const int kDX[7] = {8, 8, 4, 4, 2, 2, 1};
    static const int kDY[7] = {8, 8, 8, 4, 4, 2, 2};

    size_t expected_raw = 0;
    if (inter == 0) {
        size_t stride = ((size_t)w * bits_per_pixel + 7) / 8;
        expected_raw = (stride + 1) * (size_t)h;
    } else {
        for (int p = 0; p < 7; p++) {
            uint32_t pw = (w > (uint32_t)kX0[p]) ? ((w - (uint32_t)kX0[p] + (uint32_t)kDX[p] - 1) / (uint32_t)kDX[p]) : 0;
            uint32_t ph = (h > (uint32_t)kY0[p]) ? ((h - (uint32_t)kY0[p] + (uint32_t)kDY[p] - 1) / (uint32_t)kDY[p]) : 0;
            if (pw == 0 || ph == 0) continue;
            size_t pstride = ((size_t)pw * bits_per_pixel + 7) / 8;
            expected_raw += (pstride + 1) * (size_t)ph;
        }
    }
    if (expected_raw == 0 || expected_raw > 64u * 1024u * 1024u) return false;

    std::vector<uint8_t> raw(expected_raw);
    z_stream zs{};
    zs.next_in = (Bytef*)idat.data();
    zs.avail_in = (uInt)idat.size();
    zs.next_out = raw.data();
    zs.avail_out = (uInt)raw.size();
    if (inflateInit(&zs) != Z_OK) return false;
    int zres = inflate(&zs, Z_FINISH);
    size_t got = (size_t)zs.total_out;
    inflateEnd(&zs);
    if (zres != Z_STREAM_END || got != expected_raw) return false;

    out_rgba.assign((size_t)w * (size_t)h * 4, 0);
    if (inter == 0) {
        size_t stride = ((size_t)w * bits_per_pixel + 7) / 8;
        std::vector<uint8_t> unfilt;
        if (!detail::unfilter_rows(raw.data(), w, h, bpp, stride, unfilt)) return false;
        for (uint32_t y = 0; y < h; y++) {
            const uint8_t* row = unfilt.data() + (size_t)y * stride;
            for (uint32_t x = 0; x < w; x++) {
                detail::write_pixel_rgba(row, x, out_rgba.data() + ((size_t)y * w + x) * 4,
                                         ctype, depth, channels, plte, trns, has_trns_key, tk_r, tk_g, tk_b);
            }
        }
    } else {
        size_t off = 0;
        std::vector<uint8_t> unfilt;
        for (int p = 0; p < 7; p++) {
            uint32_t pw = (w > (uint32_t)kX0[p]) ? ((w - (uint32_t)kX0[p] + (uint32_t)kDX[p] - 1) / (uint32_t)kDX[p]) : 0;
            uint32_t ph = (h > (uint32_t)kY0[p]) ? ((h - (uint32_t)kY0[p] + (uint32_t)kDY[p] - 1) / (uint32_t)kDY[p]) : 0;
            if (pw == 0 || ph == 0) continue;
            size_t pstride = ((size_t)pw * bits_per_pixel + 7) / 8;
            if (!detail::unfilter_rows(raw.data() + off, pw, ph, bpp, pstride, unfilt)) return false;
            off += (pstride + 1) * (size_t)ph;
            for (uint32_t py = 0; py < ph; py++) {
                const uint8_t* row = unfilt.data() + (size_t)py * pstride;
                uint32_t dy = (uint32_t)kY0[p] + py * (uint32_t)kDY[p];
                for (uint32_t px = 0; px < pw; px++) {
                    uint32_t dx = (uint32_t)kX0[p] + px * (uint32_t)kDX[p];
                    detail::write_pixel_rgba(row, px, out_rgba.data() + ((size_t)dy * w + dx) * 4,
                                             ctype, depth, channels, plte, trns, has_trns_key, tk_r, tk_g, tk_b);
                }
            }
        }
    }

    out_w = (int)w;
    out_h = (int)h;
    return true;
}

inline bool decode_rgba(const std::vector<uint8_t>& png, int& out_w, int& out_h,
                        std::vector<uint8_t>& out_rgba, int max_dim = 2048) {
    return decode_rgba(png.data(), png.size(), out_w, out_h, out_rgba, max_dim);
}

inline bool decode_rgba(const std::string& png, int& out_w, int& out_h,
                        std::vector<uint8_t>& out_rgba, int max_dim = 2048) {
    return decode_rgba((const uint8_t*)png.data(), png.size(), out_w, out_h, out_rgba, max_dim);
}

} // namespace mc_png
