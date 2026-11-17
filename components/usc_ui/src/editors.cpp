// SPDX-License-Identifier: GPL-3.0-or-later
#include "usc/setup_view.hpp"
#include <algorithm>
#include <set>
namespace usc {
JsonVariant SetupView::editDevice() {
    for (auto device : coordinator_.edit().devices.as<JsonArray>())
        if (editTarget_ == (device["id"] | "")) return device;
    return {};
}
JsonVariant SetupView::editSetting(std::string_view path) {
    if(path.starts_with("connection.")) {
        const std::string peer=editDevice()["peer"]|"";
        for(auto p:coordinator_.edit().network["peers"].as<JsonArray>())
            if(peer==(p["id"]|""))return settingValue(p,path.substr(11));
        return {};
    }
    return settingValue(editDevice(),path);
}
void SetupView::startEditor(bool layout) {
    coordinator_.begin(now_);
    if (!layout) for (auto device:coordinator_.edit().devices.as<JsonArray>()) {
        if(std::string_view(device["kind"]|"")=="tuner" &&
           (std::string_view(device["driver"]|"")=="local" || std::string_view(device["driver"]|"")=="simulation")) {
            if(device["voltage"].isNull())device["voltage"]=12.;
            if(device["meterScale"].isNull())device["meterScale"]=1000;
            if(device["meterLog"].isNull())device["meterLog"]=false;
            if(device["meterStyle"].isNull())device["meterStyle"]="bar";
            if(device["antennaNames"][0].isNull())device["antennaNames"][0]="ANT 1";
            if(device["antennaNames"][1].isNull())device["antennaNames"][1]="ANT 2";
            if(device["tuningSettings"].isNull())device["tuningSettings"].to<JsonObject>();
            if(device["antennaSettings"].isNull())device["antennaSettings"].to<JsonObject>();
            normalizeDeviceSettings(device);
        }
        auto *runtime=app_.runtime().find(device["id"]|"");
        auto *rotor=runtime?runtime->localRotator():nullptr;
        if(rotor) {
            JsonDocument defaults;deserializeJson(defaults,rotor->details(now_));
            for(auto p:defaults["settings"].as<JsonObjectConst>())
                if(device["settings"][p.key()].isNull())device["settings"][p.key()].set(p.value());
        }
    }
    editPage_ = 0;
    page(layout ? Page::LayoutList : Page::EditDevices);
}
void SetupView::changeWidget(const std::function<void(Widget &)> &change) {
    auto next = coordinator_.draft().layout;
    if (editPage_ >= next.pages.size() || editWidget_ >= next.pages[editPage_].widgets.size()) return;
    change(next.pages[editPage_].widgets[editWidget_]);
    error_ = validate(next);
    if (error_.empty()) coordinator_.edit().layout = std::move(next);
    dirty_ = true;
}
void SetupView::buildEditors() {
    if(page_>=Page::ButtonTarget){buildDigitalEditor();return;}
    if(page_==Page::DisplayOptions) {
        title(tr("Яркость экрана", "Display brightness"));auto *content=list();int y=20;
        label(content,12,y,720,std::to_string(editBrightness_)+"%",36);y+=60;
        for(int delta:{-10,10})choice(content,y,delta>0?"+10%":"-10%",false,[this,delta]{editBrightness_=std::clamp(int(editBrightness_)+delta,5,100);dirty_=true;});
        binarySwitch(content,y,tr("Автоматическая яркость","Automatic brightness"),editDisplay_["automatic"]|false,
                     tr("Нет","No"),tr("Да","Yes"),[this](bool value){editDisplay_["automatic"]=value;});
        for(auto io:coordinator_.draft().hardware["io"].as<JsonArrayConst>())if(std::string_view(io["driver"]|"")=="adc")
            for(unsigned ch=0;ch<io["pins"].size();++ch) {
                const std::string id=io["id"]|"";
                choice(content,y,"ADC GPIO "+std::to_string(io["pins"][ch].as<int>()),id==(editDisplay_["sensor"]["device"]|"")&&ch==(editDisplay_["sensor"]["channel"]|999u),
                       [this,id,ch]{editDisplay_["sensor"]["device"]=id;editDisplay_["sensor"]["channel"]=ch;});
            }
        for(const int gpio:freePins(jc4880p4Profile(),coordinator_.draft(),PinRole::Analog))
            choice(content,y,tr("Добавить ADC GPIO ","Add ADC GPIO ")+std::to_string(gpio),false,[this,gpio]{
                auto banks=coordinator_.edit().hardware["io"].as<JsonArray>();
                if(banks.isNull())banks=coordinator_.edit().hardware["io"].to<JsonArray>();
                std::string id="backlight-adc";unsigned suffix=0;
                auto exists=[&]{for(auto io:banks)if(id==(io["id"]|""))return true;return false;};
                while(exists())id="backlight-adc-"+std::to_string(++suffix);
                auto bank=banks.add<JsonObject>();bank["id"]=id;bank["driver"]="adc";bank["pins"].add(gpio);
                editDisplay_["sensor"]["device"]=id;editDisplay_["sensor"]["channel"]=0;
            });
        for(auto [key,en,ru]:{std::tuple{"minimum","Minimum","Минимум"},std::tuple{"maximum","Maximum","Максимум"}})
            for(int delta:{-5,5})choice(content,y,std::string(ru_?ru:en)+" "+std::to_string(editDisplay_[key]|15)+(delta>0?" +5%":" -5%"),false,
                [this,key,delta]{editDisplay_[key]=std::clamp((editDisplay_[key]|15)+delta,5,100);});
        for(auto [key,en,ru]:{std::tuple{"dark_adc","Capture darkness","Запомнить темноту"},std::tuple{"bright_adc","Capture light","Запомнить свет"}})
            choice(content,y,std::string(ru_?ru:en)+" / "+std::to_string(editDisplay_[key]|0),false,[this,key]{
                double raw;if(app_.sampleInput(decodeChannel(editDisplay_["sensor"]),raw)&&std::isfinite(raw))editDisplay_[key]=std::lround(raw*4095);
                else error_="backlight_sensor";
            });
        button(root_,24,421,255,48,tr("Отмена","Cancel"),132);
        button(root_,450,421,326,48,tr("Сохранить","Save"),0,true);
        actions_.back()->choose=[this]{
            editDisplay_["manual"]=editBrightness_;
            if(coordinator_.draft().hardware!=app_.config().hardware){
                coordinator_.edit().setup["backlight"].set(editDisplay_);coordinator_.edit().setup["brightness"]=editBrightness_;
                if(coordinator_.finish(now_,error_)){if(app_.restartRequested())page(Page::Restart);else openMenu();}else dirty_=true;
            }else if(app_.saveDisplay(editDisplay_.as<JsonVariantConst>(),presentationRevision_,error_))openMenu();else dirty_=true;
        };
        return;
    }
    if(page_==Page::InputProfiles) {
        title(tr("Органы ввода","Physical controls"));auto *content=list();int y=12;unsigned index=0;
        choice(content,y,tr("Добавить кнопку","Add button"),false,[this]{moveButton_=false;page(Page::ButtonTarget);});
        choice(content,y,tr("Добавить PCF8575","Add PCF8575"),false,[this]{editIo_=addButtonExpander(coordinator_.edit(),error_);if(!editIo_.empty()){addressBack_=Page::InputProfiles;page(Page::ExpanderAddress);}});
        for(auto io:coordinator_.draft().hardware["io"].as<JsonArrayConst>())if(std::string_view(io["driver"]|"")=="pcf8575") {
            const std::string id=io["id"]|"";
            choice(content,y,id+" / I2C "+std::to_string(io["address"]|32u),false,[this,id]{editIo_=id;addressBack_=Page::InputProfiles;page(Page::ExpanderAddress);});
        }
        for(auto profile:coordinator_.draft().controls.as<JsonArrayConst>()) {
            const unsigned selected=index++;
            for(unsigned b=0;b<profile["buttons"].size();++b) {
                const auto key=profile["buttons"][b];const auto ch=decodeChannel(key["channel"]);
                choice(content,y,std::string(profile["target"]|"")+" / "+std::string(key["action"]|"")+" / "+ch.device+":"+std::to_string(ch.channel),false,
                       [this,selected,b]{editInput_=selected;editButton_=b;page(Page::ButtonEdit);});
            }
            if(!profile["encoder"].isNull() || !profile["joystick"].isNull())
                choice(content,y,std::string(profile["id"]|"")+" / "+std::string(profile["target"]|""),false,[this,selected]{editInput_=selected;page(Page::InputCalibration);});
        }
        if(!index)label(content,12,20,720,tr("Добавьте энкодер или джойстик через мастер настройки.","Add an encoder or joystick using the setup wizard."),22);
        footer(112,tr("Отмена","Cancel"),5,tr("Сохранить","Save"));return;
    }
    if(page_==Page::InputCalibration) {
        auto profile=coordinator_.edit().controls[editInput_];title(std::string(profile["id"]|""));auto *content=list();int y=12;
        auto joystick=profile["joystick"];
        if(!joystick.isNull())for(const char *axis:{"x","y"})if(!joystick[axis].isNull()) {
            for(auto [point,en,ru]:{std::tuple{"minimum","Minimum","Минимум"},std::tuple{"center","Center","Центр"},std::tuple{"maximum","Maximum","Максимум"}}) {
                const double value=joystick["calibration"][axis][point]|(std::string_view(point)=="minimum"?0.:std::string_view(point)=="center"?.5:1.);
                choice(content,y,std::string(axis)+" / "+(ru_?ru:en)+": "+std::to_string(value),false,[this,axis,point]{
                    auto profile=coordinator_.edit().controls[editInput_];double raw;
                    if(app_.sampleInput(decodeChannel(profile["joystick"][axis]),raw)&&std::isfinite(raw)) {
                        auto calibration=profile["joystick"]["calibration"][axis];
                        for(auto [key,value]:{std::pair{"minimum",0.},std::pair{"center",.5},std::pair{"maximum",1.}})if(calibration[key].isNull())calibration[key]=value;
                        calibration[point]=raw;
                    }else error_="control_input_unavailable";
                });
            }
        }
        auto encoder=profile["encoder"];
        if(!encoder.isNull()) {
            for(unsigned axis=0;axis<2;++axis)choice(content,y,axis?"EL":"AZ",axis==(encoder["axis"]|0u),[this,axis]{coordinator_.edit().controls[editInput_]["encoder"]["axis"]=axis;});
            for(double step:{.1,.5,1.,5.,10.,20.,45.,90.})choice(content,y,tr("Шаг (градусы): ","Step (degrees): ")+std::to_string(step),step==(encoder["step"]|20.),[this,step]{coordinator_.edit().controls[editInput_]["encoder"]["step"]=step;});
            binarySwitch(content,y,tr("Инверсия","Reverse"),encoder["inverted"]|false,tr("Нет","No"),tr("Да","Yes"),[this](bool v){coordinator_.edit().controls[editInput_]["encoder"]["inverted"]=v;});
        }
        button(root_,24,421,255,48,tr("Назад","Back"),0);actions_.back()->choose=[this]{page(Page::InputProfiles);};
        button(root_,450,421,326,48,tr("Сохранить","Save"),5,true);return;
    }
    if (page_ == Page::Faults) {
        title(tr("Все ошибки", "All faults"));
        auto *content = list();
        auto text = faults_.empty() ? tr("Ошибок нет", "No faults") : faults_;
        label(content, 12, 12, 720, text, 22, faults_.empty() ? 0x60debd : 0xff7777);
        footer(4, tr("Закрыть", "Close"), 0, "");
        return;
    }
    if (page_ == Page::EditDevices || page_ == Page::WidgetAddDevice) {
        title(tr("Выберите устройство", "Choose a device"));
        auto *content = list(); int y = 12;
        for (auto device : coordinator_.draft().devices.as<JsonArrayConst>()) {
            const std::string id = device["id"] | "";
            choice(content, y, std::string(device["label"] | "") + " [" + id + "]", false,
                   [this, id] {
                editTarget_ = id;
                page(page_ == Page::EditDevices ? Page::SettingsGroups : Page::WidgetAddType);
            });
        }
        if (page_ == Page::WidgetAddDevice) footer(131, tr("Назад", "Back"), 0, "");
        else footer(112, tr("Отмена", "Cancel"), 5, tr("Сохранить", "Save"));
        return;
    }
    if (page_ == Page::SettingsGroups || page_ == Page::SettingsFields || page_ == Page::SettingChoices) {
        auto device = editDevice();
        const auto groupName=[this](const std::string &group){return group=="Device"?tr("Устройство","Device"):
            group=="Calibration / Калибровка"?tr("Калибровка","Calibration"):group=="Bands / Диапазоны"?tr("Диапазоны","Bands"):group;};
        title(std::string(device["label"] | "") + (page_ == Page::SettingsFields ? " / " + groupName(editGroup_) : ""));
        auto *content = list(); int y = 12;
        auto fields = deviceSettingFields(device);
        if(!device["peer"].isNull()) {
            JsonVariantConst peer;
            for(auto p:coordinator_.draft().network["peers"].as<JsonArrayConst>())
                if(std::string_view(p["id"]|"")==std::string_view(device["peer"]|""))peer=p;
            const std::string_view transport=peer["transport"]|"udp";
            auto field=[&](const char *key,const char *en,const char *ru,bool number=false,double min=0,double max=128){
                fields.push_back({std::string("connection.")+key,en,ru,number?"number":"text","","Connection / Подключение",min,max});
            };
            if(transport=="udp") {field("host","Host","Адрес");field("port","Port","Порт",true,1,65535);field("key","Peer key","Ключ");}
            if(transport=="ldg_http") {field("url","HTTP URL","HTTP URL");field("username","Username","Пользователь");field("password","Password","Пароль");}
            if(transport=="ldg_mqtt")field("baseTopic","MQTT topic","Топик MQTT");
            if(transport=="uart"||transport=="rs485") {
                field("uart","UART","UART",true,1,4);field("baud","Baud rate","Скорость UART",true,1200,2000000);
                field("tx","TX pin","Вывод TX",true,0,54);field("rx","RX pin","Вывод RX",true,0,54);
                if(transport=="rs485")field("de","DE pin","Вывод DE",true,0,54);
            }
            if(std::string_view(device["driver"]|"")=="g5500_hud")
                fields.push_back({"node","Controller node ID","ID контроллера","text","","Connection / Подключение",0,128});
            if(std::string_view(device["driver"]|"")=="usc")
                fields.push_back({"remoteDevice","Remote device ID","ID удалённого устройства","text","","Connection / Подключение",0,128});
        }
        if (page_ == Page::SettingsGroups) {
            if(std::string_view(device["kind"]|"")=="matrix" && std::string_view(device["driver"]|"")=="local")
                choice(content,y,tr("PTT / запрет TX","PTT / TX inhibit"),false,[this]{page(Page::SignalBindings);});
            std::set<std::string> groups;
            for (const auto &f : fields) if (groups.insert(f.group).second)
                choice(content, y, groupName(f.group), false, [this, group=f.group] { editGroup_ = group; page(Page::SettingsFields); });
            if (std::string_view(device["driver"] | "") != "local" &&
                std::string_view(device["driver"] | "") != "simulation")
                label(content, 12, y, 720, tr("Параметры привода задаются на сетевом контроллере.",
                       "Drive parameters are configured on the network controller."));
        } else if (page_ == Page::SettingsFields) {
            for (const auto &f : fields) if (f.group == editGroup_) {
                auto value = editSetting(f.path);
                auto name = ru_ ? f.ru : f.en;
                if (f.type == "bool") {
                    binarySwitch(content, y, name, value | false, tr("Нет", "No"), tr("Да", "Yes"),
                                 [value](bool enabled) mutable { value.set(enabled); });
                } else {
                    const std::string text = value.isNull() ? "..." : value.as<std::string>();
                    const bool secret = f.path == "connection.password" || f.path == "connection.key";
                    choice(content, y, name + ": " + (secret && !value.isNull() ? "********" : text), false, [this, f, text] {
                        editField_ = f; editPath_ = f.path; editValue_ = text == "..." ? "" : text;
                        if (f.type == "select") page(Page::SettingChoices);
                        else keyboard(editValue_, Page::SettingsFields, f.type == "number",f.path=="connection.password" || f.path=="connection.key");
                    });
                }
            }
        } else {
            std::string choices = editField_.choices;
            while (!choices.empty()) {
                auto end = choices.find('|');
                auto value = choices.substr(0, end);
                choice(content, y, value, value == editValue_, [this, value] {
                    auto target = editSetting(editPath_);
                    if (editPath_.starts_with("antennaSettings.bands.")) target.set(unsigned(std::stoul(value)));
                    else target.set(value);
                    editPath_.clear(); page(Page::SettingsFields);
                });
                if (end == choices.npos) break;
                choices.erase(0, end + 1);
            }
        }
        button(root_, 24, 421, 255, 48, tr("Назад", "Back"), 0);
        const auto back = page_ == Page::SettingsGroups ? Page::EditDevices
                         : page_ == Page::SettingsFields ? Page::SettingsGroups : Page::SettingsFields;
        actions_.back()->choose = [this, back] { page(back); };
        button(root_, 450, 421, 326, 48, tr("Сохранить", "Save"), 5, true);
        return;
    }
    auto &layout = coordinator_.edit().layout;
    editPage_ = std::min(editPage_, unsigned(layout.pages.size() - 1));
    auto &p = layout.pages[editPage_];
    if (page_ == Page::LayoutList) {
        title(tr("Раскладка / ", "Layout / ") + p.name);
        auto *content = list(); int y = 12;
        choice(content, y, tr("Добавить виджет", "Add widget"), false, [this] { page(Page::WidgetAddDevice); });
        choice(content, y, tr("Следующая страница", "Next page"), false, [this] {
            editPage_ = (editPage_ + 1) % coordinator_.draft().layout.pages.size(); dirty_ = true;
        });
        choice(content, y, tr("Добавить страницу", "Add page"), false, [this] {
            auto &l = coordinator_.edit().layout;
            if (l.pages.size() >= 16) return;
            usc::Page next; next.id = "page-" + std::to_string(now_) + "-" + std::to_string(l.pages.size());
            next.name = "Page " + std::to_string(l.pages.size()+1); l.pages.push_back(next);
            editPage_ = l.pages.size()-1; dirty_ = true;
        });
        for (unsigned i = 0; i < p.widgets.size(); ++i)
            choice(content, y, p.widgets[i].device + " / " + p.widgets[i].type, false,
                   [this, i] { editWidget_ = i; page(Page::WidgetEdit); });
        for (auto [en, ru, key] : {std::tuple{"Field columns", "Столбцов поля", 0},
                                   {"Field rows", "Строк поля", 1}, {"Visible columns", "Столбцов экрана", 2},
                                   {"Visible rows", "Строк экрана", 3}}) {
            const unsigned values[] = {p.cols,p.rows,p.viewportCols,p.viewportRows};
            for (int delta : {-1, 1})
                choice(content, y, std::string(ru_ ? ru : en) + ": " + std::to_string(values[key]) +
                       (delta > 0 ? " +" : " -"), false, [this, key, delta] {
                    auto next = coordinator_.draft().layout; auto &p = next.pages[editPage_];
                    unsigned *value[] = {&p.cols,&p.rows,&p.viewportCols,&p.viewportRows};
                    if (delta < 0 && *value[key] <= 1) return;
                    *value[key] += delta; error_ = validate(next);
                    if (error_.empty()) coordinator_.edit().layout = std::move(next);
                    dirty_ = true;
                });
        }
        if (layout.pages.size() > 1)
            choice(content, y, tr("Удалить страницу", "Remove page"), false, [this] {
                auto &pages = coordinator_.edit().layout.pages;
                pages.erase(pages.begin() + editPage_); editPage_ = 0; dirty_ = true;
            });
        footer(112, tr("Отмена", "Cancel"), 5, tr("Сохранить", "Save"));
    } else if (page_ == Page::WidgetEdit || page_ == Page::WidgetSmallOptions) {
        if (editWidget_ >= p.widgets.size()) { page(Page::LayoutList); return; }
        auto &w = p.widgets[editWidget_];
        title(w.device + " / " + w.type);
        auto *content = list(); int y = 12;
        if (page_ == Page::WidgetSmallOptions) {
            const bool parameter = w.type == "value";
            const std::string kind=editDevice()["kind"]|"";
            const auto options = parameter ? (kind=="rotator"?std::vector<std::string>{"az","el","speedAz","speedEl"}:kind=="tuner"?std::vector<std::string>{"forward","reflected","swr"}:std::vector<std::string>{"route"})
                 :kind=="rotator"?std::vector<std::string>{"stop","confirm","mode","preset"}
                 :kind=="tuner"?std::vector<std::string>{"memory_tune","full_tune","bypass","antenna","mode"}
                 :std::vector<std::string>{"route","disconnect","reset_fault"};
            for (const auto &option : options)
                choice(content, y, option, parameter ? option == w.parameter : option == name(w.action), [this, option, parameter] {
                    changeWidget([&](Widget &w) { if (parameter) w.parameter = option; else parseOp(option,w.action); });
                    page(Page::WidgetEdit);
                });
        } else {
            for (auto [text,key] : {std::pair{"X",0},{"Y",1},{"Width / Ширина",2},{"Height / Высота",3},{"Port / preset / Порт / пресет",4}})
                for (int delta : {-1,1})
                    choice(content, y, std::string(text) + (delta > 0 ? " +" : " -"), false, [this,key,delta] {
                        changeWidget([&](Widget &w) {
                            unsigned *fields[] = {&w.col,&w.row,&w.cols,&w.rows};
                            if (key == 4) { w.index = std::max(0,w.index+delta); return; }
                            if (delta < 0 && !*fields[key]) return;
                            *fields[key] += delta;
                        });
                    });
            if (w.type == "value" || w.type == "button")
                choice(content, y, tr("Функция виджета", "Widget function"), false, [this] { page(Page::WidgetSmallOptions); });
            choice(content, y, tr("Удалить виджет", "Remove widget"), false, [this] {
                auto &widgets = coordinator_.edit().layout.pages[editPage_].widgets;
                widgets.erase(widgets.begin()+editWidget_); page(Page::LayoutList);
            });
        }
        button(root_, 24, 421, 255, 48, tr("Назад", "Back"), 0);
        actions_.back()->choose = [this] { page(Page::LayoutList); };
        button(root_, 450, 421, 326, 48, tr("Сохранить", "Save"), 5, true);
    } else if (page_ == Page::WidgetAddType) {
        title(tr("Выберите виджет", "Choose a widget"));
        auto *content = list(); int y = 12;
        const std::string kind = editDevice()["kind"] | "";
        for (const auto &spec : widgetCatalog()) {
            if (spec.type != "value" && spec.type != "button" && spec.type != "status" && kind != name(spec.kind)) continue;
            choice(content, y, spec.title + " / " + std::to_string(spec.minCols) + "x" + std::to_string(spec.minRows), false,
                   [this, spec] {
                auto &p = coordinator_.edit().layout.pages[editPage_];
                auto placement = defaultWidgetPlacement(p,spec);
                while (!placement && p.rows < 64) { p.rows=std::min(64u,p.rows+3); placement=defaultWidgetPlacement(p,spec); }
                if (!placement) { error_="layout_full";dirty_=true;return; }
                Widget w; w.id="widget-"+std::to_string(now_)+"-"+std::to_string(p.widgets.size());
                w.device=editTarget_;w.type=spec.type;w.col=placement->col;w.row=placement->row;
                w.cols=placement->cols;w.rows=placement->rows;
                if(spec.type=="button")w.action=std::string_view(editDevice()["kind"]|"")=="tuner"?Op::TuneMemory:
                    std::string_view(editDevice()["kind"]|"")=="matrix"?Op::Disconnect:Op::Stop;
                w.parameter=spec.type=="value" ? (std::string_view(editDevice()["kind"]|"")=="rotator" ? "az" :std::string_view(editDevice()["kind"]|"")=="tuner"?"swr":"route") : "";
                p.widgets.push_back(w);editWidget_=p.widgets.size()-1;
                page(spec.type=="value" || spec.type=="button" ? Page::WidgetSmallOptions : Page::WidgetEdit);
            });
        }
        footer(131, tr("Назад", "Back"), 0, "");
    }
}
}
