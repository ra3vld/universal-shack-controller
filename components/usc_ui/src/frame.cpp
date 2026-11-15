// SPDX-License-Identifier: GPL-3.0-or-later
#include "usc/frame.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace usc {
namespace {
void word(std::vector<uint8_t> &out, uint16_t value) {
    out.push_back(value & 255);
    out.push_back(value >> 8);
}
void integer(std::vector<uint8_t> &out, uint32_t value) {
    word(out, value & 65535);
    word(out, value >> 16);
}
} // namespace
std::vector<uint8_t> encodeFrame(std::span<const uint16_t> pixels, unsigned width,
                                 unsigned height, uint32_t sequence, Millis sampledAt) {
    if (!width || !height || width > 65535 || height > 65535 ||
        pixels.size() != size_t(width) * height)
        return {};
    std::vector<uint8_t> out;
    out.reserve(20 + pixels.size() / 8);
    out.insert(out.end(), {'U', 'S', 'F', '1'});
    word(out, width);
    word(out, height);
    integer(out, sequence);
    integer(out, sampledAt);
    out.insert(out.end(), {1, 0, 0, 0});
    size_t i = 0;
    while (i < pixels.size()) {
        size_t run = 1;
        while (run < 32768 && i + run < pixels.size() && pixels[i + run] == pixels[i])
            ++run;
        if (run >= 3) {
            word(out, 0x8000 | (run - 1));
            word(out, pixels[i]);
            i += run;
        } else {
            size_t begin = i;
            i += run;
            while (i < pixels.size() && i - begin < 32768) {
                if (i + 2 < pixels.size() && pixels[i] == pixels[i + 1] &&
                    pixels[i] == pixels[i + 2])
                    break;
                ++i;
            }
            word(out, i - begin - 1);
            for (size_t p = begin; p < i; ++p)
                word(out, pixels[p]);
        }
    }
    if (out.size() >= 20 + pixels.size() * 2) {
        out.resize(20);
        out[16] = 0;
        for (auto pixel : pixels)
            word(out, pixel);
    }
    return out;
}
void blitFrame(std::span<const uint16_t> source, unsigned sourceWidth, unsigned sourceHeight,
               unsigned stride, std::span<uint16_t> destination, unsigned width, unsigned height,
               const Transform &t, std::span<unsigned> columns) {
    if (!sourceWidth || !sourceHeight || stride < sourceWidth || source.size() < size_t(stride) * sourceHeight ||
        destination.size() < size_t(width) * height || columns.size() < width ||
        t.sx <= 0 || t.sy <= 0)
        return;
    int left = std::max(0, int(std::ceil(t.content.x)));
    int right = std::min(int(width), int(std::ceil(t.content.x + t.content.w)));
    int top = std::max(0, int(std::ceil(t.content.y)));
    int bottom = std::min(int(height), int(std::ceil(t.content.y + t.content.h)));
    if (left >= right || top >= bottom)
        return;
    for (int x = left; x < right; ++x)
        columns[x] = std::clamp(int((x - t.content.x) / t.sx), 0, int(sourceWidth) - 1);
    bool contiguous = t.sx == 1 && columns[left] + unsigned(right - left) <= sourceWidth;
    for (int y = top; y < bottom; ++y) {
        unsigned sy = std::clamp(int((y - t.content.y) / t.sy), 0, int(sourceHeight) - 1);
        const auto *row = source.data() + sy * stride;
        auto *dest = destination.data() + y * width;
        if (contiguous)
            std::memcpy(dest + left, row + columns[left], size_t(right - left) * 2);
        else
            for (int x = left; x < right; ++x)
                dest[x] = row[columns[x]];
    }
}
} // namespace usc
