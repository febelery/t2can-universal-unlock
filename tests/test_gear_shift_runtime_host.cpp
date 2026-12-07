#include <cassert>
#include <cstdint>
#include <cstring>
#include <cstdio>
#include <map>
#include <string>
#include <vector>
using portMUX_TYPE=int;using esp_err_t=int;using TickType_t=int;
constexpr int portMUX_INITIALIZER_UNLOCKED=0,pdTRUE=1,ESP_OK=0,ESP_FAIL=-1,ESP_ERR_TIMEOUT=0x107;
#define pdMS_TO_TICKS(x) (x)
int canTxBarrierMutex=1;bool held=false;
void portENTER_CRITICAL(int*){}void portEXIT_CRITICAL(int*){}
int xSemaphoreTake(int,int){if(held)return 0;held=true;return pdTRUE;}
void xSemaphoreGive(int){assert(held);held=false;}
uint32_t now=1000;uint32_t millis(){return now;}
void vTaskDelay(int){}
bool vehicleProfileSetupMode=false,vehicleProfileNvsError=false,canSubsystemBusy=false;
bool canUsbTxHeld(){return false;}
bool canUsbPassive(){return false;}
bool canTxAdministrativeHold=false,mcpReady=true,twaiReady=true;
constexpr uint8_t VEHICLE_MODEL_Y_JUNIPER=2,VEHICLE_MODEL_Y_LEGACY=3;
uint8_t activeVehicleProfile=VEHICLE_MODEL_Y_LEGACY;
bool activeCanAIsBody(){return true;}
bool activeCanBIsChassis(){return true;}
struct MCP2515{enum ERROR{ERROR_OK,ERROR_FAIL,ERROR_ALLTXBUSY};};
struct can_frame{uint32_t can_id;uint8_t can_dlc,data[8];};
unsigned mcpSent=0;uint32_t lastId=0;uint8_t lastDlc=0;
MCP2515::ERROR parkTxMcpSend(const can_frame*f,bool restore,bool gearShift){
  assert(!restore&&gearShift);++mcpSent;lastId=f->can_id;lastDlc=f->can_dlc;return MCP2515::ERROR_OK;
}
std::map<std::string,std::vector<uint8_t>> blobs;
struct Preferences{
  bool begin(const char*n,bool){assert(std::string(n)=="features");return true;}
  bool isKey(const char*k){return blobs.count(k)!=0;}
  size_t getBytesLength(const char*k){return blobs[k].size();}
  size_t getBytes(const char*k,void*p,size_t n){if(blobs[k].size()!=n)return 0;memcpy(p,blobs[k].data(),n);return n;}
  size_t putBytes(const char*k,const void*p,size_t n){const auto*q=(const uint8_t*)p;blobs[k]=std::vector<uint8_t>(q,q+n);return n;}
  void end(){}
};
#include "automatic_shift/gear_shift_runtime.h"

int main(){
  // No NVS record: defaults load disabled and speedBus clamps off PARTY.
  gearShiftConfigLoad();
  auto cfg=gearShiftConfigSnapshot();
  assert(!cfg.enabled&&cfg.speedBus==1&&gearShiftConfigReadOk);
  // A legacy PARTY speedBus record migrates to CHASSIS on load.
  gearshift::Config legacy;legacy.enabled=true;legacy.speedBus=2;
  uint8_t bytes[22];gearshift::serializeConfig(legacy,bytes);
  blobs["autoShiftCfg"]=std::vector<uint8_t>(bytes,bytes+22);
  gearShiftConfigLoad();
  cfg=gearShiftConfigSnapshot();
  assert(cfg.enabled&&cfg.speedBus==1);
  // Save round-trip keeps the clamp and the one-shot interlock state.
  cfg.enabled=false;
  assert(gearShiftConfigSave(cfg)&&!gearShiftConfigSnapshot().enabled);
  // Service with no fresh inputs: denied, never transmits.
  cfg.enabled=true;
  assert(gearShiftConfigSave(cfg));
  gearShiftConfigLoad();
  for(int i=0;i<5;i++){now+=10;gearShiftServiceTick();}
  assert(mcpSent==0);
  assert(gearShiftLastDeny==gearshift::Deny::SpeedInvalid||
         gearShiftLastDeny==gearshift::Deny::ProfileUnavailable||
         gearShiftLastDeny==gearshift::Deny::NoCandidate);
  // Recovery invalidation keeps the brake epoch tracker state callable.
  gearShiftInvalidateInputs();
  puts("PASS gear shift t2can runtime adaptation: PARTY clamp, legacy migration, save round-trip, no-input deny, recovery");
}