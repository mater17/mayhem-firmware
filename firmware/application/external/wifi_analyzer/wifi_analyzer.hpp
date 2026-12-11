// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef UI_WIFI_ANALYZER_HPP
#define UI_WIFI_ANALYZER_HPP
#include "ui.hpp"
#include "ui_widget.hpp"
#include "ui_navigation.hpp"
#include "ui_receiver.hpp"
#include "baseband_api.hpp"
#include "radio_state.hpp"
#include "message.hpp"
#include <array>

namespace ui::external_app::wifi_analyzer {
class WifiView;
class Plot : public Widget {
public:
    explicit Plot(WifiView& app) : Widget({0,96,240,176}), app_(app) {}
    void paint(Painter&) override;
private:
    WifiView& app_;
};

class WifiView : public View {
public:
    explicit WifiView(NavigationView&);
    ~WifiView() override;
    std::string title() const override { return "WiFi Analyzer"; }
    void focus() override;
    void on_show() override;
    void on_hide() override;
private:
    friend class Plot;
    static constexpr unsigned max_ch=28, bins=64, history_rows=24;
    struct Result {
        uint32_t frames=0, busy=0;
        uint64_t sum=0;
        uint8_t peak=0;
        std::array<uint8_t,bins> spectrum{};
        bool valid=false;
    };
    NavigationView& nav_;
    RxRadioState radio_state_{ReceiverModel::Mode::SpectrumAnalysis};
    std::array<Result,max_ch> data_{};
    std::array<uint8_t,bins> sweep_{};
    std::array<std::array<uint8_t,bins>,history_rows> history_{};
    unsigned hist_pos_=0, hist_count_=0;
    unsigned scan_=0, selected_=0, slice_=0, settle_=0, elapsed_=0;
    unsigned band_=0, mode_=0, order_=0;
    unsigned gain_signature_=0;
    bool paused_=false, visible_=false, slice_has_samples_=false;
    ChannelSpectrumFIFO* fifo_=nullptr;
    unsigned count() const;
    unsigned channel(unsigned i) const;
    unsigned mhz(unsigned i) const;
    unsigned width() const { return 20; }
    unsigned avg(unsigned i) const;
    unsigned busy(unsigned i) const;
    int relative(unsigned value) const { return (int(value)-255)/5; }
    void reset();
    void tune();
    void tick();
    bool process(const ChannelSpectrum&);
    void refresh();
    void change_selection(int);
    void export_csv();
    OptionsField band_field{{0,0},4,{{"2.4G",0},{"5G",1}}};
    OptionsField view_field{{48,0},9,{{"Graph",0},{"List",1},{"Spectrum",2},{"Waterfall",3}}};
    LNAGainField lna{{128,0}};
    VGAGainField vga{{160,0}};
    RFAmpField amp{{208,0}};
    Text units{{0,16,240,16},"Relative dBFS (not dBm)"};
    Labels settings_labels{
        {{0,32},"Busy dB:",Color::light_grey()},
        {{120,32},"Dwell ms:",Color::light_grey()}};
    NumberField threshold{{72,32},4,{-50,0},1,' '};
    NumberField dwell{{200,32},4,{50,500},50,' '};
    Button previous{{0,48,32,16},"<"};
    Button next{{208,48,32,16},">"};
    Text selected_label{{40,48,168,16},""};
    Text stats{{0,64,240,16},""};
    Text status{{0,80,240,16},""};
    Plot plot_{*this};
    Button hold{{0,272,56,24},"Hold"};
    Button clear{{60,272,56,24},"Reset"};
    Button sorting{{120,272,56,24},"Sort"};
    Button csv{{180,272,60,24},"CSV"};
    MessageHandlerRegistration config_handler{
        Message::ID::ChannelSpectrumConfig,[this](const Message* const p) {
            fifo_=reinterpret_cast<const ChannelSpectrumConfigMessage*>(p)->fifo;
        }};
    MessageHandlerRegistration frame_handler{
        Message::ID::DisplayFrameSync,[this](const Message* const) { tick(); }};
};
}
#endif
