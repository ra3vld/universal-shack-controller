// SPDX-License-Identifier: GPL-3.0-or-later
#include "usc/frame.hpp"
#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>

namespace usc {
namespace {
void word(uint8_t *&out, uint16_t value) {
    *out++ = value & 255;
    *out++ = value >> 8;
}
void integer(uint8_t *&out, uint32_t value) {
    word(out, value & 65535);
    word(out, value >> 16);
}
template<bool delta>
std::vector<uint8_t> encode(std::span<const uint16_t> pixels, std::span<const uint16_t> base,
                           unsigned width, unsigned height, uint32_t sequence, Millis sampledAt,
                           uint32_t baseSequence = 0, std::vector<uint8_t> *workspace = nullptr) {
    if (!width || !height || width > 65535 || height > 65535 ||
        pixels.size() != size_t(width) * height || (delta && base.size() != pixels.size()))
        return {};
    const auto pixel = [&](size_t i) -> uint16_t {
        if constexpr (delta) return pixels[i] ^ base[i];
        else return pixels[i];
    };
    constexpr size_t header = delta ? 24 : 20;
    // One allocation, direct sequential writes; avoid per-byte vector growth in PSRAM.
    // Одно выделение и последовательная запись без роста вектора по байтам в PSRAM.
    std::vector<uint8_t> local;
    auto &out = workspace ? *workspace : local;
    out.resize(header + pixels.size() * 2 + (pixels.size() / 32768 + 1) * 2);
    auto *write = out.data();
    *write++ = 'U'; *write++ = 'S'; *write++ = 'F'; *write++ = '1';
    word(write, width);
    word(write, height);
    integer(write, sequence);
    integer(write, sampledAt);
    *write++ = delta ? 2 : 1;
    *write++ = 0; *write++ = 0; *write++ = 0;
    if constexpr (delta) integer(write, baseSequence);
    size_t i = 0;
    while (i < pixels.size()) {
        size_t run = 1;
        const auto value = pixel(i);
        const auto limit = std::min(size_t(32768), pixels.size() - i);
        while (run < limit) {
            // Compare unchanged spans using the word-wide libc implementation.
            // Неизменённые блоки сравниваются libc машинными словами вместо пикселей.
            if constexpr (delta) {
                if (!value && limit - run >= 128 &&
                    !std::memcmp(pixels.data() + i + run, base.data() + i + run, 128 * 2)) {
                    run += 128;
                    continue;
                }
            } else {
                if (run >= 128 && limit - run >= 128 &&
                    !std::memcmp(pixels.data() + i + run, pixels.data() + i, 128 * 2)) {
                    run += 128;
                    continue;
                }
            }
            if (pixel(i + run) != value) break;
            ++run;
        }
        if (run >= 3) {
            word(write, 0x8000 | (run - 1));
            word(write, pixel(i));
            i += run;
        } else {
            size_t begin = i;
            i += run;
            while (i < pixels.size() && i - begin < 32768) {
                if (i + 2 < pixels.size() && pixel(i) == pixel(i + 1) &&
                    pixel(i) == pixel(i + 2))
                    break;
                ++i;
            }
            word(write, i - begin - 1);
            for (size_t p = begin; p < i; ++p)
                word(write, pixel(p));
        }
    }
    size_t size = write - out.data();
    if (!delta && size >= 20 + pixels.size() * 2) {
        out[16] = 0;
        write = out.data() + 20;
        if constexpr (std::endian::native == std::endian::little)
            std::memcpy(write, pixels.data(), pixels.size() * 2);
        else for (auto pixel : pixels)
            word(write, pixel);
        size = 20 + pixels.size() * 2;
    }
    if (workspace) return {out.begin(), out.begin() + size};
    out.resize(size);
    return local;
}
} // namespace
std::vector<uint8_t> encodeFrame(std::span<const uint16_t> pixels, unsigned width,
                                 unsigned height, uint32_t sequence, Millis sampledAt) {
    return encode<false>(pixels, {}, width, height, sequence, sampledAt);
}
std::vector<uint8_t> encodeFrameDelta(std::span<const uint16_t> pixels,
                                     std::span<const uint16_t> base, unsigned width,
                                     unsigned height, uint32_t sequence, Millis sampledAt,
                                     uint32_t baseSequence) {
    return encode<true>(pixels, base, width, height, sequence, sampledAt, baseSequence);
}
std::shared_ptr<const PublishedFrame> FrameStream::publish(std::span<const uint16_t> pixels,
                unsigned width, unsigned height, uint32_t sequence, Millis sampledAt,
                std::shared_ptr<const std::vector<uint16_t>> owned, bool sameImage) {
    if (!width || !height || width > 65535 || height > 65535 || pixels.size() != size_t(width) * height)
        return {};
    auto frame = std::make_shared<PublishedFrame>();
    frame->width = width; frame->height = height;
    frame->sequence = sequence; frame->sampledAt = sampledAt;
    const auto retime = [&](const FrameBytes &bytes) -> FrameBytes {
        auto copy = std::make_shared<std::vector<uint8_t>>(*bytes);
        auto *write = copy->data() + 8;
        integer(write, sequence); integer(write, sampledAt);
        return copy;
    };
    if (sameImage && last_ && width == width_ && height == height_) {
        if ((*last_->delta)[16] == 2) frame->delta = retime(last_->delta);
        else {
            auto zero = std::make_shared<std::vector<uint8_t>>(24 + ((pixels.size() + 32767) / 32768) * 4);
            auto *write = zero->data();
            *write++ = 'U'; *write++ = 'S'; *write++ = 'F'; *write++ = '1';
            word(write, width); word(write, height); integer(write, sequence); integer(write, sampledAt);
            *write++ = 2; write += 3; integer(write, baseSequence_);
            for (size_t left = pixels.size(); left;) {
                size_t count = std::min(left, size_t(32768));
                word(write, 0x8000 | (count - 1)); word(write, 0); left -= count;
            }
            frame->delta = zero;
        }
        frame->key = key_; frame->baseSequence = baseSequence_; frame->pixels = last_->pixels;
        last_ = frame;
        return frame;
    }
    std::vector<uint8_t> delta;
    bool reset = !key_ || width != width_ || height != height_ || elapsed(sampledAt, keyAt_, 1000);
    if (!reset) {
        delta = encode<true>(pixels, baseline_, width, height, sequence, sampledAt, baseSequence_, &scratch_);
        reset = delta.size() > key_->size() + 4096;
    }
    if (reset) {
        baseline_.assign(pixels.begin(), pixels.end());
        key_ = std::make_shared<const std::vector<uint8_t>>(encodeFrame(pixels, width, height, sequence, sampledAt));
        width_ = width; height_ = height; baseSequence_ = sequence; keyAt_ = sampledAt;
        frame->delta = key_;
    } else frame->delta = std::make_shared<const std::vector<uint8_t>>(std::move(delta));
    baselineCurrent_ = reset;
    frame->key = key_; frame->baseSequence = baseSequence_;
    frame->pixels = owned ? std::move(owned) : std::make_shared<const std::vector<uint16_t>>(pixels.begin(), pixels.end());
    last_ = frame;
    return frame;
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
