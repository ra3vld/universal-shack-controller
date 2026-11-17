// SPDX-License-Identifier: GPL-3.0-or-later
// ArduinoOTA wire protocol compatible with Espressif espota.py (SHA256/PBKDF2 authentication).
#include "firmware.hpp"
#include "usc/firmware.hpp"
#include "esp_http_client.h"
#include "esp_crt_bundle.h"
#include "esp_ota_ops.h"
#include "esp_app_format.h"
#include "esp_rom_md5.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "mdns.h"
#include "mbedtls/sha256.h"
#include "lwip/sockets.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include <atomic>
#include <fcntl.h>
#include <memory>
#include <sstream>
#include <cstring>
#include <cerrno>
#include <algorithm>
#include <cctype>
#include <strings.h>
namespace usc::idf {
namespace {
struct Job {std::string action,url,digest,repository,asset;};
FirmwareHooks hooks;
QueueHandle_t jobs=nullptr;
SemaphoreHandle_t guard=nullptr;
std::atomic<bool> busy{false};
std::atomic<uint32_t> received{0},total{0},armedUntil{0};
std::string phase="idle",failure,password;
JsonDocument release;
int udp=-1;
struct Lock {Lock(){xSemaphoreTake(guard,portMAX_DELAY);}~Lock(){xSemaphoreGive(guard);}};
uint32_t now(){return esp_timer_get_time()/1000;}
void stage(std::string value,std::string error={}) {Lock lock;phase=std::move(value);failure=std::move(error);}
std::string status(){Lock lock;JsonDocument d;d["state"]=phase;d["busy"]=busy.load();d["error"]=failure;d["received"]=received.load();d["total"]=total.load();d["arduinoArmed"]=int32_t(armedUntil.load()-now())>0;d["release"].set(release);std::string out;serializeJson(d,out);return out;}
esp_http_client_handle_t openUrl(std::string url,int64_t &length,bool github=false) {
 const bool secure=url.starts_with("https://");
 for(unsigned attempt=0;attempt<6;++attempt) {
  std::string location;esp_http_client_config_t cfg{};cfg.url=url.c_str();cfg.crt_bundle_attach=esp_crt_bundle_attach;cfg.timeout_ms=10000;cfg.buffer_size=4096;cfg.disable_auto_redirect=true;
  cfg.user_data=&location;cfg.event_handler=[](esp_http_client_event_t *event){if(event->event_id==HTTP_EVENT_ON_HEADER&&event->user_data&&event->header_key&&event->header_value&&!strcasecmp(event->header_key,"Location"))*static_cast<std::string *>(event->user_data)=event->header_value;return ESP_OK;};
  auto client=esp_http_client_init(&cfg);if(!client)return nullptr;
  esp_http_client_set_header(client,"User-Agent","Universal-Shack-Controller");if(github)esp_http_client_set_header(client,"Accept","application/vnd.github+json");
  if(esp_http_client_open(client,0)!=ESP_OK){esp_http_client_cleanup(client);return nullptr;}
  length=esp_http_client_fetch_headers(client);const auto status=esp_http_client_get_status_code(client);
  if(status==200){esp_http_client_set_user_data(client,nullptr);return client;}
  esp_http_client_cleanup(client);
  if((status!=301&&status!=302&&status!=303&&status!=307&&status!=308)||location.empty())return nullptr;
  if(location.starts_with("//"))location=(secure?"https:":"http:")+location;
  else if(location.starts_with('/'))location=url.substr(0,url.find('/',url.find("://")+3))+location;
  if(!validFirmwareUrl(location)||(secure&&!location.starts_with("https://")))return nullptr;
  url=std::move(location);
 }
 return nullptr;
}
std::string fetch(const std::string &url) {
 int64_t length=0;auto client=openUrl(url,length,true);if(!client)return {};
 bool ok=true;std::string body;char buffer[1024];
 while(ok&&body.size()<65536){const auto n=esp_http_client_read(client,buffer,sizeof buffer);if(n<0){ok=false;break;}if(!n)break;body.append(buffer,n);}
 ok=ok&&esp_http_client_is_complete_data_received(client);esp_http_client_cleanup(client);return ok?body:std::string{};
}
void check(const Job &job) {
 stage("checking");const auto body=fetch("https://api.github.com/repos/"+job.repository+"/releases/latest");JsonDocument info;
 if(body.empty()||deserializeJson(info,body)){stage("error","release_unavailable");return;}
 JsonDocument next;next["tag"]=info["tag_name"];next["url"]=info["html_url"];
 for(auto asset:info["assets"].as<JsonArrayConst>())if(std::string_view(asset["name"]|"")==job.asset){
  const std::string url=asset["browser_download_url"]|"",digest=asset["digest"]|"";
  if(url.starts_with("https://")&&validFirmwareUrl(url)){next["assetUrl"]=url;next["size"]=asset["size"];if(digest.starts_with("sha256:")&&hexDigest(digest.substr(7),64))next["sha256"]=digest.substr(7);}
 }
 const bool found=next["assetUrl"].is<const char *>();{Lock lock;release=std::move(next);}stage(found?"ready":"error",found?"":"release_asset_missing");
}
class Writer {
 const esp_partition_t *partition_=nullptr;esp_ota_handle_t handle_=0;
 mbedtls_sha256_context sha_{};md5_context_t md5_{};
 bool acquired_=false,header_=false;
 std::string failure_;
 public:
 Writer(){mbedtls_sha256_init(&sha_);mbedtls_sha256_starts(&sha_,0);esp_rom_md5_init(&md5_);}
 ~Writer(){if(handle_)esp_ota_abort(handle_);mbedtls_sha256_free(&sha_);if(acquired_)hooks.failed();}
 bool begin(size_t size) {
  partition_=esp_ota_get_next_update_partition(nullptr);
  if(!partition_||size>partition_->size||(!size?false:size<1024)){failure_="image_size";return false;}
  if(!hooks.begin()){failure_="update_busy_or_motion";return false;}acquired_=true;
  if(esp_ota_begin(partition_,size?size:OTA_SIZE_UNKNOWN,&handle_)!=ESP_OK){failure_="update_partition";return false;}
  received=0;total=size;stage("writing");return true;
 }
 bool write(const void *data,size_t size) {
  if(!header_){if(size<sizeof(esp_image_header_t)){failure_="image_header";return false;}esp_image_header_t h{};memcpy(&h,data,sizeof h);if(h.magic!=ESP_IMAGE_HEADER_MAGIC||h.chip_id!=ESP_CHIP_ID_ESP32P4){failure_="image_target";return false;}header_=true;}
  if(received.load()+size>partition_->size){failure_="image_size";return false;}
  mbedtls_sha256_update(&sha_,static_cast<const unsigned char *>(data),size);esp_rom_md5_update(&md5_,data,size);
  if(esp_ota_write(handle_,data,size)!=ESP_OK){failure_="image_write";return false;}received+=size;return true;
 }
 bool finish(std::string_view expected,bool md5=false) {
  std::array<unsigned char,32> sha{};std::array<unsigned char,16> digest{};mbedtls_sha256_finish(&sha_,sha.data());esp_rom_md5_final(digest.data(),&md5_);
  if(!expected.empty()&&!constantTimeEqual(md5?hex(digest):hex(sha),expected)){failure_="image_checksum";return false;}
  if(!header_||received.load()<1024){failure_="image_size";return false;}
  const auto result=esp_ota_end(handle_);handle_=0;
  if(result!=ESP_OK||esp_ota_set_boot_partition(partition_)!=ESP_OK){failure_="image_rejected";return false;}
  acquired_=false;stage("complete");return true;
 }
 const std::string &error()const{return failure_;}
};
void download(const Job &job) {
 stage("downloading");int64_t length=0;auto client=openUrl(job.url,length);bool ok=client!=nullptr;
 if(!ok){stage("error","download_http");return;}
 Writer writer;if(!writer.begin(length>0?size_t(length):0)){esp_http_client_cleanup(client);stage("error",writer.error());return;}
 auto buffer=std::make_unique<char[]>(4096);size_t pending=0;bool first=true;
 while(ok){const int n=esp_http_client_read(client,buffer.get()+pending,4096-pending);if(n<0){ok=false;break;}if(!n)break;pending+=n;
  if(first&&pending<sizeof(esp_image_header_t))continue;
  if(!writer.write(buffer.get(),pending)){ok=false;break;}pending=0;first=false;
 }
 ok=ok&&!pending&&esp_http_client_is_complete_data_received(client)&&(length<=0||received.load()==uint64_t(length));esp_http_client_cleanup(client);
 if(!ok||!writer.finish(job.digest)){stage("error",writer.error().empty()?"download_incomplete":writer.error());return;}
 vTaskDelay(pdMS_TO_TICKS(300));hooks.reboot();
}
void arduino(const sockaddr_in &host,const OtaInvitation &invitation,Writer &writer) {
 const int socketFd=socket(AF_INET,SOCK_STREAM,IPPROTO_TCP);if(socketFd<0){stage("error","arduino_socket");return;}
 timeval timeout{5,0};setsockopt(socketFd,SOL_SOCKET,SO_RCVTIMEO,&timeout,sizeof timeout);setsockopt(socketFd,SOL_SOCKET,SO_SNDTIMEO,&timeout,sizeof timeout);
 auto destination=host;destination.sin_port=htons(invitation.port);
 fcntl(socketFd,F_SETFL,O_NONBLOCK);const int connectResult=connect(socketFd,reinterpret_cast<const sockaddr *>(&destination),sizeof destination);bool ok=connectResult==0;
 if(!ok&&errno==EINPROGRESS){fd_set writable;FD_ZERO(&writable);FD_SET(socketFd,&writable);timeval wait{5,0};if(select(socketFd+1,nullptr,&writable,nullptr,&wait)>0){int error=0;socklen_t size=sizeof error;ok=getsockopt(socketFd,SOL_SOCKET,SO_ERROR,&error,&size)==0&&!error;}}
 fcntl(socketFd,F_SETFL,0);
 auto buffer=std::make_unique<char[]>(4096);size_t pending=0,left=invitation.size;bool first=true;
 while(ok&&left){const int n=recv(socketFd,buffer.get()+pending,std::min(left,size_t(4096)-pending),0);if(n<=0){ok=false;break;}left-=n;pending+=n;
  if(first&&pending<sizeof(esp_image_header_t)){const auto ack=std::to_string(n);send(socketFd,ack.data(),ack.size(),0);continue;}
  if(!writer.write(buffer.get(),pending)){ok=false;break;}pending=0;first=false;
  const auto ack=std::to_string(n);if(send(socketFd,ack.data(),ack.size(),0)!=int(ack.size())){ok=false;break;}
 }
 ok=ok&&!pending&&!left&&writer.finish(invitation.md5,true);const std::string reply=ok?"OK":"ERROR";send(socketFd,reply.data(),reply.size(),0);close(socketFd);
 if(!ok){stage("error",writer.error().empty()?"arduino_transfer":writer.error());return;}
 vTaskDelay(pdMS_TO_TICKS(300));hooks.reboot();
}
void worker(void *) {
 sockaddr_in pendingHost{};OtaInvitation invitation;std::string nonce;uint32_t challenged=0;
 for(;;){
  Job *raw=nullptr;
  if(xQueueReceive(jobs,&raw,0)==pdTRUE){std::unique_ptr<Job> job(raw);if(job->action=="check")check(*job);else download(*job);busy=false;}
  const auto until=armedUntil.load();const bool armed=until&&int32_t(until-now())>0;
  if(until&&!armed){armedUntil=0;mdns_service_remove("_arduino","_tcp");{Lock lock;password.clear();if(phase=="armed")phase="idle";}}
  if(!armed){if(!nonce.empty())nonce.clear();vTaskDelay(pdMS_TO_TICKS(20));continue;}
  sockaddr_in from{};socklen_t length=sizeof from;char bytes[512];const int n=recvfrom(udp,bytes,sizeof bytes,MSG_DONTWAIT,reinterpret_cast<sockaddr *>(&from),&length);
  if(n<=0){vTaskDelay(pdMS_TO_TICKS(10));continue;}
  const std::string data(bytes,n);
  auto respond=[&](std::string_view value){sendto(udp,value.data(),value.size(),0,reinterpret_cast<const sockaddr *>(&from),sizeof from);};
  if(busy.load()){respond("ERR: busy");continue;}
  OtaInvitation next;
  if(parseOtaInvitation(data,next)) {
   const auto *partition=esp_ota_get_next_update_partition(nullptr);if(!partition||next.size>partition->size){respond("ERR: size");continue;}
   std::array<unsigned char,32> random{};esp_fill_random(random.data(),random.size());nonce=hex(random);pendingHost=from;invitation=std::move(next);challenged=now();respond("AUTH "+nonce);continue;
  }
  if(nonce.empty()||from.sin_addr.s_addr!=pendingHost.sin_addr.s_addr||uint32_t(now()-challenged)>10000){respond("Authentication Failed");nonce.clear();continue;}
  std::istringstream input(data);std::string command,cnonce,proof,extra;input>>command>>cnonce>>proof;input>>extra;std::string pass;{Lock lock;pass=password;}
  const bool valid=command=="200"&&extra.empty()&&hexDigest(cnonce,64)&&hexDigest(proof,64)&&constantTimeEqual(arduinoOtaProof(pass,nonce,cnonce),proof);nonce.clear();
  if(!valid){respond("Authentication Failed");continue;}
  if(busy.exchange(true)){respond("ERR: busy");continue;}
  auto writer=std::make_unique<Writer>();
  if(!writer->begin(invitation.size)){respond("ERR: update busy or image size");stage("error",writer->error());busy=false;continue;}
  respond("OK");arduino(pendingHost,invitation,*writer);busy=false;
 }
}
}
bool firmwareStart(FirmwareHooks value) {
 hooks=std::move(value);guard=xSemaphoreCreateMutex();jobs=xQueueCreate(1,sizeof(Job *));if(!guard||!jobs)return false;
 udp=socket(AF_INET,SOCK_DGRAM,IPPROTO_UDP);if(udp<0)return false;
 sockaddr_in address{};address.sin_family=AF_INET;address.sin_addr.s_addr=INADDR_ANY;address.sin_port=htons(3232);
 if(bind(udp,reinterpret_cast<const sockaddr *>(&address),sizeof address)){close(udp);udp=-1;return false;}
 fcntl(udp,F_SETFL,O_NONBLOCK);return xTaskCreate(worker,"usc-update",12288,nullptr,2,nullptr)==pdPASS;
}
HttpResponse firmwareRequest(std::string_view method,std::string_view body,const Configuration &config) {
 if(!guard||udp<0)return {503,"{\"error\":\"update_service\"}"};
 if(method=="GET")return {200,status()};
 JsonDocument d;if(deserializeJson(d,body))return {400,"{\"error\":\"invalid_json\"}"};
 const std::string action=d["action"]|"";
 if(action=="arm") {
  const std::string pass=d["password"]|"";if(pass.size()<8||pass.size()>128)return {400,"{\"error\":\"ota_password_length\"}"};
  if(busy.load())return {409,"{\"error\":\"update_busy\"}"};
  {Lock lock;password=pass;}armedUntil=now()+600000;mdns_txt_item_t txt[]={{"board","esp32p4"},{"auth_upload","yes"},{"tcp_check","no"}};mdns_service_remove("_arduino","_tcp");mdns_service_add(nullptr,"_arduino","_tcp",3232,txt,3);stage("armed");return {200,status()};
 }
 if(action=="disarm"){armedUntil=0;{Lock lock;password.clear();}mdns_service_remove("_arduino","_tcp");stage("idle");return {200,status()};}
 auto job=std::make_unique<Job>();job->action=action;
 if(action=="check"){
  job->repository=config.setup["firmware"]["repository"]|"";job->asset=config.setup["firmware"]["asset"]|"universal_shack_controller-jc4880p4.bin";
  if(!validRepository(job->repository))return {400,"{\"error\":\"release_repository_not_configured\"}"};
 } else if(action=="update_url"){
  job->url=d["url"]|"";job->digest=d["sha256"]|"";std::transform(job->digest.begin(),job->digest.end(),job->digest.begin(),[](unsigned char c){return char(std::tolower(c));});
  if(!validFirmwareUrl(job->url)||(!job->digest.empty()&&!hexDigest(job->digest,64)))return {400,"{\"error\":\"update_url_or_digest\"}"};
 } else return {400,"{\"error\":\"update_action\"}"};
 if(busy.exchange(true))return {409,"{\"error\":\"update_busy\"}"};
 stage("queued");auto *raw=job.get();if(xQueueSend(jobs,&raw,0)!=pdTRUE){busy=false;return {409,"{\"error\":\"update_busy\"}"};}job.release();return {202,status()};
}
}
