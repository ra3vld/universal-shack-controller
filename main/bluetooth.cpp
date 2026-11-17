// SPDX-License-Identifier: GPL-3.0-or-later
#include "bluetooth.hpp"
#include "driver/uart.h"
#include "driver/gpio.h"
#include "esp_timer.h"
#include <atomic>
namespace usc::idf {
namespace {
int uart=-1,statePin=-1;bool discard=false;std::atomic<bool> connected{false};
std::string target,line;std::atomic<bool> disconnected{false};std::atomic<unsigned> generation{0};unsigned serial=0;
uint32_t now(){return esp_timer_get_time()/1000;}
}
bool bluetoothStart(const Configuration &c) {
 auto bt=c.network["bluetooth"];if(std::string_view(bt["mode"]|"disabled")=="disabled")return true;
 if(std::string_view(bt["mode"]|"")!="hc05")return false;
 uart=bt["uart"]|1u;statePin=bt["state"]|-1;target=bt["device"]|(c.network["legacyDevice"]|"");
 uart_config_t config{};config.baud_rate=bt["baud"]|9600u;config.data_bits=UART_DATA_8_BITS;config.stop_bits=UART_STOP_BITS_1;config.parity=UART_PARITY_DISABLE;config.flow_ctrl=UART_HW_FLOWCTRL_DISABLE;config.source_clk=UART_SCLK_DEFAULT;
 if(uart_param_config(uart_port_t(uart),&config)!=ESP_OK||uart_set_pin(uart_port_t(uart),bt["tx"],bt["rx"],UART_PIN_NO_CHANGE,UART_PIN_NO_CHANGE)!=ESP_OK||uart_driver_install(uart_port_t(uart),1024,1024,0,nullptr,0)!=ESP_OK)return false;
 if(statePin>=0)gpio_set_direction(gpio_num_t(statePin),GPIO_MODE_INPUT);
 return true;
}
void bluetoothPoll(const std::function<void(std::string_view,std::string_view)> &receive) {
 if(uart<0)return;
 auto emit=[&](std::string_view input,bool reset=false){JsonDocument d;d["device"]=target;d["input"]=input;d["datagram"]=false;d["reset"]=reset;d["expires"]=now()+1000;std::string data;serializeJson(d,data);receive("legacy:spp:"+std::to_string(generation)+":"+std::to_string(++serial),data);};
 const bool active=statePin<0||gpio_get_level(gpio_num_t(statePin));
 if(active!=connected){if(!active){disconnected=true;uart_flush_input(uart_port_t(uart));}connected=active;line.clear();discard=false;++generation;emit("",true);}
 if(!connected)return;
 uint8_t bytes[128];const int count=uart_read_bytes(uart_port_t(uart),bytes,sizeof bytes,0);
 for(int i=0;i<count;++i){if(!connected)continue;const char c=bytes[i];
  if(c=='\r'||c=='\n'){if(!discard&&!line.empty())emit(line);line.clear();discard=false;}
  else if(line.size()<512&&!discard)line+=c;else{discard=true;line.clear();}
 }
}
bool bluetoothCurrent(std::string_view peer){return connected.load()&&peer.starts_with("legacy:spp:"+std::to_string(generation.load())+":");}
bool bluetoothDisconnected(){return disconnected.exchange(false);}
const std::string &bluetoothTarget(){return target;}
bool bluetoothSend(std::string_view peer,std::string_view data) {
 if(!peer.starts_with("legacy:spp:"))return false;
 if(connected&&peer.starts_with("legacy:spp:"+std::to_string(generation)+":")&&!data.empty())uart_write_bytes(uart_port_t(uart),data.data(),data.size());
 return true;
}
}
