# 自动换挡（SmartShift / automatic_shift）移植记录

目标环境：**2022 款 Model Y 标准续航（RWD）**，Body+Chassis 拓扑，T2CAN 扶手箱 USB 供电（见 `AGENTS.md`）。

## 功能

踩住刹车，方向盘往左/右打过去，档位自动切换。候选优先级：
原车配对（0x255+0x12B，**本环境不可用**，见下）→ USS 雷达（0x20E/0x22E）→
手动方向盘相对角度 → P 档动态泊车角度门。

## 来源与车型匹配

- 上游：kl79613/P4Can-automatic-shifting commit `c61c90dd`，经
  P4can-No-Reboot `automatic_shift/` 引入（其 UPSTREAM.json 声明核心未修改）。
  本次移植**纯核心四个文件与上游测试原样保留**，只重写应用适配层。
- 本车 = `VEHICLE_MODEL_Y_LEGACY`（vehicle_profile.h:10）→ **0x229 协议（V12）**；
  焕新 3 / 新 Y（Juniper）才走 0x678。
- P 档动态泊车角度门**只对 legacy Y 校准**（2021 实测，负相对角度 = 左）；
  本车在支持类内。2022 与 2021 标定差异需实车确认。

## t2can 适配（相对 P4 应用层）

| 项 | P4 | t2can |
|---|---|---|
| 控制器 | 3 路原生 TWAI | CAN A=Body MCP2515 + CAN B=Chassis TWAI |
| 档位帧 TX | `p4CanSendFrame(P4_BODY)` | `parkTxMcpSend(&frame,false,true)` 专用豁免 |
| speedBus | 默认 PARTY(2) | **钳制 ≤1**：0x257 车速 / 0x129 方向盘都在 CAN B |
| 原车配对候选 | PARTY 上 0x255/0x12B | 无 PARTY 总线 → AUTO 协议落到雷达/手动方向盘 |
| 在线判定 | `p4CanOnline[3]` | `mcpReady && twaiReady` + setup/NVS/busy/USB/admin 门 |
| 任务 | 12KB 栈 prio2 core0，10ms | 相同 |

输入帧路由（按 AGENTS.md 接线）：
- CAN B（Chassis）：0x118 档位、0x145 刹车（driverBrake==2 且 brakeApply==1）、
  0x20E/0x22E USS、0x257 车速、0x129 方向盘
- CAN A（Body）：0x102/0x103 门、0x3C2 安全带（mux0）、**0x229 原厂模板**
  （只接受 P 档码、校验和有效、≥5 帧且 300ms 内新鲜）

## 安全互锁（上游原样，测试覆盖）

- **一次刹车边沿只发一帧**：BrakeEpochTracker 物理松→踩边沿；开关关/开不重置。
- 1500ms 确认超时；失败/超时后同一刹车 press 不重试；冷却 ≥1000ms（失败路径）。
- 双速度限：动作上限 ≤8 km/h（默认 8）、硬拒 ≤30 可配（默认 10）；硬切时清空候选窗。
- 门全关 + 后备箱关 + 安全带（可配）+ 油门==0 + 输入 300ms 新鲜度，过期作废。
- 模板校验和（0x229 查表 XOR / 0x678 sum8）重算后才发；坏模板拒绝。
- CAN recovery 清观察者/模板/候选，**保留已消耗刹车 epoch**——恢复不制造新 press。
- 驻车/Summon TX 阻断豁免严格限定：CAN A、0x229 DLC3/8 或 0x678 DLC7、
  标准数据帧、**校验和有效**（park_tx_block.h `parkTxGearShiftFrameAllowed`）。
- 配置默认**关闭**；v1 旧记录迁移后强制重新启用；NVS 写失败不发布。

## 改动清单

- `automatic_shift/`：上游核心 4 文件 + display runtime + LICENSE/UPSTREAM.json +
  上游测试 3 份（原样）；`gear_shift_runtime.h` / `gear_shift_web.h`（适配层）
- `park_tx_block.h`：gear-shift 豁免 + `parkTxMcpSend` 第三标志
- `can_runtime.h`：CAN A/B RX 喂 `gearHintDisplayObserveRaw`（BODY=0/CHASSIS=1）；
  recovery 调 `gearShiftInvalidateInputs()`
- `.ino`：include、`gearShiftConfigLoad()`、autoShift 任务
- `web_api.h`：`/api/smartshift/stats`（GET）、`/api/smartshift/update`（POST）
- `tests/test_automatic_shift_host.py` + `test_gear_shift_runtime_host.cpp`；
  `test_park_tx_block_host.py` 增加豁免断言并把 automatic_shift 纳入静态守卫

## 诊断

`GET /api/smartshift/stats`（schema `t2can.gear-shift.control.v1`）：
`executionEnabled/profileSupported/protocol/reason/state`、`prearm`（候选/来源/
方向盘基线与增量/剩余 TTL）、`templates.v12`（seen/count/ready/ageMs/data——
**路由验证关键**）、`safety`（档位/刹车/油门/车速/门/安全带原始值）、
`engine`（sends/confirmations/failures/lastData）。

## 验证状态

- [x] host 回归（ASan/UBSan，-Werror）：上游 82 + 405 + 179 项断言全过；
      t2can 适配冒烟（PARTY 钳制、旧记录迁移、保存往返、无输入拒绝、recovery）；
      驻车边界 + 静态守卫、TLSSC、召唤、NAG 契约回归全过。
- [ ] **路由验证（先于启用）**：开关关闭跑一次 P 档停车，确认
      `templates.v12.seen/count` 增长（原厂 0x229 在 Body 总线）、
      `safety` 各原始值随踏板/门/安全带变化、USS 帧存在。
- [ ] 实车验收：P 档踩刹车打方向 → D/R 各一次且**一次刹车只动一次**；
      确认 1500ms 内档位反馈；松刹车再踩才可再次动作；行驶中（>8 km/h）拒绝。
- [ ] 2022 款 P 档角度方向与 2021 标定一致性（左/右映射）。
- [ ] 回归：驻车/Summon 期间其他功能 TX 仍被阻断；recovery 后不自动换挡。

## 风险与责任

- 档位是执行器控制：所有互锁必须原样保留，任何简化都需重新评审。
- 本机无 arduino-cli，固件整体编译未验证；适配层经 host -Werror 编译与冒烟，
  核心逻辑由上游 666 项断言覆盖。
- 烧板风险：无分区/bootloader/flash 布局改动；NVS 复用 features/autoShiftCfg
  （上游同名键，P4 旧配置不迁移语义保留）；新任务失败仅功能不可用。
- 上游仅小范围实车测试；本方案不预设结论，按上述清单实车验收。