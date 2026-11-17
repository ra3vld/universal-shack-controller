// UART event receiver is independent of rendering and command execution. GPL-3.0.
#pragma once
#include "modbus_rtu.hpp"
#include "uart_config.hpp"
namespace forkrot::mb {
class SerialPort {
  void *state_=nullptr;
public:
  SerialPort()=default;
  SerialPort(const SerialPort&)=delete;
  SerialPort &operator=(const SerialPort&)=delete;
#ifdef ESP_PLATFORM
  ~SerialPort();
  bool begin(unsigned port,int rx,int tx,int de,const UartConfig &line);
  bool read(Frame &frame);
  bool send(const Frame &frame);
  bool idle() const;
  uint32_t activity() const;
  uint32_t rejected() const;
#else
  bool begin(unsigned,int,int,int,const UartConfig &){return false;}
  bool read(Frame &){return false;}
  bool send(const Frame &){return false;}
  bool idle() const{return false;}
  uint32_t activity() const{return 0;}
  uint32_t rejected() const{return 0;}
#endif
};
}
