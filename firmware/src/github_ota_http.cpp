// LAN-only, authenticated companion to /update. No outbound network on the MCU.
#ifdef ARDUINO_ARCH_ESP32
#include "github_ota_http.h"
#include "ota_verify.h"
#include "ota_identity.h"
#include "ota_script.h"
#include <Arduino.h>
#include <WebServer.h>
#include <esp_chip_info.h>
#include <esp_flash.h>
#include <esp_ota_ops.h>
#include <esp_random.h>
#include <sdkconfig.h>

namespace GithubOta {
namespace {
WebServer* web;
bool (*authenticate)();
string boot;
constexpr const char* contractHeader = "X-OpenHop-Manifest";
constexpr const char* sessionHeader = "X-OpenHop-Boot";

struct Transfer {
    bool started=false, writing=false, complete=false;
    const char* error=nullptr;
    esp_ota_handle_t handle=0;
    const esp_partition_t* slot=nullptr;
    size_t received=0;
    Manifest manifest;
    void fail(const char* why) {
        if (writing) esp_ota_abort(handle);
        writing=complete=false;
        error=why;
    }
};
Transfer tx;

Target target() {
    const auto* next=esp_ota_get_next_update_partition(nullptr);
    esp_chip_info_t info{};
    esp_chip_info(&info);
    return {OPENHOP_ENV,versionTag(),CONFIG_IDF_FIRMWARE_CHIP_ID,info.revision,next ? next->size : 0u};
}

void reply(int status, const char* text) {
    web->sendHeader("Cache-Control","no-store");
    web->send(status,"text/plain",text);
}

void status() {
    if (!authenticate()) return;
    const Target t=target();
    const auto* current=esp_ota_get_running_partition();
    esp_app_desc_t description{};
    if (!current || esp_ota_get_partition_description(current,&description)!=ESP_OK) {
        reply(503,"Cannot identify running image");
        return;
    }
    // Sample internal RAM before building the response. No PSRAM in these
    // readings and no background sampling task or history buffer.
    const uint32_t freeHeap=ESP.getFreeHeap(), minHeap=ESP.getMinFreeHeap();
    const uint32_t largest=ESP.getMaxAllocHeap();
    // Only build-controlled strings; no IP, host, credentials or device ID.
    String msg=String("{\"env\":\"")+OPENHOP_ENV+"\",\"version\":\""+versionTag()+
        "\",\"identity\":\""+identity()+"\",\"boot\":\""+boot.c_str()+"\",\"elf\":\""+
        encode(description.app_elf_sha256,32).c_str()+"\",\"chip\":"+String(t.chip)+
        ",\"revision\":"+String(t.revision)+",\"room\":"+String(t.room)+
        ",\"heap_free\":"+String(freeHeap)+",\"heap_min\":"+String(minHeap)+
        ",\"heap_largest\":"+String(largest)+
        ",\"slot\":"+String(current->address)+",\"trusted\":"+(sizeof(OPENHOP_OTA_KEY)==131?"true":"false")+"}";
    web->sendHeader("Cache-Control","no-store");
    web->send(200,"application/json",msg);
}

// Hash real installed bytes, not the reference bundle of the installed tag.
// No staging allocation proportional to the app size. A different loader,
// including an encrypted/unreadable layout, requires manual qualification.
bool matches(const esp_partition_t* part, size_t address, size_t length, const string& expected) {
    Sha256 sha;
    uint8_t buf[384], digest[32];
    for (size_t offset=0;offset<length;offset+=sizeof(buf)) {
        size_t n=std::min(sizeof(buf),length-offset);
        esp_err_t err=part ? esp_partition_read(part,offset,buf,n) :
                             esp_flash_read(nullptr,buf,address+offset,n);
        if (err!=ESP_OK || !sha.add(buf,n)) return false;
        if ((offset % (sizeof(buf)*32))==0) yield();
    }
    return sha.finish(digest) && encode(digest,32)==expected;
}

bool sameBoot() {
    const auto origin=web->header("Origin");
    const auto host=web->hostHeader();
    return host.length() && (origin==String("http://")+host || origin==String("https://")+host) &&
           web->header(sessionHeader)==boot.c_str();
}

const char* admission(Manifest& m) {
    if (!sameBoot()) return "Origin or boot changed. Reload this modem.";
    const String value=web->header(contractHeader);
    if (!value.length() || value.length()>512) return "Missing or invalid release metadata";
    const string record(value.c_str(),value.length());
    if (!parse(record,target(),m)) return "Not a newer compatible build for this modem";
    if (!authentic(record,m,OPENHOP_OTA_KEY)) return "Release signature not trusted";
    constexpr size_t bootAddr=CONFIG_BOOTLOADER_OFFSET_IN_FLASH;
    constexpr size_t tableAddr=CONFIG_PARTITION_TABLE_OFFSET;
    if (bootAddr+m.bootSize>tableAddr || !matches(nullptr,bootAddr,m.bootSize,m.bootSha) ||
        !matches(nullptr,tableAddr,m.tableSize,m.tableSha)) return "Bootloader or partitions differ; no web install";
    const auto* running=esp_ota_get_running_partition();
    if (!running || esp_ota_get_boot_partition()!=running) return "Another image is pending restart";
    return nullptr;
}

void preflight() {
    if (!authenticate()) return;
    Manifest m;
    const char* problem=admission(m);
    reply(problem ? 409 : 200,problem ? problem : "verified");
}

void receive() {
    // Arduino routes both raw and multipart input through the upload callback.
    if (!web->header("Content-Type").startsWith("multipart/form-data;")) return;
    HTTPUpload& u=web->upload();
    switch (u.status) {
    case UPLOAD_FILE_START:
        if (tx.started) { tx.fail("Only one file allowed"); return; }
        tx.started=true;
        if (!authenticate()) { tx.fail("Authorization failed"); return; }
        if (u.name!="firmware") { tx.fail("Expected firmware field"); return; }
        if (const char* error=admission(tx.manifest)) { tx.fail(error); return; }
        tx.slot=esp_ota_get_next_update_partition(nullptr);
        if (!tx.slot || tx.slot==esp_ota_get_running_partition() ||
            esp_ota_begin(tx.slot,OTA_WITH_SEQUENTIAL_WRITES,&tx.handle)!=ESP_OK) {
            tx.fail("Inactive slot unavailable"); return;
        }
        tx.writing=true;
        break;
    case UPLOAD_FILE_WRITE:
        if (!tx.writing || !u.currentSize) return;
        if (tx.complete || u.currentSize>tx.manifest.size-tx.received ||
            (!tx.received && u.buf[0]!=0xe9) || esp_ota_write(tx.handle,u.buf,u.currentSize)!=ESP_OK) {
            tx.fail("Invalid application or write error"); return;
        }
        tx.received+=u.currentSize;
        break;
    case UPLOAD_FILE_END:
        if (!tx.writing) return;
        if (tx.received!=tx.manifest.size || tx.received!=u.totalSize) tx.fail("Wrong application size");
        else tx.complete=true;
        break;
    case UPLOAD_FILE_ABORTED:
        tx.fail("Upload interrupted");
        break;
    }
}

void finish() {
    if (!authenticate()) return;
    if (!sameBoot() || !tx.complete || !tx.writing) {
        reply(409,tx.error ? tx.error : "No complete signed application");
        return;
    }
    tx.writing=false; // esp_ota_end consumes the handle, even on failure
    if (esp_ota_end(tx.handle)!=ESP_OK || !matches(tx.slot,0,tx.received,tx.manifest.sha)) {
        reply(422,"Application validation or flash readback failed"); return;
    }
    if (esp_ota_set_boot_partition(tx.slot)!=ESP_OK) {
        reply(500,"Could not select validated image"); return;
    }
    reply(200,"rebooting");
    delay(500);
    ESP.restart();
}
} // namespace

// WebServer handles one request synchronously. A parser error can skip finish().
void discardIncomplete() {
    if (!tx.started) return;
    if (tx.writing) esp_ota_abort(tx.handle);
    tx=Transfer{};
}

void bind(WebServer& server, bool (*auth)()) {
    web=&server;
    authenticate=auth;
    uint8_t random[16];
    esp_fill_random(random,sizeof(random));
    boot=encode(random,sizeof(random));
    const char* keys[]={"Origin","Content-Type",contractHeader,sessionHeader};
    web->collectHeaders(keys,4);
    web->on("/ota.js",HTTP_GET,[](){
        if (!authenticate()) return;
        web->sendHeader("Cache-Control","private, no-cache");
        web->sendHeader("Content-Encoding","gzip");
        web->send_P(200,"application/javascript",reinterpret_cast<const char*>(otaScript),sizeof(otaScript));
    });
    web->on("/api/ota",HTTP_GET,status);
    web->on("/api/ota/check",HTTP_POST,preflight);
    web->on("/api/ota/install",HTTP_POST,finish,receive);
}
} // namespace GithubOta
#endif
