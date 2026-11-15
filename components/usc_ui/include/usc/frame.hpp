// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "usc/layout.hpp"
#include <span>
#include <memory>

namespace usc {
// USF1: LE width/height, sequence, sample time, codec byte + 3 reserved bytes;
// XOR deltas append the base sequence. / Дельты XOR добавляют номер опорного кадра.
std::vector<uint8_t> encodeFrame(std::span<const uint16_t>, unsigned width, unsigned height,
                                 uint32_t sequence, Millis sampledAt);
std::vector<uint8_t> encodeFrameDelta(std::span<const uint16_t>, std::span<const uint16_t> base,
                                    unsigned width, unsigned height, uint32_t sequence,
                                    Millis sampledAt, uint32_t baseSequence);
using FrameBytes = std::shared_ptr<const std::vector<uint8_t>>;
struct PublishedFrame {
    FrameBytes key, delta;
    std::shared_ptr<const std::vector<uint16_t>> pixels;
    uint32_t revision = 0;
    unsigned width = 0, height = 0;
    uint32_t sequence = 0, baseSequence = 0;
    Millis sampledAt = 0;
    FrameBytes packet(uint32_t base) const { return base == baseSequence ? delta : key; }
};
// Deltas use one fixed keyframe: skipped replies never corrupt the next image.
// Дельты привязаны к опорному кадру: пропущенный ответ не повреждает изображение.
class FrameStream {
    std::vector<uint16_t> baseline_;
    std::vector<uint8_t> scratch_;
    FrameBytes key_;
    unsigned width_ = 0, height_ = 0;
    uint32_t baseSequence_ = 0;
    Millis keyAt_ = 0;
    bool baselineCurrent_ = false;
    std::shared_ptr<const PublishedFrame> last_;
  public:
    std::shared_ptr<const PublishedFrame> publish(std::span<const uint16_t>, unsigned width,
        unsigned height, uint32_t sequence, Millis sampledAt,
        std::shared_ptr<const std::vector<uint16_t>> owned = {}, bool sameImage = false);
};

// Same inverse transform as hit testing; only one division per row/column.
// Обратное преобразование касаний: одно деление на строку/столбец.
void blitFrame(std::span<const uint16_t> source, unsigned sourceWidth, unsigned sourceHeight,
               unsigned sourceStride, std::span<uint16_t> destination, unsigned width,
               unsigned height, const Transform &, std::span<unsigned> columns);
} // namespace usc
