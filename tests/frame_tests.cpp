// SPDX-License-Identifier: GPL-3.0-or-later
#include "usc/frame.hpp"
#include <algorithm>
#include <cassert>
#include <iostream>
#include <random>
using namespace usc;
static std::vector<uint16_t> decode(const std::vector<uint8_t> &packet, const std::vector<uint16_t> &base = {}) {
    assert(packet.size() >= 20 && packet[0] == 'U' && packet[3] == '1');
    auto word = [&](size_t i) { return unsigned(packet.at(i)) | unsigned(packet.at(i + 1)) << 8; };
    bool delta = packet[16] == 2;
    size_t count = word(4) * word(6), i = delta ? 24 : 20;
    std::vector<uint16_t> out;
    while (i < packet.size()) {
        unsigned tag = word(i); i += 2;
        if (!packet[16]) out.push_back(tag);
        else if (tag & 32768) {
            out.insert(out.end(), (tag & 32767) + 1, word(i)); i += 2;
        } else for (unsigned n = 0; n <= tag; ++n) {
            out.push_back(word(i)); i += 2;
        }
    }
    assert(out.size() == count);
    if (delta) {
        assert(base.size() == count);
        for (size_t n = 0; n < count; ++n) out[n] ^= base[n];
    }
    return out;
}
int main() {
    std::mt19937 random(7);
    for (unsigned size : {1, 2, 3, 32767, 32768, 32769, 65536, 384000}) {
        std::vector<uint16_t> pixels(size);
        for (unsigned pattern = 0; pattern < 4; ++pattern) {
            for (unsigned i = 0; i < size; ++i)
                pixels[i] = pattern == 0 ? 42 : pattern == 1 ? i / 77 : pattern == 2 ? i % 2 : random();
            auto packet = encodeFrame(pixels, size % 800 == 0 ? 800 : 1,
                                      size % 800 == 0 ? size / 800 : size, 0xffffffff, 123);
            if (size > 65535 && size % 800 != 0) { assert(packet.empty()); continue; }
            assert(packet.size() <= 20 + pixels.size() * 2);
            assert(packet[8] == 255 && packet[11] == 255 && packet[12] == 123);
            assert(decode(packet) == pixels);
        }
    }
    {
        FrameStream stream;
        std::vector<uint16_t> pixels(800 * 480, 17);
        auto key = stream.publish(pixels, 800, 480, 10, 1);
        assert(key->baseSequence == 10 && decode(*key->packet(0)) == pixels);
        auto baseline = decode(*key->key);
        auto still = stream.publish(pixels, 800, 480, 11, 40, key->pixels, true);
        assert(still->pixels == key->pixels);
        assert(still->delta->size() == 72 && decode(*still->packet(10), baseline) == pixels);
        pixels[18] = 0xffff;
        auto skipped = stream.publish(pixels, 800, 480, 12, 80);
        (void)skipped;
        pixels[799] = 99;
        auto latest = stream.publish(pixels, 800, 480, 13, 120);
        assert(latest->baseSequence == 10);
        assert(decode(*latest->packet(10), baseline) == pixels); // skip sequence 12
        assert(latest->packet(999) == latest->key); // recover a missing/wrong base
        auto retimed = stream.publish(pixels, 800, 480, 14, 800, latest->pixels, true);
        assert(retimed->pixels == latest->pixels);
        assert(decode(*retimed->packet(10), baseline) == pixels);
        auto beforeRefresh = stream.publish(pixels, 800, 480, 14, 1000);
        assert(beforeRefresh->baseSequence == 10);
        auto unchanged = stream.publish(pixels, 800, 480, 15, 1001, retimed->pixels, true);
        assert(unchanged->baseSequence == 10 && decode(*unchanged->delta, baseline) == pixels);
        auto refreshed = stream.publish(pixels, 800, 480, 15, 1001);
        assert(refreshed->baseSequence == 15 && refreshed->packet(10) == refreshed->key);
        assert(decode(*refreshed->packet(10)) == pixels);
    }
    std::vector<uint16_t> source(480 * 480);
    for (unsigned i = 0; i < source.size(); ++i) source[i] = random();
    for (unsigned trial = 0; trial < 80; ++trial) {
        unsigned width = 800, height = 480;
        std::vector<uint16_t> actual(width * height, 13), expected = actual;
        std::vector<unsigned> columns(width);
        Transform t;
        t.sx = trial % 3 == 0 ? 1 : .25 + (random() % 200) / 100.;
        t.sy = trial % 3 == 0 ? 1 : .25 + (random() % 200) / 100.;
        t.content = {double(int(random() % 500) - 250) + .2,
                     double(int(random() % 300) - 150) + .7, 320 * t.sx, 160 * t.sy};
        int left = std::max(0, int(std::ceil(t.content.x))), right = std::min(int(width), int(std::ceil(t.content.x + t.content.w)));
        int top = std::max(0, int(std::ceil(t.content.y))), bottom = std::min(int(height), int(std::ceil(t.content.y + t.content.h)));
        for (int y = top; y < bottom; ++y) for (int x = left; x < right; ++x) {
            auto p = t.toLocal({double(x), double(y)});
            auto sx = std::clamp(int(p.x), 0, 319), sy = std::clamp(int(p.y), 0, 159);
            expected[y * width + x] = source[sy * 480 + sx];
        }
        blitFrame(source, 320, 160, 480, actual, width, height, t, columns);
        assert(actual == expected);
    }
    std::cout << "Lossless frames, raw fallback and transformed/clipped pixel equivalence passed\n";
}
