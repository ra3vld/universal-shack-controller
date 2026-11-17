// SPDX-License-Identifier: GPL-3.0-or-later
#include "usc/firmware.hpp"
#include <charconv>
#include <vector>
#include <algorithm>
#include <cctype>
#ifdef ESP_PLATFORM
#include "mbedtls/sha256.h"
#else
#include <openssl/evp.h>
#endif
namespace usc {
bool hexDigest(std::string_view value,size_t length) {
 return value.size()==length&&value.find_first_not_of("0123456789abcdefABCDEF")==value.npos;
}
bool validRepository(std::string_view value) {
 const auto slash=value.find('/');return slash>0&&slash!=value.npos&&slash+1<value.size()&&value.size()<=160&&value.find('/',slash+1)==value.npos&&
 value.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_./")==value.npos&&value.find("..") ==value.npos;
}
bool validFirmwareAsset(std::string_view value) {return !value.empty()&&value.size()<=128&&value.ends_with(".bin")&&value.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_.")==value.npos;}
bool validFirmwareUrl(std::string_view value) {
 if(value.size()>4096||value.find_first_of(" \r\n\t#")!=value.npos)return false;
 const auto prefix=value.starts_with("https://")?8:value.starts_with("http://")?7:0;
 if(!prefix||value.size()<=unsigned(prefix))return false;
 const auto host=value.substr(prefix,value.find('/',prefix)-prefix);
 return !host.empty()&&host.find('@')==host.npos&&host.front()!=':';
}
bool parseOtaInvitation(std::string_view line,OtaInvitation &out) {
 while(!line.empty()&&(line.back()=='\r'||line.back()=='\n'||line.back()==' '))line.remove_suffix(1);
 if(!line.starts_with("0 "))return false;
 line.remove_prefix(2);
 auto next=[&](auto &number){const auto space=line.find(' ');if(space==line.npos)return false;auto token=line.substr(0,space);auto r=std::from_chars(token.data(),token.data()+token.size(),number);line.remove_prefix(space+1);return r.ec==std::errc{}&&r.ptr==token.data()+token.size();};
 OtaInvitation parsed;
 if(!next(parsed.port)||!next(parsed.size)||!parsed.port||parsed.port>65535||parsed.size<1024||!hexDigest(line,32))return false;
 parsed.md5=line;std::transform(parsed.md5.begin(),parsed.md5.end(),parsed.md5.begin(),[](unsigned char c){return char(std::tolower(c));});out=std::move(parsed);return true;
}
std::array<unsigned char,32> sha256(std::span<const unsigned char> bytes) {
 std::array<unsigned char,32> out{};
#ifdef ESP_PLATFORM
 mbedtls_sha256(bytes.data(),bytes.size(),out.data(),0);
#else
 unsigned length=0;EVP_Digest(bytes.data(),bytes.size(),out.data(),&length,EVP_sha256(),nullptr);
#endif
 return out;
}
std::string hex(std::span<const unsigned char> bytes) {
 constexpr char digits[]="0123456789abcdef";std::string value;value.reserve(bytes.size()*2);
 for(auto b:bytes){value+=digits[b>>4];value+=digits[b&15];}return value;
}
static auto digest(std::string_view value){return sha256({reinterpret_cast<const unsigned char *>(value.data()),value.size()});}
static auto hmac(std::string_view key,std::span<const unsigned char> value) {
 std::array<unsigned char,64> inner{},outer{};
 for(unsigned i=0;i<64;++i){const auto c=i<key.size()?unsigned(key[i]):0;inner[i]=c^0x36;outer[i]=c^0x5c;}
 std::array<unsigned char,197> bytes{};std::copy(inner.begin(),inner.end(),bytes.begin());std::copy(value.begin(),value.end(),bytes.begin()+64);const auto first=sha256(std::span(bytes).first(64+value.size()));
 std::array<unsigned char,96> result{};std::copy(outer.begin(),outer.end(),result.begin());std::copy(first.begin(),first.end(),result.begin()+64);return sha256(result);
}
std::string arduinoOtaProof(std::string_view password,std::string_view nonce,std::string_view cnonce) {
 if(!hexDigest(nonce,64)||!hexDigest(cnonce,64))return {};
 const auto passwordHash=hex(digest(password));std::string salt=std::string(nonce)+":"+std::string(cnonce);std::vector<unsigned char> block(salt.begin(),salt.end());block.insert(block.end(),{0,0,0,1});
 auto current=hmac(passwordHash,block),derived=current;
 for(unsigned i=1;i<10000;++i){current=hmac(passwordHash,current);for(unsigned j=0;j<32;++j)derived[j]^=current[j];}
 return hex(digest(hex(derived)+":"+std::string(nonce)+":"+std::string(cnonce)));
}
bool constantTimeEqual(std::string_view a,std::string_view b) {
 if(a.size()!=b.size())return false;
 unsigned difference=0;for(unsigned i=0;i<a.size();++i)difference|=unsigned(a[i])^unsigned(b[i]);return difference==0;
}
}
