#include "usc/types.hpp"
#include <utility>
namespace usc {
const char *name(Kind k) {
    switch (k) {
    case Kind::Rotator:
        return "rotator";
    case Kind::Tuner:
        return "tuner";
    case Kind::Matrix:
        return "matrix";
    }
    return "unknown";
}
const char *name(Result r) {
    static constexpr const char *values[] = {
        "accepted", "running", "success",         "invalid",  "unavailable",
        "busy",     "expired", "context_changed", "conflict", "unsafe",
        "failed",   "unknown", "unsupported",     "cancelled"};
    return unsigned(r) < std::size(values) ? values[unsigned(r)] : "invalid";
}
static constexpr std::pair<Op, const char *> operations[] = {{Op::Stop, "stop"},
                                                             {Op::Target, "target"},
                                                             {Op::Jog, "jog"},
                                                             {Op::Release, "release"},
                                                             {Op::Mode, "mode"},
                                                             {Op::Preset, "preset"},
                                                             {Op::SavePreset, "save_preset"},
                                                             {Op::Speed, "speed"},
                                                             {Op::TuneMemory, "memory_tune"},
                                                             {Op::TuneFull, "full_tune"},
                                                             {Op::Bypass, "bypass"},
                                                             {Op::Antenna, "antenna"},
                                                             {Op::Route, "route"},
                                                             {Op::Disconnect, "disconnect"},
                                                             {Op::ResetFault, "reset_fault"},
                                                             {Op::Confirm, "confirm"}};
const char *name(Op op) {
    for (auto [id, text] : operations)
        if (op == id)
            return text;
    return "invalid";
}
bool parseOp(std::string_view text, Op &op) {
    for (auto [id, label] : operations)
        if (text == label) {
            op = id;
            return true;
        }
    return false;
}
} // namespace usc
