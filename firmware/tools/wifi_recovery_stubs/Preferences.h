#pragma once
#include "Arduino.h"
#include <map>
inline bool savedNetwork=true;
inline bool allowPreferencesClear=false;
inline std::map<std::string,std::string> prefStrings;
inline std::map<std::string,bool> prefBools;
inline std::map<std::string,uint32_t> prefUInts;
inline std::map<std::string,uint16_t> prefUShorts;
struct Preferences {
 bool begin(const char*,bool){return true;}
 String getString(const char* k,const char* d){
  auto it=prefStrings.find(k);
  if(it!=prefStrings.end())return it->second;
  return strcmp(k,"ssid")==0 && savedNetwork ? "test-network" : d;
 }
 bool getBool(const char* k,bool d){
  auto it=prefBools.find(k);
  return it!=prefBools.end()?it->second:d;
 }
 uint32_t getUInt(const char* k,uint32_t d){
  auto it=prefUInts.find(k);
  return it!=prefUInts.end()?it->second:d;
 }
 uint16_t getUShort(const char* k,uint16_t d){
  auto it=prefUShorts.find(k);
  return it!=prefUShorts.end()?it->second:d;
 }
 void putString(const char* k,const String& v){prefStrings[k]=v;}
 void putBool(const char* k,bool v){prefBools[k]=v;}
 void putUInt(const char* k,uint32_t v){prefUInts[k]=v;}
 void putUShort(const char* k,uint16_t v){prefUShorts[k]=v;}
 void end(){}
 void clear(){
  if(!allowPreferencesClear)abort();
  prefStrings.clear();prefBools.clear();prefUInts.clear();prefUShorts.clear();
  savedNetwork=false;
 }
};
