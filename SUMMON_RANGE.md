# 无限距离召唤（Summon Range Unlock）方案记录

目标环境：**2022 款 Model Y 标准续航（RWD）**，Body+Chassis 拓扑，T2CAN 由扶手箱 USB 供电（见 `AGENTS.md`）。

## 问题与机制

原厂召唤把手机上报的 GPS（`0x3DB UI_phoneLocationStatus`）当成操作者位置，
手机距车超过约 30 米就自动停车；手机坐标十几秒才刷新一次。

本模块把 `0x309 UI_locationStatus`（车自己的 GPS）的坐标覆盖到 0x3DB 的
坐标位段后回灌总线，并以 10 Hz 持续补发心跳——车一直认为手机就在旁边，
30 米停车随之消失。**没有单独的"限制寄存器"，坐标替换就是移除方式。**
约 35 米的蓝牙断开仍会发生，重新继续召唤即可。

规格来源：P4can-No-Reboot `source/README.md`「无限距离召唤（0x309 → 0x3DB）」。
注意：该项目的 `summon_range_unlock.h` 源码**不在本地任何快照中**，本实现是
按公开帧规格的重实现，不是拷贝。

坐标布局（两帧相同）：lat `0|28`、lon `28|29`，有符号 1e-6 度，Intel 位序；
bits 57..63（byte7 精度位等）保留原厂值。

## 安全边界

- **旁路覆盖**：原厂帧从不阻断；原厂 deadman（松手即停，0x3F8 心跳路径）不动。
- **有会话才发**：5s 内收到过原厂 0x3DB 且车坐标新鲜（5s）才发送；无会话不造帧。
- byte7 精度位与 `0x3DC` 目标点从不修改。
- 仅 Standard Body+Chassis（`activeCanBIsChassis() && !activeProfileIsYl()`）；
  YL（Party+VH）按规格不支持。
- 开关**默认关闭**，NVS 持久化（`summon/rangeOn`）；CAN 任务不写 flash。
- 驻车/Summon TX 阻断豁免严格限定形状：CAN B、0x3DB、DLC8、标准数据帧
  （`parkTxSummonRangeFramePure`），且仅本模块以专用标志调用。
- 单次持锁发送（epoch 读取 + 屏障判定 + 入队一把锁）；锁忙单列 busy 不计失败、
  不推进节奏；admin/passive/ready/epoch/VH-fresh 闸门齐全。
- 发送有界：仅会话存活期间 10 Hz + 每原厂帧一次 echo，echo 计入节奏，总量 10 Hz。

## 改动清单

| 文件 | 内容 |
|---|---|
| `summon_range_unlock_pure.h` | 位段读写 / 符号扩展 / 坐标覆盖 / 门控 / 距离 / 豁免形状（host 可测） |
| `summon_range_unlock.h` | 运行时：观察、echo、10Hz 心跳、NVS 开关、状态 JSON |
| `park_tx_block.h` | `parkTxTwaiTransmit` 增加 `summonRangeSource` 标志与豁免 |
| `can_runtime.h` | CAN B 分发 `case 0x309 / 0x3DB`；service 段 `sruTick()` |
| `web_api.h` | `/api/summon-range/stats`（GET）、`/api/summon-range/update`（POST） |
| `.ino` | include 与 `sruLoad()` |
| `tests/test_summon_range_unlock_*` | 纯逻辑 + 运行时 host 回归 |
| `tests/test_park_tx_block_host.py` | 豁免形状断言（含 CAN A 拒绝、坏形状拒绝） |

## API 与诊断

```
POST /api/summon-range/update?enabled=1   # 开/关（严格 0/1，NVS 持久化）
GET  /api/summon-range/stats              # sru 段
```

`sru` 段字段：`enabled/supported/stockFresh/locFresh/active`、`rx309/rx3db`
（路由验证关键）、`echoOk/echoFail/hbOk/hbFail/busy/gated`、
`carLat/carLon/phoneLat/phoneLon`（微度）、`stockM`（原厂手机距离，米）、`lastErr`。

**开关关闭时也记录全部遥测**——先验证路由再启用。

## 验证状态

- [x] host 回归（ASan/UBSan，-Werror）：
      `test_summon_range_unlock_host.py`（坐标极值/位保留/门控/距离/豁免形状；
      运行时覆盖/心跳节奏/过期停发/busy/admin/passive/持久化/统计）、
      `test_park_tx_block_host.py`（含静态守卫：所有物理发送必须过 park 边界）、
      `test_tlssc_restore_echo_host.py`、`test_nag_tsl9_contracts.py` 全部通过。
- [ ] **路由验证（关键假设，先于一切实车启用）**：0x309/0x3DB 走 CAN B（Chassis）
      是从同拓扑 UI 帧（0x3F8/0x238）推断的，未抓包证实。开关保持关闭跑一次召唤，
      确认 `rx309/rx3db` 增长、`stockM` ≈ 手机实际距离。若为 0，帧不在所接总线，
      停止启用并重新评估。
- [ ] 坐标布局核对：2022 款固件的 lat/lon 位段与规格一致（看 `carLat/carLon`
      是否落在合理经纬度范围）。
- [ ] 实车启用验收：>30 米不再自动停车；松手即停仍然生效；断开后重新继续可用。
- [ ] 回归：召唤期间其他功能 TX 仍被驻车/Summon 阻断豁免规则约束。

## 风险与责任

- 本功能让车误判操作者位置；30 米限制的本意是让人留在车旁。使用时人必须处于
  能随时松手停止的位置，deadman 是唯一保留的硬安全层。
- 本机无 arduino-cli，固件整体编译未验证；两个新头文件与驻车改动已通过 host
  -Werror 编译与回归，web 处理器与既有 park 处理器同构。
- 烧板风险评估：无分区/bootloader/flash 布局改动；新 NVS 命名空间仅在用户切换
  开关时由 Web 任务写入；无新任务；最坏情况为功能逻辑问题，可 OTA/串口恢复。
- 参考项目仅小范围实车测试；本方案不预设结论，按上述清单实车验收。