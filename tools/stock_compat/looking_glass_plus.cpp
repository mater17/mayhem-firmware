// SPDX-License-Identifier: GPL-2.0-or-later
// Stock-only compatibility definitions copied/adapted from pinned upstream Mayhem sources.
// Linked into each PPMA only; not part of the stock firmware build.
#include "ui_widget.hpp"
#include "lcd_ili9341.hpp"
#include "spec_an_sweep.hpp"
#include "gradient.hpp"
#include "convert.hpp"
#include "file_reader.hpp"
#include <algorithm>

extern void stock_lcd_scroll_start(uint_fast16_t) asm("_ZN3lcd12_GLOBAL__N_136lcd_vertical_scrolling_start_addressEj.lto_priv.0");

namespace ui {
void Image::set_foreground(const Color color) {
    foreground_ = color;
    set_dirty();
}
void Image::set_background(const Color color) {
    background_ = color;
    set_dirty();
}
}
namespace spec_an {
uint64_t Sweep::point_freq(uint32_t x) const {
    return params_.start + static_cast<uint64_t>(x) * params_.span / (params_.points - 1);
}
uint8_t Sweep::power(int16_t cdb) const {
    const int32_t v = (static_cast<int32_t>(cdb) - kPowerFloorCdb) / 20;
    return static_cast<uint8_t>(std::clamp<int32_t>(v, 0, 255));
}
}
namespace lcd {
ui::Coord ILI9341::scroll(const int32_t delta) {
    scroll_state.current_position = (scroll_state.current_position + scroll_state.height - delta) % scroll_state.height;
    const uint_fast16_t address = scroll_state.top_area + scroll_state.current_position;
    stock_lcd_scroll_start(address);
    return address;
}
void ILI9341::draw_pixels(const ui::Rect r, const ui::Color* const colors, const size_t count) {
    start_pixels(r);
    stream_pixels(colors, count);
}
}
bool Gradient::load_file(const std::filesystem::path& file_path) {
    File gradient_file;
    auto error = gradient_file.open(file_path.string());

    if (error)
        return false;

    // make sure the table starts at 0
    step(0, 0, 0, 0);

    auto reader = FileLineReader(gradient_file);
    for (const auto& line : reader) {
        if (line.length() == 0 || line[0] == '#')
            continue;  // Empty or comment line.

        auto cols = split_string(line, ',');

        if (cols.size() == 4) {
            int16_t index, r, g, b;

            if (!parse_int(cols[0], index) || index < 0 || index > 255)
                continue;

            if (!parse_int(cols[1], r) || r < 0 || r > 255)
                continue;

            if (!parse_int(cols[2], g) || g < 0 || g > 255)
                continue;

            if (!parse_int(cols[3], b) || b < 0 || b > 255)
                continue;

            step(index, r, g, b);
        }
    }

    // extend the gradient from the current index to the end of the table
    step(255, prev_r, prev_g, prev_b);

    return true;
}
