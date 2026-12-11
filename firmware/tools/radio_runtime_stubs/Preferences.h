#pragma once
#include "Arduino.h"
#include <cstring>
#include <vector>
struct StoredPreference { char type; unsigned value; };
inline std::map<std::string,StoredPreference> preferences;
inline std::map<std::string,std::vector<uint8_t>> preferenceBlobs;
inline bool preferenceOpen=true,preferenceWrite=true;
inline bool preferenceBlobReadFailure=false;
inline size_t preferenceReads=0,preferenceBlobWrites=0;
class Preferences {
public:
 bool begin(const char*,bool){return preferenceOpen;}
 void end(){}
 bool isKey(const char* k){return preferences.count(k)||preferenceBlobs.count(k);}
 unsigned get(const char* k,char t,unsigned d){++preferenceReads;auto i=preferences.find(k);return i!=preferences.end()&&i->second.type==t?i->second.value:d;}
 bool getBool(const char* k,bool d){return get(k,'b',d);}
 uint8_t getUChar(const char* k,uint8_t d){return get(k,'c',d);}
 uint16_t getUShort(const char* k,uint16_t d){return get(k,'s',d);}
 size_t put(const char* k,char t,unsigned v){if(!preferenceWrite)return 0;preferenceBlobs.erase(k);preferences[k]={t,v};return 1;}
 size_t putBool(const char* k,bool v){return put(k,'b',v);}
 size_t putUChar(const char* k,uint8_t v){return put(k,'c',v);}
 size_t putUShort(const char* k,uint16_t v){return put(k,'s',v);}
 size_t getBytesLength(const char* k){auto i=preferenceBlobs.find(k);return preferenceBlobReadFailure||i==preferenceBlobs.end()?0:i->second.size();}
 size_t getBytes(const char* k,void* value,size_t size){auto i=preferenceBlobs.find(k);if(preferenceBlobReadFailure||i==preferenceBlobs.end()||i->second.size()>size)return 0;std::memcpy(value,i->second.data(),i->second.size());return i->second.size();}
 size_t putBytes(const char* k,const void* value,size_t size){if(!preferenceWrite)return 0;++preferenceBlobWrites;const auto* bytes=static_cast<const uint8_t*>(value);preferences.erase(k);preferenceBlobs[k]=std::vector<uint8_t>(bytes,bytes+size);return size;}
};
