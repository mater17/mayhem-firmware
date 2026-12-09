/*
 * Copyright (C) 2015 Jared Boone, ShareBrained Technology, Inc.
 * Copyright (C) 2020 euquiq
 * Copyright (C) 2023 gullradriel, Nilorea Studio Inc.
 *
 * This file is part of PortaPack.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2, or (at your option)
 * any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; see the file COPYING.  If not, write to
 * the Free Software Foundation, Inc., 51 Franklin Street,
 * Boston, MA 02110-1301, USA.
 */

#include "looking_glass_plus.hpp"
#include "ui_textentry.hpp"
#include <algorithm>
#include "convert.hpp"
#include "file_reader.hpp"
#include "file.hpp"
#include "string_format.hpp"
#include "audio.hpp"
#include "file_path.hpp"

using namespace portapack;

namespace ui::external_app::looking_glass_plus {

void GlassPlusView::focus() {
    range_presets.focus();
}

GlassPlusView::~GlassPlusView() {
    audio::output::stop();
    receiver_model.set_sampling_rate(3072000);  // Just a hack to avoid hanging other apps
    receiver_model.disable();
    baseband::shutdown();
}

// Function to map the value from one range to another
int32_t GlassPlusView::map(int32_t value, int32_t fromLow, int32_t fromHigh, int32_t toLow, int32_t toHigh) {
    return toLow + ((value - fromLow) * (toHigh - toLow) + (fromHigh - fromLow) / 2) / (fromHigh - fromLow);
}

void GlassPlusView::update_display_beep() {
    if (beep_enabled) {
        button_beep_squelch.set_style(Theme::getInstance()->fg_green);
        // bip-XXdb
        button_beep_squelch.set_text("bip" + to_string_dec_int(beep_squelch, 3) + "db");
        receiver_model.set_headphone_volume(receiver_model.headphone_volume());  // WM8731 hack.
    } else {
        button_beep_squelch.set_style(Theme::getInstance()->bg_darkest);
        button_beep_squelch.set_text("bip OFF ");
    }
}

void GlassPlusView::manage_beep_audio() {
    if (beep_enabled) {
        audio::set_rate(audio::Rate::Hz_24000);
        audio::output::start();
    } else {
        baseband::request_beep_stop();
        audio::output::stop();
    }
}

void GlassPlusView::get_max_power(const ChannelSpectrum& spectrum, uint16_t bin, uint8_t& max_power) {
    if (mode == LOOKING_GLASS_SINGLEPASS) {
        // <20MHz spectrum mode
        if (bin < 120) {
            if (spectrum.db[SPEC_NB_BINS - 120 + bin] > max_power)
                max_power = spectrum.db[SPEC_NB_BINS - 120 + bin];
        } else {
            if (spectrum.db[bin - 120] > max_power)
                max_power = spectrum.db[bin - 120];
        }
    } else {
        // FAST or SLOW mode
        if (bin < 120) {
            if (spectrum.db[134 + bin] > max_power)
                max_power = spectrum.db[134 + bin];
        } else {
            if (spectrum.db[bin - 118] > max_power)
                max_power = spectrum.db[bin - 118];
        }
    }
}

rf::Frequency GlassPlusView::get_freq_from_bin_pos(uint16_t pos) {
    rf::Frequency freq_at_pos = 0;
    if (mode == LOOKING_GLASS_SINGLEPASS) {
        // starting from the middle, minus 8 ignored bin on each side. Since pos is [-120,120] after the (pos - 120), it's divided by screen_width(240)/2 => 120
        freq_at_pos = f_center_ini + ((pos - 120) * ((looking_glass_range - ((16 * looking_glass_range) / SPEC_NB_BINS)) / 2)) / (screen_width / 2);
    } else
        freq_at_pos = f_min + (2 * offset * each_bin_size) + (pos * looking_glass_range) / screen_width;
    return freq_at_pos;
}

void GlassPlusView::on_marker_change(int8_t delta) {
    if ((marker_pixel_index + delta) < 0)
        marker_pixel_index = marker_pixel_index + delta + screen_width;
    else if ((marker_pixel_index + delta) > screen_width)
        marker_pixel_index = marker_pixel_index + delta - screen_width;
    else
        marker_pixel_index = marker_pixel_index + delta;

    marker = get_freq_from_bin_pos(marker_pixel_index);
    field_marker.set_text(to_string_short_freq(marker));
    plot_marker(marker_pixel_index);  // Refresh marker on screen
}

void GlassPlusView::retune() {
    // Start a new sweep.
    // Tune rx for this new slice directly because the model
    // saves to persistent memory which is slower.
    radio::set_tuning_frequency(f_center);
    chThdSleepMilliseconds(5);             // stabilize freq
    baseband::spectrum_streaming_start();  // Do the RX
}

void GlassPlusView::reset_live_view() {
    max_freq_hold = 0;
    max_freq_power = -1000;

    // Clear screen in peak mode.
    const int spectrum_height = screen_height - spectrum_y;
    if (live_frequency_view == 2)
        display.fill_rectangle({{0, spectrum_y}, {screen_width, spectrum_height}}, {0, 0, 0});
}

void GlassPlusView::add_spectrum_pixel(uint8_t power) {
    spectrum_row[pixel_index] = gradient.lut[power];                                                                                // row of colors
    spectrum_data[pixel_index] = (live_frequency_integrate * spectrum_data[pixel_index] + power) / (live_frequency_integrate + 1);  // smoothing
    pixel_index++;

    if (pixel_index == screen_width)  // got an entire waterfall line
    {
        if (live_frequency_view > 0) {
            constexpr int rssi_sample_range = SPEC_NB_BINS;
            constexpr float rssi_voltage_min = 0.4;
            constexpr float rssi_voltage_max = 2.2;
            constexpr float adc_voltage_max = 3.3;
            constexpr int raw_min = 0.5f + rssi_sample_range * rssi_voltage_min / adc_voltage_max;
            constexpr int raw_max = 0.5f + rssi_sample_range * rssi_voltage_max / adc_voltage_max;
            const int spectrum_height = screen_height - spectrum_y;
            // drawing and keeping track of max freq
            for (uint16_t xpos = 0; xpos < screen_width; xpos++) {
                // save max powerwull freq
                if (spectrum_data[xpos] > max_freq_power) {
                    max_freq_power = spectrum_data[xpos];
                    max_freq_hold = get_freq_from_bin_pos(xpos);
                }
                int16_t point = map(spectrum_data[xpos], 0, 255, 0, spectrum_height);
                // clear if not in peak view
                if (live_frequency_view != 2) {
                    display.fill_rectangle({{xpos, spectrum_y}, {1, screen_height - point}}, {0, 0, 0});
                }
                display.fill_rectangle({{xpos, screen_height - point}, {1, point}}, gradient.lut[spectrum_data[xpos]]);
            }
            // indicate RSSI min and max power
            if (show_rssi_guides) {
                display.fill_rectangle({{0, screen_height - map(raw_min, 0, 255, 0, spectrum_height)}, {screen_width, 1}}, -gradient.lut[raw_min]);
                display.fill_rectangle({{0, screen_height - map(raw_max, 0, 255, 0, spectrum_height)}, {screen_width, 1}}, -gradient.lut[raw_max]);
            }
            if (last_max_freq != max_freq_hold) {
                last_max_freq = max_freq_hold;
                freq_stats.set("MAX: " + to_string_short_freq(max_freq_hold));
            }
            plot_marker(marker_pixel_index);
        } else {
            display.draw_pixels({{0, display.scroll(1)}, {screen_width, 1}}, spectrum_row);  // new line at top, one less var, speedier
        }
        pixel_index = 0;  // Start New cascade line
    }
}

bool GlassPlusView::process_bins(uint8_t* powerlevel) {
    bins_hz_size += each_bin_size;          // add pixel to fulfilled bag of Hz
    if (bins_hz_size >= marker_pixel_step)  // new pixel fullfilled
    {
        if (*powerlevel > min_color_power)
            add_spectrum_pixel(*powerlevel);  // Pixel will represent max_power
        else
            add_spectrum_pixel(0);  // Filtered out, show black
        *powerlevel = 0;

        if (!pixel_index)  // Received indication that a waterfall line has been completed
        {
            bins_hz_size = 0;  // Since this is an entire pixel line, we don't carry "Pixels into next bin"
            if (mode != LOOKING_GLASS_SINGLEPASS) {
                f_center = f_center_ini;
                retune();
            } else
                baseband::spectrum_streaming_start();
            return true;  // signal a new line
        }
        bins_hz_size -= marker_pixel_step;  // reset bins size, but carrying the eventual excess Hz into next pixel
    }
    return false;
}

// Apparently, the spectrum object returns an array of SPEC_NB_BINS (256) bins
// Each having the radio signal power for its corresponding frequency slot
void GlassPlusView::on_channel_spectrum(const ChannelSpectrum& spectrum) {
    baseband::spectrum_streaming_stop();
    // Convert bins of this spectrum slice into a representative max_power and when enough, into pixels
    // we actually need screen_width (240) of those bins
    for (uint16_t bin = 0; bin < bin_length; bin++) {
        get_max_power(spectrum, bin, max_power);
        if (max_power > range_max_power)
            range_max_power = max_power;
        // process dc spike if enable
        if (bin == 119) {
            uint8_t next_max_power = 0;
            get_max_power(spectrum, bin + 1, next_max_power);
            for (uint16_t it = 0; it < ignore_dc; it++) {
                uint8_t med_max_power = (max_power + next_max_power) / 2;  // due to the way process_bins works we have to keep resetting the color
                if (process_bins(&med_max_power) == true)
                    return;  // new line signaled, return
            }
        }
        // process actual bin
        if (process_bins(&max_power)) {
            int8_t power = map(range_max_power, 0, 255, -100, 20);
            if (power >= beep_squelch) {
                baseband::request_audio_beep(map(range_max_power, 0, 256, 400, 2600), 24000, 250);
            }
            range_max_power = 0;
            return;  // new line signaled, return
        }
    }
    if (mode != LOOKING_GLASS_SINGLEPASS) {
        f_center += looking_glass_step;
        retune();
    } else {
        baseband::spectrum_streaming_start();
    }
}

void GlassPlusView::on_hide() {
    visible_ = false;
    baseband::spectrum_streaming_stop();
    fifo = nullptr;
    display.scroll_disable();
}

void GlassPlusView::on_show() {
    visible_ = true;
    if (live_frequency_view == 0) display.scroll_set_area(109, screen_height - 1);
    else display.scroll_disable();
    if (!paused) baseband::spectrum_streaming_start();
}

void GlassPlusView::on_range_changed() {
    reset_live_view();
    f_min = field_frequency_min.value();
    f_max = field_frequency_max.value();
    f_min = f_min * MHZ_DIV;  // Transpose into full frequency realm
    f_max = f_max * MHZ_DIV;
    looking_glass_range = f_max - f_min;
    if (looking_glass_range <= LOOKING_GLASS_SLICE_WIDTH_MAX) {
        // if the view is done in one pass, show it like in analog_audio_app
        mode = LOOKING_GLASS_SINGLEPASS;
        offset = 2;
        bin_length = screen_width;
        ignore_dc = 0;
        looking_glass_bandwidth = looking_glass_range;
        looking_glass_sampling_rate = looking_glass_range;
        each_bin_size = looking_glass_bandwidth / screen_width;
        looking_glass_step = looking_glass_bandwidth;
        f_center_ini = f_min + (looking_glass_bandwidth / 2);  // Initial center frequency for sweep
    } else {
        // view is made in multiple pass, use original bin picking
        mode = scan_type.selected_index_value();
        looking_glass_bandwidth = LOOKING_GLASS_SLICE_WIDTH_MAX;
        looking_glass_sampling_rate = LOOKING_GLASS_MAX_SAMPLERATE;
        each_bin_size = LOOKING_GLASS_SLICE_WIDTH_MAX / SPEC_NB_BINS;
        if (mode == LOOKING_GLASS_FASTSCAN) {
            offset = 2;
            ignore_dc = 4;
            bin_length = screen_width;
        } else {  // if( mode == LOOKING_GLASS_SLOWSCAN )
            offset = 2;
            bin_length = 80;
            ignore_dc = 0;
        }
        looking_glass_step = (bin_length + ignore_dc) * each_bin_size;
        f_center_ini = f_min - (offset * each_bin_size) + (looking_glass_bandwidth / 2);  // Initial center frequency for sweep
    }
    search_span = looking_glass_range / MHZ_DIV;
    marker_pixel_step = looking_glass_range / screen_width;  // Each pixel value in Hz

    pixel_index = 0;
    max_power = 0;
    bins_hz_size = 0;

    on_marker_change(0);
    update_range_field();

    // set the sample rate and bandwidth
    receiver_model.set_sampling_rate(looking_glass_sampling_rate);
    receiver_model.set_baseband_bandwidth(looking_glass_bandwidth);

    receiver_model.set_squelch_level(0);
    f_center = f_center_ini;  // Reset sweep into first slice
    baseband::set_spectrum(looking_glass_bandwidth, trigger);
    receiver_model.set_target_frequency(f_center);  // tune rx for this slice
}

void GlassPlusView::plot_marker(uint16_t pos) {
    uint16_t shift_y = 0;
    if (live_frequency_view > 0)  // plot one line down when in live view
    {
        shift_y = 16;
    }
    portapack::display.fill_rectangle({0, 100 + shift_y, screen_width, 8}, Theme::getInstance()->bg_darkest->background);  // Clear old marker and whole marker rectangle btw
    portapack::display.fill_rectangle({pos - 2, 100 + shift_y, 5, 3}, Theme::getInstance()->fg_red->foreground);           // Red marker top
    portapack::display.fill_rectangle({pos - 1, 103 + shift_y, 3, 3}, Theme::getInstance()->fg_red->foreground);           // Red marker middle
    portapack::display.fill_rectangle({pos, 106 + shift_y, 1, 2}, Theme::getInstance()->fg_red->foreground);               // Red marker bottom
}

void GlassPlusView::update_min(int32_t v) {
    int32_t min_size = steps;
    if (locked_range)
        min_size = search_span;
    if (min_size < 1)
        min_size = 1;
    if (v > LOOKING_GLASS_MAX_FREQ_MHZ - min_size) {
        v = LOOKING_GLASS_MAX_FREQ_MHZ - min_size;
    }
    if (v > (field_frequency_max.value() - min_size))
        field_frequency_max.set_value(v + min_size, false);
    if (locked_range)
        field_frequency_max.set_value(v + min_size, false);
    else
        field_frequency_min.set_value(v, false);
}

void GlassPlusView::update_max(int32_t v) {
    int32_t min_size = steps;
    if (locked_range)
        min_size = search_span;
    if (min_size < 1)
        min_size = 1;
    if (v < min_size) {
        v = min_size;
    }
    if (v > LOOKING_GLASS_MAX_FREQ_MHZ) {
        v = LOOKING_GLASS_MAX_FREQ_MHZ;
    }
    if (v < (field_frequency_min.value() + min_size))
        field_frequency_min.set_value(v - min_size, false);
    if (locked_range)
        field_frequency_min.set_value(v - min_size, false);
    else
        field_frequency_max.set_value(v, false);
}

void GlassPlusView::update_range_field() {
    if (!locked_range) {
        field_range.set_style(Theme::getInstance()->bg_darkest);
        field_range.set_text(" " + to_string_dec_uint(search_span) + " ");
    } else {
        field_range.set_style(Theme::getInstance()->fg_red);
        field_range.set_text(">" + to_string_dec_uint(search_span) + "<");
    }
}

GlassPlusView::GlassPlusView(
    NavigationView& nav)
    : nav_(nav) {
    baseband::run_image(portapack::spi_flash::image_tag_wideband_spectrum);
    spectrum_row.resize(screen_width);
    spectrum_data.resize(screen_width);
    if (!gradient.load_file(default_gradient_file)) {
        gradient.set_default();
    }

    add_children({&labels,
                  &field_frequency_min,
                  &field_frequency_max,
                  &field_lna,
                  &field_vga,
                  &field_range,
                  //&steps_config,
                  &scan_type,
                  &view_config,
                  &level_integration,
                  &field_volume,
                  &filter_config,
                  &field_rf_amp,
                  &range_presets,
                  &preset_prev,
                  &preset_next,
                  &preset_save,
                  &button_beep_squelch,
                  &field_marker,
                  &field_trigger,
                  &button_marker_minus,
                  &button_marker_plus,
                  &button_jump,
                  &button_rst,
                  &button_rssi,
                  &freq_stats, &button_play});

    load_presets();  // Load available presets from TXT files (or default).
    // Restore by saved range rather than by a potentially reordered file index.
    preset_index = 0;
    for (size_t i=1; i<presets_db.size(); ++i) {
        if (presets_db[i].min == f_min / MHZ_DIV && presets_db[i].max == f_max / MHZ_DIV) { preset_index = i; break; }
    }

    field_frequency_min.set_value(f_min / MHZ_DIV);
    field_frequency_min.on_change = [this](int32_t v) {
        range_presets.set_selected_index(0);  // Manual
        update_min(v);
        on_range_changed();
    };
    field_frequency_min.on_select = [this, &nav](NumberField& field) {
        auto new_view = nav_.push<FrequencyKeypadView>(rf::Frequency(field_frequency_min.value()) * MHZ_DIV);
        new_view->on_changed = [this, &field](rf::Frequency f) {
            field_frequency_min.set_value(f / MHZ_DIV);
        };
    };

    field_frequency_max.set_value(f_max / MHZ_DIV);
    field_frequency_max.on_change = [this](int32_t v) {
        range_presets.set_selected_index(0);  // Manual
        update_max(v);
        on_range_changed();
    };
    field_frequency_max.on_select = [this, &nav](NumberField& field) {
        auto new_view = nav_.push<FrequencyKeypadView>(rf::Frequency(field_frequency_max.value()) * MHZ_DIV);
        new_view->on_changed = [this, &field](rf::Frequency f) {
            field_frequency_max.set_value(f / MHZ_DIV);
        };
    };

    /*steps_config.on_change = [this](size_t, OptionsField::value_t v) {
        field_frequency_min.set_step(v);
        field_frequency_max.set_step(v);
        steps = v;
    };
    steps_config.set_selected_index(0);  // 1 Mhz step.*/

    scan_type.on_change = [this](size_t, OptionsField::value_t v) {
        mode = v;
        on_range_changed();
    };
    scan_type.set_selected_index(mode);

    view_config.on_change = [this](size_t, OptionsField::value_t v) {
        reset_live_view();  // Clear between changes.
        live_frequency_view = v;

        switch (v) {
            case 0:  // SPEC
                level_integration.hidden(true);
                freq_stats.hidden(true);
                button_jump.hidden(true);
                button_rst.hidden(true);
                button_rssi.hidden(true);
                display.scroll_set_area(109, screen_height - 1);  // Restart scroll on the correct coordinates.
                break;

            case 1:  // LEVEL
                display.fill_rectangle({{0, 108}, {screen_width, 24}}, {0, 0, 0});
                display.scroll_disable();
                level_integration.hidden(false);
                freq_stats.hidden(false);
                button_jump.hidden(false);
                button_rst.hidden(false);
                button_rssi.hidden(false);
                break;

            case 2:  // PEAK
            default:
                display.fill_rectangle({{0, 108}, {screen_width, 24}}, {0, 0, 0});
                display.scroll_disable();
                level_integration.hidden(false);
                freq_stats.hidden(false);
                button_jump.hidden(false);
                button_rst.hidden(false);
                button_rssi.hidden(false);
                break;
        }

        set_dirty();
    };
    view_config.set_selected_index(live_frequency_view);

    level_integration.on_change = [this](size_t, OptionsField::value_t v) {
        reset_live_view();
        live_frequency_integrate = v;
    };
    level_integration.set_selected_index(live_frequency_integrate);

    filter_config.on_change = [this](size_t ix, OptionsField::value_t v) {
        reset_live_view();
        min_color_power = v;
        filter_index = ix;
    };
    filter_config.set_selected_index(filter_index);

    range_presets.on_change = [this](size_t ix, OptionsField::value_t) { apply_preset(ix); };
    range_presets.set_selected_index(preset_index);
    preset_prev.on_select = [this](Button&) { cycle_preset(-1); };
    preset_next.on_select = [this](Button&) { cycle_preset(1); };
    preset_save.on_select = [this](Button&) {
        preset_save.set_text("Save");
        if (presets_db.size() >= max_presets + 1) { preset_save.set_text("Full"); return; }
        preset_name_ = to_string_dec_uint(field_frequency_min.value()) + "-" + to_string_dec_uint(field_frequency_max.value());
        text_prompt(nav_, preset_name_, 16, ENTER_KEYBOARD_MODE_ALPHA,
            [this](std::string& name) { save_preset(name); });
    };

    field_marker.on_encoder_change = [this](TextField&, EncoderEvent delta) {
        on_marker_change(delta);
    };

    field_marker.on_select = [this](TextField&) {
        // Launch Audio with marker frequency.
        launch_audio(marker);
    };

    field_trigger.on_change = [this](int32_t v) {
        trigger = v;
        baseband::set_spectrum(looking_glass_bandwidth, trigger);
    };
    field_trigger.set_value(trigger);

    field_range.on_select = [this](TextField&) {
        locked_range = !locked_range;
        update_range_field();
    };

    button_marker_minus.on_select = [this](Button&) {
        on_marker_change(-1);
    };

    button_marker_plus.on_select = [this](Button&) {
        on_marker_change(1);
    };

    button_jump.on_select = [this](Button&) {
        // Launch Audio with peak frequency.
        launch_audio(max_freq_hold);
    };

    button_rst.on_select = [this](Button&) {
        reset_live_view();
    };

    button_rssi.on_select = [this](Button& button) {
        show_rssi_guides = !show_rssi_guides;
        if (show_rssi_guides) {
            button.set_style(Theme::getInstance()->fg_green);
        } else {
            button.set_style(Theme::getInstance()->bg_darkest);
        }
        reset_live_view();
    };

    button_play.on_select = [this](ImageButton&) {
        paused = !paused;
        if (paused) {
            button_play.set_foreground(Theme::getInstance()->fg_red->foreground);
            button_play.set_background(Theme::getInstance()->fg_red->background);
            baseband::spectrum_streaming_stop();
            button_play.set_bitmap(&bitmap_play);
        } else {
            button_play.set_foreground(Theme::getInstance()->fg_green->foreground);
            button_play.set_background(Theme::getInstance()->fg_green->background);
            baseband::spectrum_streaming_start();
            button_play.set_bitmap(&bitmap_stop);
        }
    };

    display.scroll_set_area(109, screen_height - 1);  // Restart scroll on the correct coordinates

    // trigger:
    // Discord User jteich:  WidebandSpectrum::on_message to set the trigger value. In WidebandSpectrum::execute,
    // it keeps adding the output of the fft to the buffer until "trigger" number of calls are made,
    // at which time it pushes the buffer up with channel_spectrum.feed
    baseband::set_spectrum(looking_glass_bandwidth, trigger);

    marker_pixel_index = screen_width / 2;
    on_range_changed();  // Force a UI update.

    receiver_model.set_sampling_rate(looking_glass_sampling_rate);   // 20mhz
    receiver_model.set_baseband_bandwidth(looking_glass_bandwidth);  // possible values: 1.75/2.5/3.5/5/5.5/6/7/8/9/10/12/14/15/20/24/28MHz
    receiver_model.set_squelch_level(0);
    receiver_model.enable();

    button_beep_squelch.on_select = [this](ButtonWithEncoder& button) {
        (void)button;
        beep_enabled = 1 - beep_enabled;
        manage_beep_audio();
        update_display_beep();
    };

    button_beep_squelch.on_change = [this]() {
        int new_beep_squelch = beep_squelch + button_beep_squelch.get_encoder_delta();
        if (new_beep_squelch < -99)
            new_beep_squelch = -99;
        if (new_beep_squelch > 20)
            new_beep_squelch = 20;
        beep_squelch = new_beep_squelch;
        button_beep_squelch.set_encoder_delta(0);
        update_display_beep();
    };

    manage_beep_audio();
    update_display_beep();
}

void GlassPlusView::on_freqchg(int64_t freq) {
    int64_t half_range = abs(field_frequency_max.value() - field_frequency_max.value()) / 2;
    if (half_range < 1) {
        half_range = 1;
    }
    range_presets.set_selected_index(0);  // Manual
    update_min(freq - half_range);
    update_max(freq + half_range);
    on_range_changed();
}

void GlassPlusView::load_presets() {
    presets_db.clear();

    // Add the "Manual" entry.
    presets_db.push_back({0, 0, "Manual"});

    scan_root_files(looking_glass_dir, u"*.TXT", [this](const std::filesystem::path& path) {
        if (path.empty() || path.native()[0] == u'.')
            return;

        File presets_file;
        auto error = presets_file.open(looking_glass_dir / path);
        if (!error) {
            auto reader = FileLineReader(presets_file);
            for (const auto& line : reader) {
                if (line.length() == 0 || line[0] == '#')
                    continue;

                auto cols = split_string(line, ',');
                if (cols.size() != 3)
                    continue;

                preset_entry entry{};
                parse_int(cols[0], entry.min);
                parse_int(cols[1], entry.max);
                entry.label = trimr(cols[2]);

                if (entry.min < 0 || entry.max > LOOKING_GLASS_MAX_FREQ_MHZ || entry.max == 0 || entry.min >= entry.max || entry.label.empty() || presets_db.size() >= max_presets + 1)
                    continue;  // Invalid line.

                presets_db.emplace_back(std::move(entry));
            }
        }
    });

    populate_presets();
}

void GlassPlusView::cycle_preset(int direction) {
    const int n = int(presets_db.size()) - 1;
    if (n <= 0) { preset_save.set_text("Save"); return; }
    int i = int(range_presets.selected_index());
    if (i <= 0 || i > n) i = direction > 0 ? 1 : n;
    else i = 1 + (i - 1 + direction + n) % n;
    range_presets.set_selected_index(i);
}

void GlassPlusView::clear_sweep() {
    std::fill(spectrum_data.begin(), spectrum_data.end(), 0);
    std::fill(spectrum_row.begin(), spectrum_row.end(), Color::black());
    range_max_power = 0;
    range_max_power_counter = 0;
    last_max_freq = 0;
    marker_pixel_index = screen_width / 2;
    if (visible_) {
        display.scroll_disable();
        const int top = live_frequency_view == 0 ? 109 : spectrum_y;
        display.fill_rectangle({0, top, screen_width, screen_height-top}, Color::black());
        if (live_frequency_view == 0) display.scroll_set_area(109, screen_height-1);
    }
}

void GlassPlusView::apply_preset(size_t index) {
    if (index >= presets_db.size()) return;
    preset_index = index;
    if (!index) return;
    preset_save.set_text("Save");
    if (visible_ && !paused) baseband::spectrum_streaming_stop();
    fifo = nullptr;
    clear_sweep();
    field_frequency_min.set_value(presets_db[index].min, false);
    field_frequency_max.set_value(presets_db[index].max, false);
    on_range_changed();
    if (visible_ && !paused) {
        chThdSleepMilliseconds(5);
        baseband::spectrum_streaming_start();
    }
}

void GlassPlusView::save_preset(const std::string& name) {
    const auto lo = field_frequency_min.value();
    const auto hi = field_frequency_max.value();
    if (name.empty() || name[0]=='#' || name.find_first_of(",\r\n") != std::string::npos ||
        lo < 0 || hi > LOOKING_GLASS_MAX_FREQ_MHZ || lo >= hi) {
        preset_save.set_text("Err"); return;
    }
    if (presets_db.size() >= max_presets+1) { preset_save.set_text("Full"); return; }
    for (const auto& p : presets_db) {
        if (p.label == name) { preset_save.set_text("Dup"); return; }
    }
    ensure_directory(looking_glass_dir);
    File file;
    if (file.append(looking_glass_dir / u"PLUS_USER.TXT") || !file.seek(file.size())) {
        preset_save.set_text("Err"); return;
    }
    // Existing native Looking Glass CSV format (MHz, MHz, label).
    const std::string row = to_string_dec_uint(lo) + "," + to_string_dec_uint(hi) + "," + name + "\r\n";
    if (!file.write(row.c_str(), row.size()) || file.sync()) {
        preset_save.set_text("Err"); return;
    }
    file.close();
    presets_db.push_back({lo, hi, name});
    populate_presets();
    preset_index = presets_db.size()-1;
    range_presets.set_selected_index(preset_index, false);
    preset_save.set_text("OK");
}

void GlassPlusView::populate_presets() {
    using option_t = std::pair<std::string, int32_t>;
    using options_t = std::vector<option_t>;
    options_t entries;

    for (const auto& preset : presets_db)
        entries.emplace_back(preset.label, entries.size());

    range_presets.set_options(std::move(entries));
}

void GlassPlusView::launch_audio(rf::Frequency center_freq) {
    receiver_model.set_target_frequency(center_freq);
    auto settings = receiver_model.settings();
    settings.frequency_step = MHZ_DIV;        // Preset a 1 MHz frequency step into RX -> AUDIO
    nav_.replace<AnalogAudioView>(settings);  // Jump into audio view
}

}  // namespace ui::external_app::looking_glass_plus