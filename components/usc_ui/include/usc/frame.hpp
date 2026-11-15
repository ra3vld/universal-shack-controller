// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "usc/layout.hpp"
#include <span>

namespace usc {
// USF1: LE width/height, sequence, sample time, codec byte + 3 reserved bytes.
// USF1: размеры LE, номер, время кадра, кодек и 3 резервных байта.
std::vector<uint8_t> encodeFrame(std::span<const uint16_t>, unsigned width, unsigned height,
                                 uint32_t sequence, Millis sampledAt);

// Same inverse transform as hit testing; only one division per row/column.
// Обратное преобразование касаний: одно деление на строку/столбец.
void blitFrame(std::span<const uint16_t> source, unsigned sourceWidth, unsigned sourceHeight,
               unsigned sourceStride, std::span<uint16_t> destination, unsigned width,
               unsigned height, const Transform &, std::span<unsigned> columns);
} // namespace usc
