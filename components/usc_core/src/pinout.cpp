// SPDX-License-Identifier: GPL-3.0-or-later
#include "usc/pinout.hpp"
namespace usc {
ChipPinout chipPinout(std::string_view driver,unsigned bank) {
    ChipPinout result;std::vector<std::string> labels;
    if(driver=="pcf8575") {
        result.name="PCF8575";result.package="SSOP/TSSOP24";
        labels={"INT","A1","A2","P00","P01","P02","P03","P04","P05","P06","P07","GND",
                "P10","P11","P12","P13","P14","P15","P16","P17","A0","SCL","SDA","VCC"};
    } else if(driver=="pca9685") {
        result.name="PCA9685";result.package="TSSOP28";
        labels={"A0","A1","A2","A3","A4","LED0","LED1","LED2","LED3","LED4","LED5","LED6","LED7","GND",
                "LED8","LED9","LED10","LED11","LED12","LED13","LED14","LED15","OE","A5","EXTCLK","SCL","SDA","VDD"};
    } else if(driver=="74hc595") {
        result.name="74HC595 / U"+std::to_string(bank+1);result.package="DIP/SOIC16";
        labels={"QB","QC","QD","QE","QF","QG","QH","GND","QH'","SRCLR","SRCLK","RCLK","OE","SER","QA","VCC"};
    }
    for(unsigned i=0;i<labels.size();++i) {
        int channel=-1;
        if(driver=="pcf8575")channel=i>=3&&i<=10?int(i-3):i>=12&&i<=19?int(i-4):-1;
        if(driver=="pca9685")channel=i>=5&&i<=12?int(i-5):i>=14&&i<=21?int(i-6):-1;
        if(driver=="74hc595")channel=i<7?int(bank*8+i+1):i==14?int(bank*8):-1;
        result.pins.push_back({i+1,labels[i],channel});
    }
    return result;
}
}
