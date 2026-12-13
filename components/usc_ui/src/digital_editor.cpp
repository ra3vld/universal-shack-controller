// SPDX-License-Identifier: GPL-3.0-or-later
#include "usc/setup_view.hpp"
#include "usc/inputs.hpp"
#include <algorithm>
namespace usc {
Configuration &SetupView::digitalConfig(){return digitalBack_==Page::Pinout?proposal_.config:coordinator_.edit();}
void SetupView::openDigital(JsonVariantConst locator,Page back){digitalLocator_.set(locator);digitalBack_=back;page(Page::DigitalPicker);}
void SetupView::buildDigitalEditor() {
    if(page_==Page::DigitalPicker) {
        title(tr("Выберите канал","Choose a channel"));auto &config=digitalConfig();
        auto binding=digitalBinding(config,digitalLocator_);const auto current=decodeChannel(binding);
        const bool input=std::string_view(digitalLocator_["signal"]|"")!="inhibit";
        JsonVariantConst descriptor;for(auto io:config.hardware["io"].as<JsonArrayConst>())if(current.device==(io["id"]|""))descriptor=io;
        const bool diagram=expanderDiagram(root_,442,74,descriptor,current.channel);auto *content=list();if(diagram)lv_obj_set_width(content,390);
        int y=12;
        auto *add=choice(content,y,tr("Добавить PCF8575","Add PCF8575"),false,[this]{editIo_=addButtonExpander(digitalConfig(),error_);if(!editIo_.empty()){addressBack_=Page::DigitalPicker;page(Page::ExpanderAddress);}});if(diagram)lv_obj_set_width(add,366);
        for(const auto &v:digitalChoices(config,input,current,board_)) {
            const bool selected=v.channel.device==current.device && v.channel.channel==current.channel;
            auto *b=choice(content,y,v.label+(v.used?tr(" / занят"," / used"):""),selected,[this,selection=v.channel,input]{
                auto &c=digitalConfig();auto binding=digitalBinding(c,digitalLocator_);
                if(assignDigital(c,binding,selection,input,!input,board_,error_)) {
                    if(digitalBack_==Page::Pinout) {
                        auto &w=proposal_.wiring[selectedWire_];auto ch=decodeChannel(binding);w.gpio=-1;
                        for(auto io:c.hardware["io"].as<JsonArrayConst>())if(ch.device==(io["id"]|"") && std::string_view(io["driver"]|"")=="gpio")w.gpio=io["pins"][ch.channel]|-1;
                    }
                    page(digitalBack_);
                }
            });
            if (diagram) lv_obj_set_width(b, 366);
            if (v.used) lv_obj_add_state(b, LV_STATE_DISABLED);
        }
        button(root_,24,421,360,48,tr("Назад","Back"),0);actions_.back()->choose=[this]{page(digitalBack_);};return;
    }
    if(page_==Page::ExpanderAddress) {
        title(editIo_+tr(" / адрес I2C"," / I2C address"));auto &c=addressBack_==Page::DigitalPicker?digitalConfig():coordinator_.edit();
        JsonVariant selected;for(auto io:c.hardware["io"].as<JsonArray>())if(editIo_==(io["id"]|""))selected=io;
        auto *content=list();int y=12;
        for(unsigned address=32;address<=39;++address) {
            bool busy=false;for(auto io:c.hardware["io"].as<JsonArrayConst>())if(editIo_!=(io["id"]|"") && std::string_view(selected["bus"]|"")==std::string_view(io["bus"]|"") && address==(io["address"]|0u))busy=true;
            auto *b=choice(content,y,"I2C "+std::to_string(address)+(busy?tr(" / занят"," / used"):""),address==(selected["address"]|0u),[selected,address]()mutable{selected["address"]=address;});if(busy)lv_obj_add_state(b,LV_STATE_DISABLED);
        }
        button(root_,24,421,360,48,tr("Назад","Back"),0);actions_.back()->choose=[this]{page(addressBack_);};return;
    }
    if(page_==Page::ButtonTarget) {
        title(tr("Устройство для кнопки","Button target"));auto *content=list();int y=12;
        for(auto d:coordinator_.draft().devices.as<JsonArrayConst>()) {
            const std::string target=d["id"]|"";
            choice(content,y,std::string(d["label"]|"")+" ["+target+"]",false,[this,target]{
                auto &c=coordinator_.edit();std::string id;
                if(moveButton_)id=moveControlButton(c,c.controls[editInput_]["id"]|"",editButton_,target,error_);
                else id=addControlButton(c,target,board_,error_);
                if(!error_.empty())return;
                for(unsigned i=0;i<c.controls.size();++i)if(id==(c.controls[i]["id"]|"")){editInput_=i;editButton_=c.controls[i]["buttons"].size()-1;}
                page(Page::ButtonEdit);
            });
        }
        button(root_,24,421,360,48,tr("Назад","Back"),0);actions_.back()->choose=[this]{page(moveButton_?Page::ButtonEdit:Page::InputProfiles);};return;
    }
    if(page_==Page::ButtonEdit) {
        auto &c=coordinator_.edit();auto profile=c.controls[editInput_];JsonVariant key=profile["buttons"][editButton_];
        const std::string target=profile["target"]|"";title(tr("Настройка кнопки","Edit button"));auto *content=list();int y=12;
        choice(content,y,tr("Устройство: ","Device: ")+target,false,[this]{moveButton_=true;page(Page::ButtonTarget);});
        const auto channel=decodeChannel(key["channel"]);
        choice(content,y,tr("Канал: ","Channel: ")+channel.device+" / "+std::to_string(channel.channel),false,[this]{
            JsonDocument locator;locator["profile"]=coordinator_.edit().controls[editInput_]["id"];locator["index"]=editButton_;openDigital(locator,Page::ButtonEdit);
        });
        binarySwitch(content,y,tr("Нажатие замыкает на GND","Pressed connects to GND"),channel.inverted,tr("Нет","No"),tr("Да","Yes"),[key](bool value)mutable{key["channel"]["inverted"]=value;});
        const std::string action=key["action"]|"";
        for(const auto &a:buttonActions(c,target))choice(content,y,tr("Действие: ","Action: ")+a,action==a,[key,a]()mutable{key["action"]=a;key["index"]=0;key["input"]=0;});
        const auto count=buttonValues(c,target,action);if(count>1)numberChoices(content,y,tr("Параметр действия","Action value"),(key["index"]|0u)+1,count,[key](unsigned value)mutable{key["index"]=value-1;});
        const auto inputs=buttonValues(c,target,action,true);if(inputs>1)numberChoices(content,y,tr("Вход матрицы","Matrix input"),(key["input"]|0u)+1,inputs,[key](unsigned value)mutable{key["input"]=value-1;});
        choice(content,y,tr("Удалить кнопку","Remove button"),false,[this,channel]{auto &c=coordinator_.edit();c.controls[editInput_]["buttons"].as<JsonArray>().remove(editButton_);releaseDigital(c,channel);page(Page::InputProfiles);});
        button(root_,24,421,360,48,tr("Назад","Back"),0);actions_.back()->choose=[this]{page(Page::InputProfiles);};return;
    }
    if(page_==Page::SignalBindings) {
        auto d=editDevice();title("PTT / TX inhibit");auto *content=list();int y=12;
        for(const char *signal:{"ptt","inhibit"}) {
            const bool input=std::string_view(signal)=="ptt";const char *flag=input?"requirePtt":"useInhibit";
            const bool enabled=d["matrix"][flag]|true;
            binarySwitch(content,y,signal,enabled,tr("Нет","No"),tr("Подключить","Connected"),[this,signal,flag,input](bool value){
                auto d=editDevice();auto &c=coordinator_.edit();if(value) {
                    auto options=digitalChoices(c,input,{},board_);auto found=std::find_if(options.begin(),options.end(),[](const auto &v){return !v.used;});
                    const unsigned count=d["matrix"]["inputs"]|1u;
                    // Work on a copy so allocation failure cannot leave partial bindings.
                    auto next=c;JsonVariant device;for(auto item:next.devices.as<JsonArray>())if(editTarget_==(item["id"]|""))device=item;
                    if(found==options.end()){error_="no_free_input_channel";return;}
                    for(unsigned i=0;i<count;++i) {
                        auto choices=digitalChoices(next,input,{},board_);auto free=std::find_if(choices.begin(),choices.end(),[](const auto &v){return !v.used;});
                        if(free==choices.end()){error_="no_free_input_channel";return;}
                        auto selection=free->channel;selection.inverted=input;
                        if(!assignDigital(next,device[signal].add<JsonObject>(),selection,input,!input,board_,error_))return;
                    }
                    device["matrix"][flag]=true;c=std::move(next);
                } else {
                    std::vector<Channel> old;
                    const auto channels = d[signal].as<JsonArrayConst>();
                    for (auto ch : channels) old.push_back(decodeChannel(ch));
                    d[signal].to<JsonArray>();
                    d["matrix"][flag] = false;
                    for (const auto &ch : old) releaseDigital(c, ch);
                }
            });
            for(unsigned i=0;i<d[signal].size();++i) {
                auto binding=d[signal][i];const auto ch=decodeChannel(binding);
                choice(content,y,std::string(signal)+" "+std::to_string(i+1)+" / "+ch.device+":"+std::to_string(ch.channel),false,[this,signal,i]{JsonDocument locator;locator["device"]=editTarget_;locator["signal"]=signal;locator["index"]=i;openDigital(locator,Page::SignalBindings);});
                binarySwitch(content,y,std::string(signal)+tr(" активен LOW"," active LOW"),ch.inverted,"HIGH","LOW",[this,signal,i](bool inverted){JsonDocument locator;locator["device"]=editTarget_;locator["signal"]=signal;locator["index"]=i;auto &c=coordinator_.edit();auto binding=digitalBinding(c,locator);auto selected=decodeChannel(binding);selected.inverted=inverted;assignDigital(c,binding,selected,std::string_view(signal)=="ptt",std::string_view(signal)=="inhibit",board_,error_);});
            }
        }
        button(root_,24,421,360,48,tr("Назад","Back"),0);actions_.back()->choose=[this]{page(Page::SettingsGroups);};return;
    }
}
} // namespace usc
