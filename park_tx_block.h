#pragma once
#include "park_tx_block_pure.h"
#include "summon_range_unlock_pure.h"
#include "automatic_shift/gear_shift_pure.h"
// Publish from decoded gear/Summon state; never infer P from missing traffic.
static portMUX_TYPE parkTxMux=portMUX_INITIALIZER_UNLOCKED;
static bool parkTxEnabled=false,parkTxConfirmedPark=false,parkTxSummoning=false;
static uint32_t parkTxPurgeGeneration=0u;
static volatile bool parkTxBlockedFast=false,parkTxPurgePending=false;
static void parkTxPublishLocked(){
  const bool blocked=parkTxBlockedPure(parkTxEnabled,parkTxConfirmedPark,parkTxSummoning);
  if(blocked&&!__atomic_load_n(&parkTxBlockedFast,__ATOMIC_ACQUIRE)){
    ++parkTxPurgeGeneration;__atomic_store_n(&parkTxPurgePending,true,__ATOMIC_RELEASE);
  }
  __atomic_store_n(&parkTxBlockedFast,blocked,__ATOMIC_RELEASE);
}
static void parkTxObserve(bool confirmedPark,bool summoning){
  portENTER_CRITICAL(&parkTxMux);parkTxConfirmedPark=confirmedPark;parkTxSummoning=summoning;parkTxPublishLocked();portEXIT_CRITICAL(&parkTxMux);
}
static bool parkTxIsBlocked(){return __atomic_load_n(&parkTxBlockedFast,__ATOMIC_ACQUIRE);}
static bool parkTxIsEnabled(){portENTER_CRITICAL(&parkTxMux);const bool enabled=parkTxEnabled;portEXIT_CRITICAL(&parkTxMux);return enabled;}
static void parkTxSetEnabled(bool enabled){
  portENTER_CRITICAL(&parkTxMux);parkTxEnabled=enabled;parkTxPublishLocked();portEXIT_CRITICAL(&parkTxMux);
}
static void parkTxLoad(){Preferences p;bool enabled=false;if(p.begin("r79",true)){enabled=p.getBool("blockPark",false);p.end();}parkTxSetEnabled(enabled);}
// Called outside state/SPI critical sections. Failed purge keeps all TX closed.
static void parkTxService(){
  if(canTxAdministrativeHold||!__atomic_load_n(&parkTxPurgePending,__ATOMIC_ACQUIRE)||!canTxBarrierMutex||xSemaphoreTake(canTxBarrierMutex,0)!=pdTRUE)return;
  portENTER_CRITICAL(&parkTxMux);const uint32_t generation=parkTxPurgeGeneration;portEXIT_CRITICAL(&parkTxMux);
  bool ok=!twaiReady||twai_clear_transmit_queue()==ESP_OK;
  portENTER_CRITICAL(&parkTxMux);
  if(ok&&generation==parkTxPurgeGeneration)__atomic_store_n(&parkTxPurgePending,false,__ATOMIC_RELEASE);
  portEXIT_CRITICAL(&parkTxMux);xSemaphoreGive(canTxBarrierMutex);
}
static bool parkTxSave(bool enabled){
  if(!canTxBarrierMutex||xSemaphoreTake(canTxBarrierMutex,pdMS_TO_TICKS(100))!=pdTRUE)return false;
  Preferences p;bool saved=false;
  if(p.begin("r79",false)){saved=p.putBool("blockPark",enabled)==sizeof(bool)&&p.getBool("blockPark",!enabled)==enabled;p.end();}
  if(saved)parkTxSetEnabled(enabled);
  xSemaphoreGive(canTxBarrierMutex);if(saved)parkTxService();return saved;
}
// Gear-shift exemption shape: CAN A, checksum-valid stock-template-derived
// 0x229 (DLC 3/8) or 0x678 (DLC 7) standard data frames only.
static bool parkTxGearShiftFrameAllowed(uint8_t bus,uint32_t id,uint8_t dlc,bool ext,bool rtr,const uint8_t *data){
  if(bus!=1u||ext||rtr||!data)return false;
  if(id==0x229u&&(dlc==3u||dlc==8u))return gearshift::validTemplate229(data,dlc);
  if(id==0x678u&&dlc==7u)return gearshift::validTemplate678(data,dlc);
  return false;
}
static bool parkTxAllowed(uint8_t bus,uint32_t id,uint8_t dlc,bool ext,bool rtr,const uint8_t *data,bool restoreSource,bool sruSource=false,bool gearShiftSource=false){
  if(__atomic_load_n(&parkTxPurgePending,__ATOMIC_ACQUIRE))return false;
  if(!parkTxIsBlocked())return true;
  const uint8_t restoreBus=activeProfileTlsscRestoreSupported()?(activeProfileUsesYlTopology()?1u:2u):0u;
  return parkTxRestoreFramePure(restoreSource,bus,restoreBus,id,dlc,ext,rtr,data)||
      parkTxSummonRangeFramePure(sruSource,bus,id,dlc,ext,rtr)||
      (gearShiftSource&&parkTxGearShiftFrameAllowed(bus,id,dlc,ext,rtr,data));
}
// Single final admission boundary for ordinary and direct feature sends.
static esp_err_t parkTxTwaiTransmit(const twai_message_t *msg,TickType_t wait,bool restoreSource=false,bool summonRangeSource=false){
  if(!msg)return ESP_ERR_INVALID_ARG;
  if(!parkTxAllowed(2u,msg->identifier,msg->data_length_code,msg->extd,msg->rtr,msg->data,restoreSource,summonRangeSource))return ESP_ERR_INVALID_STATE;
  return twai_transmit(msg,wait);
}
static MCP2515::ERROR parkTxMcpSend(const struct can_frame *msg,bool restoreSource=false,bool gearShiftSource=false){
  if(!msg||(msg->can_id&CAN_ERR_FLAG)!=0u)return MCP2515::ERROR_FAIL;
  if(!parkTxAllowed(1u,msg->can_id&CAN_EFF_MASK,msg->can_dlc,(msg->can_id&CAN_EFF_FLAG)!=0u,(msg->can_id&CAN_RTR_FLAG)!=0u,msg->data,restoreSource,false,gearShiftSource))return MCP2515::ERROR_FAIL;
  return Can_A.sendMessage(msg);
}
