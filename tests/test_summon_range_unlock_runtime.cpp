#include <cassert>
#include <cstdint>
#include <cstring>
#include <cstdio>
#include <map>
#include <string>
#include "summon_range_unlock_pure.h"
using portMUX_TYPE=int;using esp_err_t=int;
constexpr int portMUX_INITIALIZER_UNLOCKED=0,pdTRUE=1,ESP_OK=0,ESP_ERR_TIMEOUT=0x107,ESP_ERR_INVALID_STATE=0x103;
constexpr uint8_t CAN_TX_FRESH_VH=2;constexpr int CAN_TX_TRACE_SOURCE_DEFAULT=0;
int canTxBarrierMutex=1;bool held=false,busy=false;
bool canTxAdministrativeHold=false,twaiReady=true,passive=false;
uint8_t activeVehicleProfile=3,activeVehicleTopology=2;
bool vehicleProfileTopologyValid(uint8_t,uint8_t){return true;}
bool activeCanBIsChassis(){return true;}
bool activeProfileIsYl(){return false;}
bool canUsbPassive(){return passive;}
uint32_t now=1000;uint32_t millis(){return now;}
struct Barrier{uint32_t epoch=3;uint8_t freshMask=3;}canTxBarrierState;
bool canTxBarrierAllowsMaskedPure(const Barrier&s,uint32_t e,uint8_t mask){return s.epoch==e&&(s.freshMask&mask)==mask;}
void portENTER_CRITICAL(int*){}void portEXIT_CRITICAL(int*){}
int xSemaphoreTake(int,int){if(held||busy)return 0;held=true;return pdTRUE;}
void xSemaphoreGive(int){assert(held);held=false;}
struct twai_message_t{uint32_t identifier=0;bool extd=false,rtr=false;uint8_t data_length_code=0,data[8]={};uint32_t flags=0;};
unsigned sent=0;uint8_t last[8]={};int txResult=ESP_OK;bool lastSruTag=false;
esp_err_t parkTxTwaiTransmit(const twai_message_t*m,int,bool restore,bool sru){
  assert(held&&!restore&&sru);assert(m->identifier==0x3DB&&m->data_length_code==8);
  lastSruTag=sru;if(txResult!=ESP_OK)return txResult;
  ++sent;memcpy(last,m->data,8);return ESP_OK;
}
void canBTraceRecordTx(const twai_message_t*,int,int){}
std::map<std::string,bool> nvs;bool writeOk=true;
struct Preferences{
  bool begin(const char*n,bool){assert(std::string(n)=="summon");return true;}
  bool getBool(const char*k,bool d){return nvs.count(k)?nvs[k]:d;}
  size_t putBool(const char*k,bool v){if(!writeOk)return 0;nvs[k]=v;return sizeof(bool);}
  void end(){}
};
std::map<std::string,int64_t> numbers;std::map<std::string,bool> bools;
struct JsonWriterArduino{
  void beginObject(const char*){}void endObject(){}
  void boolean(const char*k,bool v){bools[k]=v;}
  void u32(const char*k,uint32_t v){numbers[k]=v;}
  void i32(const char*k,int32_t v){numbers[k]=v;}
  void fixed(const char*k,int32_t v,uint8_t){numbers[k]=v;}
};
#include "summon_range_unlock.h"

static void pack(uint8_t d[8],int32_t lat,int32_t lon,uint8_t tail){
  const uint64_t v=((uint64_t)((uint32_t)lat&0x0FFFFFFFu))|((uint64_t)((uint32_t)lon&0x1FFFFFFFu)<<28)|((uint64_t)(tail&0x7Fu)<<57);
  for(int i=0;i<8;i++)d[i]=(uint8_t)(v>>(8*i));
}
static twai_message_t frame(uint32_t id,const uint8_t d[8]){
  twai_message_t f;f.identifier=id;f.data_length_code=8;memcpy(f.data,d,8);return f;
}
int main(){
  uint8_t car[8],phone[8];
  pack(car,31000000,121000000,0x2A);
  pack(phone,39000000,116000000,0x55);
  sruLoad();assert(!sruEnabled);
  // Disabled: telemetry only, never transmits.
  sruObserveLocation(frame(0x309,car),now);
  sruObservePhone(frame(0x3DB,phone),now);
  assert(sent==0&&sruState.rx309==1&&sruState.rx3db==1);
  assert(sruState.carLat==31000000&&sruState.phoneLat==39000000);
  assert(sruState.stockM>0);
  // Enabled: echo overlays car coords, preserves phone tail bits.
  assert(sruSave(true)&&sruEnabled);
  sruObservePhone(frame(0x3DB,phone),now);
  assert(sent==1&&sruState.echoOk==1&&lastSruTag);
  assert(sruDecodeLatPure(last)==31000000&&sruDecodeLonPure(last)==121000000);
  assert((last[7]&0xFE)==(phone[7]&0xFE));
  // Heartbeat: 100 ms cadence, rebuilt from latest stock + car GPS.
  now+=99;sruTick();assert(sent==1);
  now+=1;sruTick();assert(sent==2&&sruState.hbOk==1);
  pack(car,32000000,122000000,0x2A);
  sruObserveLocation(frame(0x309,car),now);
  now+=100;sruTick();assert(sent==3&&sruDecodeLatPure(last)==32000000);
  // Stock session expiry stops the heartbeat; a new stock frame resumes it.
  now+=SRU_STOCK_FRESH_MS+1;sruTick();assert(sent==3);
  sruObserveLocation(frame(0x309,car),now);
  sruObservePhone(frame(0x3DB,phone),now);assert(sent==4);
  // Stale car coordinates gate everything.
  now+=SRU_LOC_FRESH_MS+1;sruObservePhone(frame(0x3DB,phone),now);assert(sent==4);
  assert(sruState.gated>=1);
  // Lock busy: counted separately, cadence not advanced.
  sruObserveLocation(frame(0x309,car),now);sruObservePhone(frame(0x3DB,phone),now);
  const unsigned n=sent;now+=100;busy=true;sruTick();assert(sent==n&&sruState.busy>=1);busy=false;
  sruTick();assert(sent==n+1);
  // Admin hold / passive / not ready gate the transmit.
  canTxAdministrativeHold=true;sruObservePhone(frame(0x3DB,phone),now);assert(sent==n+1);canTxAdministrativeHold=false;
  passive=true;sruObservePhone(frame(0x3DB,phone),now);assert(sent==n+1);passive=false;
  // Persistence round-trip and save failure preserves state.
  sruLoad();assert(sruEnabled);
  writeOk=false;assert(!sruSave(false)&&sruEnabled);writeOk=true;
  assert(sruSave(false)&&!sruEnabled);
  JsonWriterArduino jw;sruStatsAppend(jw);
  assert(bools.count("enabled")&&numbers.count("hbOk")&&numbers.count("stockM"));
  puts("PASS summon range unlock runtime: disabled telemetry, coord overlay, heartbeat cadence, freshness gates, busy/admin/passive, persistence, stats");
}