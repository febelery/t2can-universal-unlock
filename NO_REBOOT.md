# TLSSC 免重启（no-reboot）方案记录

目标环境：**2022 款 Model Y 标准续航（RWD）**，Body+Chassis 拓扑，T2CAN 由扶手箱 USB 供电（见 `AGENTS.md`）。
使用场景：`bannedCar + tlsscRestoreEnabled`（被封车辆 + TLSSC 恢复）。

## 问题

TLSSC Restore 是「车发一帧 0x331、我们改一帧」的旁路改写（`tlssc_restore.h`）。
车机（MCU）只在自己启动时读一次 DAS 配置并锁存：若那一刻总线上还没有被改过的
0x331（byte0 低 6 位 = 0x1B SELF_DRIVING），车机就锁存「封禁」，必须人工重启车机。
表现为每轮上电 / 休眠唤醒都要捅一次。

物理边界：我们无法从总线上撤掉原厂帧，只能抢在 MCU 读配置之前把改过的帧发上去。
这是时序竞赛，不是逻辑保证——任何方案都必须实车验证。

## 参考项目调研结论

三个项目是同一条演化链，不是三个独立方案：

| 项目 | 模块 | 关键状态 |
|---|---|---|
| P4can-No-Reboot | `feifan_eap_norestart.h` | 原始版：60s/10Hz 启动补发；两次拿锁；NVS 只认 8 字节；无唤醒处理 |
| t2can-no-reboot | `tlssc_replay.h` | 移植到上游 v3.30.3 + 单次持锁 / VH-only 屏障 / 15s 唤醒重开窗 |
| P4can-universal-noreboot-plus | `tlssc_norestart.h` | 最终版，CHANGELOG 记录了实车失败后的修正 |

决定性证据（plus 项目 CHANGELOG.md:69）：

> 修复开启车辆封禁后每次休眠唤醒车机自动重启问题：NVS 持久化并自动修正
> Model 3/Y 原车 0x331 实际报文长度（**6 字节而非固定 8 字节**）；唤醒阶段
> 取消等待慢速 CAN-A 就绪的 CAN_TX_FRESH_BOTH 门槛；休眠唤醒首帧立即唤醒
> 补发任务开启 50ms 高频瞬时重放（静默判定缩短至 6s）。

**不移植 t2can-no-reboot 的 `tlssc_replay.h`**，它在本车上有致命缺陷：

1. `tlsNrLoad` 只认 16 字符 hex（8 字节）。本车 0x331 为 DLC 6 → 缓存落盘 12 字符
   → 下次上电加载被拒 → 无缓存不发 → 核心场景（每轮上电）原样失效。
2. 唤醒重开窗被无条件让位抵消：0x331 重现触发重开窗，但 stock fresh <2s 即 yield，
   唤醒窗口内一帧都发不出去。plus 为此加了 echo 确认让位 + 唤醒清 stock + 首帧立即
   高频补发，该移植版全部缺失。
3. NVS 缓存无 profile/bus 绑定；绕过驻车/Summon TX 阻断；加载成功即置 persisted
   导致 NVS 终身只写一次。

## 本仓库方案

上游 v3.30.4 起已含 `eap_anti_restart.h`（启动缓存补发），且做对了关键几件事：
DLC 6/8 双长度、NVS blob 绑定 version/profile/bus/dlc、允许静默总线补发、单次持锁。
缺的只是**休眠唤醒覆盖**。本次把 plus 验证过的唤醒机制回移到该模块，不新增并行模块
（避免双份补发）。

### 改动清单

- `eap_anti_restart.h`
  - 唤醒重开窗（`eapNrRearmLocked`）：四个信号任一触发即重开 60s 窗口并清零
    burst / 让位状态—— recovery 唤醒计数变化（`canRecoveryWakeCount`）、
    CAN B 总线静默 ≥6s 后恢复（idle 锁存）、TX epoch 变化（bus-off 恢复）、
    0x331 静默 >6s 后重现（observe 内）。
  - 让位条件收紧：`fresh = stockSeen && stockEpoch==epoch && lastEchoOk && <2s`。
    旁路 echo 未确认成功时补发立即接管，不再被原厂帧无条件压住。
  - 唤醒高频段：每个窗口前 5s 以 50ms（20Hz）补发，之后 100ms（10Hz）。
    CAN B 任务循环 ~1ms 一圈（`vTaskDelay(1)`），无需独立任务/通知。
  - 诊断新增 `wakeRearms`、`echoOk`。
- `tlssc_restore.h`：`tlsscRestoreObserve` 返回 bool——原厂帧已是 0x1B 或补丁帧
  实际入队成功为 true；供让位判定。
- `can_runtime.h`：CAN B（case 0x331）与 YL CAN A 两处分发点接 `eapNrNoteEcho`。
- `tests/test_tlssc_restore.cpp`：新增唤醒回归（echo 失败接管、idle 锁存重开窗、
  recovery 计数、0x331 gap、epoch 变化、50ms 节奏）；并修复 HEAD 上已存在的
  stub 缺失（`parkTxMcpSend`/`parkTxTwaiTransmit`，生产代码改走 parkTx 后测试未跟上）。

保留不动：DLC 6/8 校验、profile/bus 绑定、静默总线放行、每上电周期一次落盘、
CAN 任务不写 flash、600 帧/60s 上限、ready/admin/passive/epoch/Summon 闸门。

### 扶手箱 USB 供电的影响

- 休眠断电 → 设备冷启动：走「上电窗口 + NVS 缓存」主路径（原有能力）。
  设备就绪可能晚于 MCU 启动，竞态结果必须实车确认。
- 休眠不断电 → 设备在线：走本次新增的唤醒重开窗路径。
- 两种情形都要验收；首次使用无缓存帧时什么都不发（需要先跟随原厂帧缓存一轮）。

## 诊断

状态 JSON 的 `eap` 段（`eapNrStatsAppend`，web_api.h）：

| 字段 | 含义 |
|---|---|
| `cacheValid` / `cacheLen` / `cacheHex` | NVS/RAM 缓存是否有效、长度（本车应为 6）、载荷 |
| `persisted` | 本轮是否已落盘 |
| `replayOk` / `replayFail` / `replayBusy` / `replaySkip` | 补发成功 / 真失败 / 锁忙让位 / 门控跳过 |
| `wakeRearms` | 唤醒重开窗次数（休眠唤醒场景应 ≥1） |
| `echoOk` | 最近一次旁路 echo 是否确认成功 |
| `burst` / `windowExpired` / `lastErrName` | 本窗口已发帧数 / 窗口是否过期 / 最近错误 |

## 验证状态

- [x] host 回归：`python3 tests/test_tlssc_restore_echo_host.py` 通过
      （6 profile × DLC6/8 矩阵 + 全部唤醒断言，ASan/UBSan）。
- [ ] 实车冷启动：上电后不重启车机，确认 AP 可用；`eap.replayOk>0`、`cacheLen=6`。
- [ ] 实车休眠唤醒（不断电情形）：`wakeRearms≥1`，唤醒后不重启车机。
- [ ] 实车休眠断电冷启动情形：同上按冷启动验收。
- [ ] 行驶中回归：旁路 echo 正常（`echoOk=true` 时补发让位），无总线错误率上升。

实车验证必须按 `AGENTS.md` 接线基准（13/14=Chassis=CAN B，9/10=Body=CAN A）。
参考项目均只声明小范围实车测试，本方案同样不预设结论。