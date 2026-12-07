#pragma once
#include <stdint.h>
#include <string.h>
#include <stdio.h>

// Adapted from commit 5b841783: startup-only cached 0x331 replay.
// Local routing, DLC validation, final TX barrier and Restore exception remain authoritative.
// Wake coverage backported from P4can-universal-noreboot-plus (tlssc_norestart.h):
// idle-latch / recovery-wake / epoch-change / 0x331-gap re-arm, echo-confirmed
// yield only, and a 50 ms fast phase for the first 5 s of every window.
static constexpr uint32_t EAP_NR_WINDOW_MS=60000u,EAP_NR_PERIOD_MS=100u,EAP_NR_STOCK_FRESH_MS=2000u;
static constexpr uint32_t EAP_NR_WAKE_PERIOD_MS=50u,EAP_NR_WAKE_FAST_MS=5000u,
    EAP_NR_IDLE_REARM_MS=6000u,EAP_NR_STOCK_GAP_MS=6000u;
static constexpr uint16_t EAP_NR_MAX_FRAME=600u;
struct EapNrRecord {uint8_t version,profile,bus,dlc,data[8];};
static_assert(sizeof(EapNrRecord)==12u,"EAP cache record layout");
struct EapNrState {
  EapNrRecord frame={};
  bool valid=false,stockSeen=false,persisted=false,persistAttempted=false;
  bool armed=false,expired=false,attempted=false;
  bool idleLatched=false,lastEchoOk=true;
  uint32_t epochSeen=0,wakeCountSeen=0,wakeRearms=0;
  uint32_t stockMs=0,stockEpoch=0,armedMs=0,lastAttemptMs=0,lastPersistMs=0;
  uint32_t replayOk=0,replayFail=0,replayBusy=0,replaySkip=0;
  uint16_t burst=0;
  int32_t lastErr=ESP_OK;
};
static EapNrState eapNrState;
static bool eapNrRecordValid(const EapNrRecord &f){
  return f.version==1u&&activeProfileTlsscRestoreSupported()&&vehicleProfileTopologyValid(activeVehicleProfile,activeVehicleTopology)&&f.profile==activeVehicleProfile&&
      f.bus==tlsscRestoreBus()&&(f.dlc==6u||f.dlc==8u)&&(f.data[0]&0x3fu)==0x1bu;
}
static void eapNrLoad(){
  EapNrRecord f={};Preferences p;bool valid=false;
  // A single atomic blob binds payload, DLC, profile and physical role together.
  // Untagged strings from older implementations cannot leak into another profile.
  if(p.begin("features",true)){
    valid=p.getBytesLength("eapFrame")==sizeof(f)&&p.getBytes("eapFrame",&f,sizeof(f))==sizeof(f)&&eapNrRecordValid(f);
    p.end();
  }
  portENTER_CRITICAL(&tlsscRestoreMux);eapNrState={};
  if(valid){eapNrState.frame=f;eapNrState.valid=true;}
  eapNrState.lastEchoOk=true;eapNrState.wakeCountSeen=canRecoveryWakeCount;
  portEXIT_CRITICAL(&tlsscRestoreMux);
}
// Whether the stock-follow echo actually reached the bus for the latest 0x331.
// Replay only yields to stock traffic when this is confirmed.
static void eapNrNoteEcho(bool ok){
  portENTER_CRITICAL(&tlsscRestoreMux);eapNrState.lastEchoOk=ok;portEXIT_CRITICAL(&tlsscRestoreMux);
}
// Caller holds tlsscRestoreMux. A wake means the MCU may re-latch DAS config:
// reopen the window and stop yielding until a fresh echo is confirmed.
static void eapNrRearmLocked(EapNrState &s,uint32_t now){
  s.armed=true;s.armedMs=now;s.expired=false;s.burst=0;s.attempted=false;s.lastAttemptMs=0;
  s.stockSeen=false;s.stockMs=0;s.stockEpoch=0;s.lastEchoOk=false;
  if(s.wakeRearms!=UINT32_MAX)++s.wakeRearms;
}
// RX only: copy a genuine current stock frame. Never access flash from a CAN task.
static void eapNrObserve331(uint8_t bus,uint32_t id,uint8_t dlc,const uint8_t *data,uint32_t epoch,uint32_t ms){
  if(bus!=tlsscRestoreBus()||id!=0x331u||(dlc!=6u&&dlc!=8u)||!data||epoch==0u||
     epoch!=canTxBarrierState.epoch||uint32_t((uint32_t)millis()-ms)>100u||(!activeProfileTlsscRestoreSupported()||!vehicleProfileTopologyValid(activeVehicleProfile,activeVehicleTopology)))return;
  EapNrRecord f={};f.version=1;f.profile=activeVehicleProfile;f.bus=bus;f.dlc=dlc;
  memcpy(f.data,data,dlc);f.data[0]=(f.data[0]&0xc0u)|0x1bu;
  portENTER_CRITICAL(&tlsscRestoreMux);
  if(eapNrState.stockSeen&&uint32_t(ms-eapNrState.stockMs)>EAP_NR_STOCK_GAP_MS)eapNrRearmLocked(eapNrState,ms);
  eapNrState.frame=f;eapNrState.valid=true;eapNrState.stockSeen=true;eapNrState.stockMs=ms;eapNrState.stockEpoch=epoch;
  portEXIT_CRITICAL(&tlsscRestoreMux);
}
// Web task only: at most one successful cache write per boot, after real RX.
static void eapNrPersistFrame(){
  const uint32_t now=(uint32_t)millis();EapNrRecord f={};bool save=false;
  portENTER_CRITICAL(&tlsscRestoreMux);auto &s=eapNrState;
  if(tlsscRestoreEnabled&&s.valid&&s.stockSeen&&!s.persisted&&eapNrRecordValid(s.frame)&&
     (!s.persistAttempted||uint32_t(now-s.lastPersistMs)>=1000u)){
    f=s.frame;s.persistAttempted=true;s.lastPersistMs=now;save=true;
  }
  portEXIT_CRITICAL(&tlsscRestoreMux);
  if(!save||canTxAdministrativeHold||canUsbPassive())return;
  Preferences p;bool saved=false;
  if(p.begin("features",false)){
    EapNrRecord verify={};
    saved=p.putBytes("eapFrame",&f,sizeof(f))==sizeof(f)&&p.getBytes("eapFrame",&verify,sizeof(verify))==sizeof(verify)&&memcmp(&verify,&f,sizeof(f))==0;
    p.end();
  }
  if(saved){portENTER_CRITICAL(&tlsscRestoreMux);eapNrState.persisted=true;portEXIT_CRITICAL(&tlsscRestoreMux);}
}
// One CAN-B service owner; CAN A uses MCP2515 and CAN B uses native TWAI.
// Startup replay deliberately permits silent buses, retaining ready/admin/passive/epoch gates.
static void eapNrTick(){
  const uint32_t now=(uint32_t)millis();
  portENTER_CRITICAL(&tlsscRestoreMux);auto &s=eapNrState;
  const uint32_t wakeNow=canRecoveryWakeCount;
  if(wakeNow!=s.wakeCountSeen){s.wakeCountSeen=wakeNow;eapNrRearmLocked(s,now);}
  const uint32_t lastB=lastCanBFrameMs;
  if(lastB!=0u){
    if(uint32_t(now-lastB)>EAP_NR_IDLE_REARM_MS)s.idleLatched=true;
    else if(s.idleLatched){s.idleLatched=false;eapNrRearmLocked(s,now);}
  }
  const uint32_t period=(!s.armed||uint32_t(now-s.armedMs)<EAP_NR_WAKE_FAST_MS)?EAP_NR_WAKE_PERIOD_MS:EAP_NR_PERIOD_MS;
  const bool due=tlsscRestoreEnabled&&!s.expired&&s.burst<EAP_NR_MAX_FRAME&&
      (!s.attempted||uint32_t(now-s.lastAttemptMs)>=period);
  if(due){s.attempted=true;s.lastAttemptMs=now;}
  portEXIT_CRITICAL(&tlsscRestoreMux);if(!due)return;
  if(!canTxBarrierMutex||xSemaphoreTake(canTxBarrierMutex,0)!=pdTRUE){
    portENTER_CRITICAL(&tlsscRestoreMux);++s.replayBusy;s.lastErr=ESP_ERR_TIMEOUT;portEXIT_CRITICAL(&tlsscRestoreMux);return;
  }
  // Already owned: canTxEpochSnapshot() would try to take this mutex a second time.
  const uint32_t epoch=canTxBarrierState.epoch;twai_message_t out={};uint8_t bus=0u;bool send=false;
  const bool transport=!canTxAdministrativeHold&&!canUsbPassive()&&(mcpReady&&twaiReady)&&epoch!=0u&&
      (tlsscRestoreBus()!=2u||twaiNonSummonAdmissionOpen());
  portENTER_CRITICAL(&tlsscRestoreMux);
  if(epoch!=0u&&epoch!=s.epochSeen){
    const bool firstSync=!s.armed&&s.epochSeen==0u;
    s.epochSeen=epoch;
    if(!firstSync)eapNrRearmLocked(s,now);
  }
  if(tlsscRestoreEnabled&&transport){
    if(!s.armed){s.armed=true;s.armedMs=now;}
    if(uint32_t(now-s.armedMs)>=EAP_NR_WINDOW_MS)s.expired=true;
    const bool fresh=s.stockSeen&&s.stockEpoch==epoch&&s.lastEchoOk&&uint32_t(now-s.stockMs)<EAP_NR_STOCK_FRESH_MS;
    if(!s.expired&&s.burst<EAP_NR_MAX_FRAME&&s.valid&&eapNrRecordValid(s.frame)&&!fresh){
      bus=s.frame.bus;out.identifier=0x331u;out.data_length_code=s.frame.dlc;memcpy(out.data,s.frame.data,s.frame.dlc);send=true;
    }else ++s.replaySkip;
  }
  portEXIT_CRITICAL(&tlsscRestoreMux);
  if(send){
    const esp_err_t err=tlsscRestoreTransmitLocked(out,bus);
    portENTER_CRITICAL(&tlsscRestoreMux);s.lastErr=(int32_t)err;
    if(err==ESP_ERR_TIMEOUT)++s.replayBusy;
    else {++s.burst;if(err==ESP_OK)++s.replayOk;else ++s.replayFail;}
    portEXIT_CRITICAL(&tlsscRestoreMux);
  }
  xSemaphoreGive(canTxBarrierMutex);
}
static void eapNrStatsAppend(JsonWriterArduino &jw){
  portENTER_CRITICAL(&tlsscRestoreMux);const EapNrState s=eapNrState;portEXIT_CRITICAL(&tlsscRestoreMux);
  const bool valid=s.valid&&eapNrRecordValid(s.frame);char hex[17]={};
  if(valid)for(uint8_t i=0;i<s.frame.dlc;++i)snprintf(hex+2u*i,3,"%02X",s.frame.data[i]);
  const char *name=s.lastErr==ESP_OK?"OK":s.lastErr==ESP_ERR_TIMEOUT?"TX-busy":s.lastErr==ESP_ERR_INVALID_STATE?"gate-closed":"send-failed";
  jw.beginObject("eap");jw.boolean("cacheValid",valid);jw.u32("cacheLen",valid?s.frame.dlc:0u);jw.string("cacheHex",hex);
  jw.boolean("persisted",s.persisted);jw.u32("replayOk",s.replayOk);jw.u32("replayFail",s.replayFail);
  jw.u32("replayBusy",s.replayBusy);jw.u32("replaySkip",s.replaySkip);jw.u32("burst",s.burst);
  jw.u32("wakeRearms",s.wakeRearms);jw.boolean("echoOk",s.lastEchoOk);
  jw.i32("lastErr",s.lastErr);jw.string("lastErrName",name);jw.boolean("windowExpired",s.expired);
  jw.string("bus",tlsscRestoreBus()==1u?"CAN A":tlsscRestoreBus()==2u?"CAN B":"Unavailable");jw.endObject();
}
