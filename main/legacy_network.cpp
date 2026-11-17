// SPDX-License-Identifier: GPL-3.0-or-later
#include "legacy_network.hpp"
#include "esp_timer.h"
#include "lwip/sockets.h"
#include <fcntl.h>
#include <map>
#include <vector>
#include <tuple>
#include <algorithm>
namespace usc::idf {
namespace {
struct Socket { int fd=-1; bool tcp=false; int client=-1; uint32_t connection=0; std::string line; };
struct ReplyRoute { int fd; bool tcp; sockaddr_in address; uint32_t expires,connection; };
std::vector<Socket> sockets;
std::map<std::string,ReplyRoute> routes;
std::string target;
int reportFd=-1;sockaddr_in reportAddress{};
uint32_t serial=0;
uint32_t now() { return esp_timer_get_time()/1000; }
}
bool legacyStart(const Configuration &c) {
    const std::string host=c.network["reportHost"]|"";
    if(!host.empty()){
        reportFd=socket(AF_INET,SOCK_DGRAM,IPPROTO_UDP);if(reportFd<0)return false;
        fcntl(reportFd,F_SETFL,O_NONBLOCK);reportAddress.sin_family=AF_INET;
        reportAddress.sin_addr.s_addr=inet_addr(host.c_str());reportAddress.sin_port=htons(c.network["reportPort"]|12040u);
    }
    target=c.network["legacyDevice"]|"";
    if(target.empty())return true;
    for(auto [key,port,tcp]:{std::tuple{"n1mmPort",12040,false},{"pstPort",1234,false},
                              {"gs232Port",4533,true},{"rotctldPort",4534,true}}) {
        const auto selected=c.network[key]|unsigned(port);
        if(!selected)continue;
        const int fd=socket(AF_INET,tcp?SOCK_STREAM:SOCK_DGRAM,tcp?IPPROTO_TCP:IPPROTO_UDP);
        if(fd<0)return false;
        sockaddr_in address{};address.sin_family=AF_INET;address.sin_addr.s_addr=INADDR_ANY;address.sin_port=htons(selected);
        if(bind(fd,reinterpret_cast<sockaddr *>(&address),sizeof address) || (tcp && listen(fd,1))) { close(fd);return false; }
        fcntl(fd,F_SETFL,O_NONBLOCK);sockets.push_back({fd,tcp,-1,0,{}});
    }
    return true;
}
void legacyPoll(char *buffer,size_t capacity,const std::function<void(std::string_view,std::string_view)> &receive) {
    const auto time=now();
    std::erase_if(routes,[&](const auto &p){return int32_t(time-p.second.expires)>=0;});
    auto emit=[&](Socket &s,std::string_view input,const sockaddr_in &from) {
        if(routes.size()>=64 || input.empty())return;
        const auto id="legacy:"+std::to_string(++serial);
        routes[id]={s.tcp?s.client:s.fd,s.tcp,from,time+2000,s.connection};
        JsonDocument d;d["device"]=target;d["input"]=input;d["datagram"]=!s.tcp;d["expires"]=time+1000;
        std::string bytes;serializeJson(d,bytes);receive(id,bytes);
    };
    auto reset=[&] {
        JsonDocument d;d["device"]=target;d["reset"]=true;d["expires"]=time+1000;
        std::string bytes;serializeJson(d,bytes);receive("legacy:reset",bytes);
    };
    for(auto &s:sockets) {
        sockaddr_in from{};socklen_t length=sizeof from;
        if(!s.tcp) {
            const int n=recvfrom(s.fd,buffer,std::min(capacity,size_t(4096)),0,reinterpret_cast<sockaddr *>(&from),&length);
            if(n>0)emit(s,{buffer,size_t(n)},from);
            continue;
        }
        if(s.client<0){s.client=accept(s.fd,nullptr,nullptr);if(s.client>=0){fcntl(s.client,F_SETFL,O_NONBLOCK);++s.connection;s.line.clear();reset();}}
        if(s.client<0)continue;
        const int n=recv(s.client,buffer,std::min(capacity,size_t(512)),0);
        if(!n){reset();close(s.client);s.client=-1;s.line.clear();continue;}
        for(int i=0;i<n;++i) {
            if(buffer[i]=='\r'||buffer[i]=='\n'){if(!s.line.empty()){emit(s,s.line,from);s.line.clear();}}
            else if(s.line.size()<512)s.line+=buffer[i];
            else {close(s.client);s.client=-1;s.line.clear();break;}
        }
    }
}
bool legacyReport(std::string_view bytes) {
    return reportFd>=0&&sendto(reportFd,bytes.data(),bytes.size(),MSG_DONTWAIT,reinterpret_cast<const sockaddr *>(&reportAddress),sizeof reportAddress)==int(bytes.size());
}
bool legacySend(std::string_view peer,std::string_view bytes) {
    if(!peer.starts_with("legacy:"))return false;
    auto found=routes.find(std::string(peer));if(found==routes.end())return true;
    const auto route=found->second;routes.erase(found);
    if(bytes.empty() || int32_t(now()-route.expires)>=0)return true;
    if(route.tcp) {
        for(const auto &s:sockets)if(s.client==route.fd && s.connection==route.connection)
            send(route.fd,bytes.data(),bytes.size(),MSG_DONTWAIT);
    } else sendto(route.fd,bytes.data(),bytes.size(),0,reinterpret_cast<const sockaddr *>(&route.address),sizeof route.address);
    return true;
}
}
