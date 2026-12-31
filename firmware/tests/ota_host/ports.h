// Host-only ESP-IDF/WebServer boundary for the actual production route callbacks.
#pragma once
#include <cassert>
#include <cstdint>
#include <cstring>
#include <functional>
#include <map>
#include <vector>
#include <string>
#include <fstream>
#include <iostream>
struct String:std::string {
    using std::string::string;
    String(const std::string& s):std::string(s){}
    explicit String(uint32_t n):std::string(std::to_string(n)){}
    bool startsWith(const char* s) const {return rfind(s,0)==0;}
};
struct {
    int restarts=0;
    void restart(){restarts++;}
    uint32_t getFreeHeap(){return 81112;}
    uint32_t getMinFreeHeap(){return 56320;}
    uint32_t getMaxAllocHeap(){return 40000;}
} ESP;
void delay(int){} void yield(){}
enum Method{HTTP_GET,HTTP_POST};
enum Stage{UPLOAD_FILE_START,UPLOAD_FILE_WRITE,UPLOAD_FILE_END,UPLOAD_FILE_ABORTED};
struct HTTPUpload {Stage status; String name="firmware"; uint8_t buf[1436]; size_t currentSize=0,totalSize=0;};
struct WebServer {
    using Fn=std::function<void()>;
    std::map<String,String> headers;
    std::map<String,Fn> routes;
    Fn body;
    HTTPUpload data{};
    int code=0;
    String result;
    void on(const char* path, Method, Fn f, Fn uploadFn={}){routes[path]=f;if(uploadFn)body=uploadFn;}
    void collectHeaders(const char**,int){}
    String header(const char* name){return headers[name];}
    String hostHeader(){return "127.0.0.1";}
    HTTPUpload& upload(){return data;}
    void sendHeader(const char*,const char*){}
    void send(int c,const char*,const String& b){code=c;result=b;}
    void send_P(int,const char*,const char*,size_t){}
};
constexpr int ESP_OK=0, OTA_WITH_SEQUENTIAL_WRITES=0;
struct esp_partition_t {uint32_t address,size;};
struct esp_chip_info_t {uint16_t revision;};
struct esp_app_desc_t {uint8_t app_elf_sha256[32];};
using esp_ota_handle_t=unsigned;
using esp_err_t=int;
const esp_partition_t running{0x10000,1310720},nextPart{0x150000,1310720};
unsigned opens=0,aborts=0,activations=0;bool writing=false,fault=false;
std::string loader,table,staged;
void esp_fill_random(void* b,size_t n){std::memset(b,0x55,n);}
void esp_chip_info(esp_chip_info_t* info){info->revision=1;}
const auto* esp_ota_get_running_partition(){return &running;}
const auto* esp_ota_get_boot_partition(){return &running;}
const auto* esp_ota_get_next_update_partition(const void*){return &nextPart;}
int esp_ota_get_partition_description(const esp_partition_t*,esp_app_desc_t*){return 0;}
int esp_flash_read(void*,void* p,size_t pos,size_t n){
    auto& bytes=pos<0x8000?loader:table;
    if(pos>=0x8000)pos-=0x8000;
    if(pos+n>bytes.size())return 1;
    std::memcpy(p,bytes.data()+pos,n);return 0;
}
int esp_partition_read(const esp_partition_t* slot,size_t pos,void* p,size_t n){
    assert(slot==&nextPart && pos+n<=staged.size());std::memcpy(p,staged.data()+pos,n);return 0;
}
int esp_ota_begin(const esp_partition_t* slot,int,unsigned* h){assert(!writing&&slot==&nextPart);writing=true;*h=++opens;staged.clear();return 0;}
int esp_ota_write(unsigned h,uint8_t* b,size_t n){assert(writing&&h==opens);if(fault)return 1;staged.append((const char*)b,n);return 0;}
int esp_ota_abort(unsigned h){assert(writing&&h==opens);writing=false;aborts++;return 0;}
int esp_ota_end(unsigned h){assert(writing&&h==opens);writing=false;return 0;}
int esp_ota_set_boot_partition(const esp_partition_t* slot){assert(!writing&&slot==&nextPart);activations++;return 0;}
#define CONFIG_BOOTLOADER_OFFSET_IN_FLASH 0
#define CONFIG_PARTITION_TABLE_OFFSET 0x8000
#define CONFIG_IDF_FIRMWARE_CHIP_ID 9
