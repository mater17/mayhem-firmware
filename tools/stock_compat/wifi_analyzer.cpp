// SPDX-License-Identifier: GPL-2.0-or-later
// Stock-only compatibility definitions copied/adapted from pinned upstream Mayhem sources.
// Linked into each PPMA only; not part of the stock firmware build.
#include "baseband_api.hpp"
#include "radio.hpp"
extern void stock_send_message(const Message*) asm("_ZN8basebandL12send_messageEPK7Message.lto_priv.0");

namespace baseband {
void set_spectrum(
    const size_t sampling_rate,
    const size_t trigger) {
    const WidebandSpectrumConfigMessage message{
        sampling_rate, trigger};
    stock_send_message(&message);
}
}
namespace radio {
bool set_tuning_frequency(const rf::Frequency frequency) {
    return set_tuning_frequency(frequency, false);
}
}
