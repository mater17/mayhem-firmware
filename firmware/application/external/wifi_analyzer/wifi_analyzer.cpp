// SPDX-License-Identifier: GPL-2.0-or-later
#include "wifi_analyzer.hpp"
#include "portapack.hpp"
#include "receiver_model.hpp"
#include "radio.hpp"
#include "string_format.hpp"
#include "file.hpp"
#include "rtc_time.hpp"
#include <algorithm>
using namespace portapack;

namespace ui::external_app::wifi_analyzer {
unsigned WifiView::count() const { return band_ ? 20 : 14; }
unsigned WifiView::channel(unsigned i) const {
    if (!band_) return i+1;
    // W52, W53, W56 (20 MHz channels).
    if (i<8) return 36+i*4;
    return 100+(i-8)*4;
}
unsigned WifiView::mhz(unsigned i) const {
    const auto ch=channel(i);
    return band_ ? 5000+5*ch : (ch==14 ? 2484 : 2407+5*ch);
}
unsigned WifiView::avg(unsigned i) const {
    const auto& v=data_[i];
    return v.frames ? unsigned(v.sum/v.frames) : 0;
}
unsigned WifiView::busy(unsigned i) const {
    const auto& v=data_[i];
    return v.frames ? unsigned(uint64_t(v.busy)*100/v.frames) : 0;
}
WifiView::WifiView(NavigationView& nav): nav_(nav) {
    baseband::run_image(portapack::spi_flash::image_tag_wideband_spectrum);
    receiver_model.set_sampling_rate(20000000);
    receiver_model.set_baseband_bandwidth(20000000);
    receiver_model.set_squelch_level(0);
    receiver_model.set_target_frequency(2406000000LL);
    receiver_model.enable();
    baseband::set_spectrum(20000000,32);
    add_children({&band_field,&view_field,&lna,&vga,&amp,&units,&settings_labels,
        &threshold,&dwell,&previous,&next,&selected_label,&stats,&status,&plot_,
        &hold,&clear,&sorting,&csv});
    threshold.set_value(-25); dwell.set_value(100);
    band_field.on_change=[this](size_t,int32_t v){ band_=v; selected_=0; reset(); };
    view_field.on_change=[this](size_t,int32_t v){ mode_=v; refresh(); };
    threshold.on_change=[this](int32_t){ reset(); };
    dwell.on_change=[this](int32_t){ reset(); };
    previous.on_select=[this](Button&){change_selection(-1);};
    next.on_select=[this](Button&){change_selection(1);};
    hold.on_select=[this](Button&){
        paused_=!paused_;
        if(paused_) {baseband::spectrum_streaming_stop(); fifo_=nullptr;}
        else if(visible_) {tune(); baseband::spectrum_streaming_start();}
        hold.set_text(paused_?"Run":"Hold"); refresh();
    };
    clear.on_select=[this](Button&){reset();};
    sorting.on_select=[this](Button&){order_=(order_+1)%3; refresh();};
    csv.on_select=[this](Button&){export_csv();};
    gain_signature_=receiver_model.lna()*256+receiver_model.vga()*2+receiver_model.rf_amp();
    refresh();
}
WifiView::~WifiView(){
    if(visible_&&!paused_) baseband::spectrum_streaming_stop();
    receiver_model.set_sampling_rate(3072000);
    receiver_model.disable();
    baseband::shutdown();
}
void WifiView::focus(){band_field.focus();}
void WifiView::on_show(){
    visible_=true;
    if(!paused_){tune();baseband::spectrum_streaming_start();}
}
void WifiView::on_hide(){
    if(visible_&&!paused_) baseband::spectrum_streaming_stop();
    visible_=false; fifo_=nullptr;
}
void WifiView::reset(){
    data_={}; sweep_={}; history_={}; hist_count_=hist_pos_=0;
    scan_=slice_=0;
    if(visible_&&!paused_) tune();
    refresh();
}
void WifiView::change_selection(int d){
    selected_=(selected_+count()+d)%count();
    history_={};hist_count_=hist_pos_=0;
    refresh();
}
void WifiView::tune(){
    // Three overlapping 20 Msps slices, discarding DC and outer bins.
    // Frequency arithmetic is 64-bit, including all 5 GHz channels.
    const int64_t center=int64_t(mhz(scan_))*1000000LL+(int(slice_)-1)*6000000LL;
    radio::set_tuning_frequency(center);
    settle_=3;elapsed_=0;slice_has_samples_=false;
}
bool WifiView::process(const ChannelSpectrum& s){
    if(s.sampling_rate!=20000000) return false;
    auto& v=data_[scan_];
    unsigned peak=0;
    for(unsigned i=0;i<256;++i){
        int b=i<128?int(i):int(i)-256;
        if(b>-12&&b<12) continue;
        if(b<-84||b>84) continue; // retain central ~13 MHz
        int offset=(int(slice_)-1)*6000000+b*20000000/256;
        if(offset<-10000000||offset>=10000000) continue;
        unsigned k=(offset+10000000)*bins/20000000;
        unsigned raw=s.db[i];
        if(raw>peak) peak=raw;
        if(raw>sweep_[k]) sweep_[k]=raw;
    }
    if(v.frames>=1000000){v.frames/=2;v.busy/=2;v.sum/=2;}
    ++v.frames;v.sum+=peak;
    if(relative(peak)>=threshold.value()) ++v.busy;
    if(peak>v.peak) v.peak=peak;
    return true;
}
void WifiView::tick(){
    if(!visible_||paused_) return;
    unsigned signature=receiver_model.lna()*256+receiver_model.vga()*2+receiver_model.rf_amp();
    if(signature!=gain_signature_){gain_signature_=signature;reset();}
    if(fifo_){
        ChannelSpectrum s;
        // Drain a bounded number each display frame to avoid blocking the UI.
        for(unsigned i=0;i<8&&fifo_->out(s);++i){
            if(!settle_ && process(s)) slice_has_samples_=true;
        }
    }
    if(settle_){--settle_;return;}
    // At least one frame must have arrived; never present missing samples as power.
    ++elapsed_;
    if(elapsed_ < unsigned((dwell.value()*60+999)/1000)) return;
    if(!slice_has_samples_ && elapsed_ < 120) return;
    // A missing slice is not a zero-power measurement; discard the incomplete sweep.
    if(!slice_has_samples_){sweep_={};slice_=0;scan_=(scan_+1)%count();tune();refresh();return;}
    if(++slice_>=3){
        auto& v=data_[scan_];
        if(v.frames){
            v.spectrum=sweep_;v.valid=true;
            if(scan_==selected_){
                history_[hist_pos_]=sweep_;
                hist_pos_=(hist_pos_+1)%history_rows;
                if(hist_count_<history_rows) ++hist_count_;
            }
        }
        sweep_={};slice_=0;scan_=(scan_+1)%count();
        refresh();
    }
    tune();
}
void WifiView::refresh(){
    selected_label.set("CH "+to_string_dec_uint(channel(selected_))+" / "+to_string_dec_uint(mhz(selected_))+"MHz");
    auto& v=data_[selected_];
    if(v.valid) stats.set("Avg "+to_string_dec_int(relative(avg(selected_)))+" Max "+to_string_dec_int(relative(v.peak))+" Busy "+to_string_dec_uint(busy(selected_))+"%");
    else stats.set("Avg -- Max -- Busy --");
    status.set(paused_?"HOLD":("Scan CH "+to_string_dec_uint(channel(scan_))+"  "+to_string_dec_uint(dwell.value())+"ms/slice"));
    sorting.set_text(order_==0?"CH":order_==1?"Avg":"Peak");
    plot_.set_dirty();
}
void WifiView::export_csv(){
    auto path=std::filesystem::path(u"/") / ("WIFI_"+to_string_timestamp(rtc_time::now())+".CSV");
    File file;
    if(file.create(path)){status.set("CSV create failed");return;}
    const std::string header="channel,mhz,avg_peak_relative_dbfs,max_relative_dbfs,busy_pct,samples,lna,vga,amp,threshold_relative_dbfs,dwell_ms_per_slice\r\n";
    if(!file.write(header.c_str(),header.size())){status.set("CSV write failed");return;}
    for(unsigned i=0;i<count();++i){
        if(!data_[i].valid) continue;
        const std::string row=to_string_dec_uint(channel(i))+","+to_string_dec_uint(mhz(i))+","+to_string_dec_int(relative(avg(i)))+","+to_string_dec_int(relative(data_[i].peak))+","+to_string_dec_uint(busy(i))+","+to_string_dec_uint(data_[i].frames)+","+to_string_dec_uint(receiver_model.lna())+","+to_string_dec_uint(receiver_model.vga())+","+to_string_dec_uint(receiver_model.rf_amp())+","+to_string_dec_int(threshold.value())+","+to_string_dec_uint(dwell.value())+"\r\n";
        if(!file.write(row.c_str(),row.size())){status.set("CSV write failed");return;}
    }
    status.set("CSV saved to SD root");
}
void Plot::paint(Painter& p){
    const auto r=screen_rect();int x=r.left(),y=r.top(),w=r.width(),h=r.height();
    const auto& style=*Theme::getInstance()->fg_light;
    p.fill_rectangle(r,style.background);
    auto line=[&](int a,int b,const std::string& s){p.draw_string({x+a,y+b},style,s);};
    auto bar=[&](int a,int top,int width,int height,Color col){
        if(width>0&&height>0)p.fill_rectangle({x+a,y+top,width,height},col);
    };
    const auto& app=app_;
    if(app.mode_==1){
        std::array<unsigned,WifiView::max_ch> idx{};
        for(unsigned i=0;i<app.count();++i)idx[i]=i;
        if(app.order_) {
            // Small stable insertion sort, invalid channels remain at the bottom.
            for(unsigned i=1;i<app.count();++i){
                unsigned key=idx[i],j=i;
                auto val=[&](unsigned a){return app.data_[a].valid?1+(app.order_==1?app.avg(a):app.data_[a].peak):0;};
                while(j&&val(key)>val(idx[j-1])){idx[j]=idx[j-1];--j;}idx[j]=key;
            }
        }
        unsigned pos=0;
        for(unsigned i=0;i<app.count();++i)if(idx[i]==app.selected_)pos=i;
        unsigned start=(pos/9)*9;
        line(0,0," CH   MHz   AVG MAX BUSY");
        for(unsigned i=start;i<app.count()&&i<start+9;++i){
            unsigned ch=idx[i];const auto& v=app.data_[ch];
            std::string s=(ch==app.selected_?">":" ")+to_string_dec_uint(app.channel(ch),3,' ')+" "+to_string_dec_uint(app.mhz(ch),4,' ')+"  ";
            s+=v.valid?to_string_dec_int(app.relative(app.avg(ch)),3,' ')+" "+to_string_dec_int(app.relative(v.peak),3,' ')+" "+to_string_dec_uint(app.busy(ch),3,' ')+"%":" --  --  --";
            line(0,16+16*(i-start),s);
        }
        return;
    }
    if(app.mode_==3){
        line(0,0,"Waterfall - selected CH");
        int top=20,rh=(h-top)/WifiView::history_rows;
        for(unsigned j=0;j<app.hist_count_;++j){
            unsigned row=(app.hist_pos_+WifiView::history_rows-1-j)%WifiView::history_rows;
            for(unsigned k=0;k<WifiView::bins;++k){
                unsigned v=app.history_[row][k];
                int a=k*w/WifiView::bins,b=(k+1)*w/WifiView::bins;
                bar(a,top+j*rh,b-a,rh,Color(v, v>127?(v-128)*2:0,255-v));
            }
        }
        return;
    }
    const int plot_h=h-36, bottom=h-18;
    line(0,0,app.mode_==0?"Channel peak / avg (rel.)":"20 MHz stitched spectrum");
    bar(0,bottom,w,1,Color::grey());
    unsigned n=app.mode_==0?app.count():WifiView::bins;
    for(unsigned i=0;i<n;++i){
        const auto& v=app.data_[app.mode_==0?i:app.selected_];
        if(!v.valid)continue;
        unsigned a=i*w/n,b=(i+1)*w/n;
        unsigned mx=app.mode_==0?v.peak:v.spectrum[i];
        unsigned av=app.mode_==0?app.avg(i):mx;
        int mh=mx*plot_h/255,ah=av*plot_h/255;
        bar(a,bottom-mh,b-a>1?b-a-1:1,mh,Color::dark_yellow());
        bar(a,bottom-ah,b-a>1?b-a-1:1,ah,Color::green());
    }
    if(app.mode_==0){
        unsigned step=app.band_?5:3;
        for(unsigned i=0;i<n;i+=step)line(i*w/n,bottom+1,to_string_dec_uint(app.channel(i)));
    }else{
        line(0,bottom+1,"-10MHz");line(104,bottom+1,"0");line(184,bottom+1,"+10MHz");
    }
}
}
