#include "usc/drivers.hpp"
#include <algorithm>
namespace usc {
bool MagneticAngle::read(unsigned channel,double &value) {
    if(channel)return false;
    uint8_t data[2]{};
    if(mt_) {
        if(!bus_.readRegister(desc_.address,0x03,{data,1}) || !bus_.readRegister(desc_.address,0x04,{data+1,1}))return false;
        value=((unsigned(data[0])<<6)|(data[1]>>2))/16383.;
    } else {
        uint8_t status=0;
        if(!bus_.readRegister(desc_.address,0x0b,{&status,1}) || (status&0x38)!=0x20 ||
           !bus_.readRegister(desc_.address,0x0c,data) || (data[0]&0xf0))return false;
        value=((unsigned(data[0])<<8)|data[1])/4095.;
    }
    return true;
}
Pcf8575::Pcf8575(std::string id, PeripheralBus &bus, unsigned address, uint16_t outputs,
                 uint16_t safe)
    : desc_{std::move(id), "pcf8575", "", address, 16, DigitalRead | DigitalWrite, 0}, bus_(bus),
      outputs_(outputs), safe_(safe | ~outputs), value_(safe_) {}
bool Pcf8575::write(unsigned ch, double v) {
    if (ch >= 16 || !(outputs_ & (1u << ch)) || (v != 0 && v != 1))
        return false;
    value_ = v ? value_ | (1u << ch) : value_ & ~(1u << ch);
    dirty_ = true;
    return true;
}
bool Pcf8575::read(unsigned ch, double &v) {
    if (ch >= 16 || (outputs_ & (1u << ch)))
        return false;
    std::array<uint8_t, 2> b{};
    if (!bus_.receive(desc_.address, b))
        return false;
    v = ((uint16_t(b[0]) | (uint16_t(b[1]) << 8)) >> ch) & 1;
    return true;
}
bool Pcf8575::flush() {
    if (!dirty_)
        return true;
    std::array<uint8_t, 2> b{uint8_t(value_), uint8_t(value_ >> 8)};
    if (!bus_.transmit(desc_.address, b))
        return false;
    dirty_ = false;
    return true;
}
void Pcf8575::safe() {
    value_ = safe_;
    dirty_ = true;
    flush();
}
Pca9685::Pca9685(std::string id, PeripheralBus &bus, unsigned address, unsigned frequency,
                 std::array<double, 16> safe)
    : desc_{std::move(id), "pca9685", "", address, 16, DigitalWrite | Pwm, frequency}, bus_(bus),
      values_(safe), safe_(safe) {}
bool Pca9685::start() {
    if (desc_.frequency < 24 || desc_.frequency > 1526)
        return false;
    const auto prescale =
        uint8_t(std::clamp(std::lround(25000000. / 4096 / desc_.frequency) - 1, 3l, 255l));
    if (!bus_.transmit(desc_.address, std::array<uint8_t, 2>{0x00, 0x30}) ||
        !bus_.transmit(desc_.address, std::array<uint8_t, 2>{0xfe, prescale}) ||
        !bus_.transmit(desc_.address, std::array<uint8_t, 2>{0x01, 0x04}) ||
        !bus_.transmit(desc_.address, std::array<uint8_t, 2>{0x00, 0x20}))
        return false;
    initialized_ = true;
    return flush();
}
bool Pca9685::write(unsigned ch, double value) {
    if (ch >= 16 || !std::isfinite(value) || value < 0 || value > 1)
        return false;
    values_[ch] = value;
    dirty_ = true;
    return true;
}
bool Pca9685::flush() {
    if (!initialized_)
        return false;
    if (!dirty_)
        return true;
    std::array<uint8_t, 65> b{};
    b[0] = 6;
    for (unsigned i = 0; i < 16; ++i) {
        unsigned off = unsigned(std::lround(values_[i] * 4095));
        b[1 + i * 4 + 1] = values_[i] == 1 ? 0x10 : 0;
        b[1 + i * 4 + 2] = uint8_t(off);
        b[1 + i * 4 + 3] = values_[i] == 0 ? 0x10 : uint8_t(off >> 8);
    }
    if (!bus_.transmit(desc_.address, b))
        return false;
    dirty_ = false;
    return true;
}
void Pca9685::safe() {
    values_ = safe_;
    dirty_ = true;
    flush();
}
Shift595::Shift595(std::string id, DigitalPins &pins, unsigned data, unsigned clock, unsigned latch,
                   unsigned oe, std::vector<bool> safe)
    : desc_{std::move(id), "74hc595", "", 0, unsigned(safe.size()), DigitalWrite, 0}, pins_(pins),
      data_(data), clock_(clock), latch_(latch), oe_(oe), values_(safe), safe_(std::move(safe)) {}
bool Shift595::start() {
    if (values_.empty() || values_.size() > 128 || values_.size() % 8)
        return false;
    if (!pins_.output(oe_, true) || !pins_.output(latch_, false) || !pins_.output(clock_, false) ||
        !pins_.output(data_, false))
        return false;
    ready_ = true;
    return flush();
}
bool Shift595::write(unsigned ch, double v) {
    if (ch >= values_.size() || (v != 0 && v != 1))
        return false;
    values_[ch] = v;
    dirty_ = true;
    return true;
}
bool Shift595::flush() {
    if (!ready_)
        return false;
    if (!dirty_)
        return true;
    if (!pins_.write(latch_, false))
        return false;
    // Q0 is bit 0 of the nearest chip. Shift furthest/highest bit first.
    for (size_t n = values_.size(); n; --n)
        if (!pins_.write(clock_, false) || !pins_.write(data_, values_[n - 1]) ||
            !pins_.write(clock_, true)) {
            pins_.write(oe_, true);
            return false;
        }
    if (!pins_.write(clock_, false) || !pins_.write(latch_, true) || !pins_.write(oe_, false))
        return false;
    dirty_ = false;
    return true;
}
void Shift595::safe() {
    values_ = safe_;
    dirty_ = true;
    if (!flush())
        pins_.write(oe_, true);
}
Gpio::Gpio(std::string id, DigitalPins &pins, std::vector<unsigned> mapping,
           std::vector<bool> outputs, std::vector<bool> safe, std::vector<bool> pullups)
    : desc_{std::move(id),
            "gpio",
            "",
            0,
            unsigned(mapping.size()),
            DigitalRead | DigitalWrite | ImmediateStop,
            0},
      pins_(pins), mapping_(std::move(mapping)), outputs_(std::move(outputs)),
      safe_(std::move(safe)), pullups_(std::move(pullups)) {}
bool Gpio::start() {
    if (outputs_.size() != mapping_.size() || safe_.size() != mapping_.size())
        return false;
    for (unsigned i = 0; i < mapping_.size(); ++i)
        if (!(outputs_[i] ? pins_.output(mapping_[i], safe_[i])
                          : pins_.input(mapping_[i], i < pullups_.size() && pullups_[i])))
            return false;
    return true;
}
bool Gpio::write(unsigned ch, double v) {
    return ch < mapping_.size() && outputs_[ch] && (v == 0 || v == 1) &&
           pins_.write(mapping_[ch], v);
}
bool Gpio::read(unsigned ch, double &v) {
    bool bit;
    if (ch >= mapping_.size() || outputs_[ch] || !pins_.read(mapping_[ch], bit))
        return false;
    v = bit;
    return true;
}
void Gpio::safe() {
    for (unsigned i = 0; i < mapping_.size(); ++i)
        if (outputs_[i])
            pins_.write(mapping_[i], safe_[i]);
}
} // namespace usc
