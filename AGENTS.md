# AGENTS.md

## 实车接线基准（Ground Truth）

实际车上 T2CAN 接入的连接器引脚如下，这是硬件事实，**后续所有测试、验证、行为评估都必须以此为基准**：

| 连接器引脚 | 总线 | 对应固件通道 | 控制器 |
|-----------|------|-------------|--------|
| 13 / 14 | Chassis CAN（底盘） | CAN B | ESP32-S3 TWAI（TX=GPIO7, RX=GPIO6） |
| 9 / 10 | Body CAN（车身） | CAN A | MCP2515（SPI，CS=GPIO10, RST=GPIO9） |

即实车为 **Body + Chassis** 拓扑（`VEHICLE_TOPOLOGY_STANDARD_BODY_CHASSIS`，见 `vehicle_profile.h`）：

- CAN A = Body：TSL9 滚轮输入、Advanced EAP / Auto Blinker 等车身控制走此路。
- CAN B = Chassis：DAS_status `0x399`、NAG hands-on、ISA 等底盘状态走此路。

注意：上表中的 13/14、9/10 是**车辆连接器引脚编号**，不是 ESP32 GPIO 编号（GPIO 映射见 `pin_config.h`，勿混淆）。

## 实车车型环境（Ground Truth）

- 车型：**2022 款 Model Y 标准续航（RWD）**，Standard 3/Y Body+Chassis 拓扑；不是 Model Y L，不是老款 Model S。
- TLSSC 相关事实：
  - 本车原生 `0x331 DAS_autopilotConfig` 为 **DLC 6**。固件按 6/8 双长度设计；缓存与补发必须保留真实长度，**不得补齐成 8 字节**（P4can-universal-noreboot-plus 实车修正记录：8 字节帧冷唤醒会被车机丢弃，见其 `tlssc_norestart.h` 与 CHANGELOG）。
  - 0x331 走 CAN B（Chassis）；目标使用场景为 `bannedCar + tlsscRestoreEnabled`（被封车辆 + TLSSC 恢复）。
  - YL / Party / VH 路径不适用于本车，仅作代码回归用途（见下节）。

## 供电方式（Ground Truth）

- T2CAN 设备由**扶手箱内 USB 接口供电**。
- 对测试与行为评估的含义：
  - 车辆休眠时扶手箱 USB 可能断电，设备随之**冷启动**；唤醒后走「上电窗口 + NVS 缓存」路径。不得假设设备在整个休眠期间保持在线。
  - 设备上电时机取决于 USB 供电时序，可能晚于车机（MCU）启动；补发窗口与 MCU 读配置的时序竞态必须按此评估，不得假设设备先于 MCU 就绪。
  - 「休眠唤醒重新开窗」路径只覆盖休眠期间 USB 仍供电的情形；实车验收必须分别覆盖「休眠断电冷启动」与「休眠不断电唤醒」两种情形。
  - USB 实际断电/保持行为未实测前，以上按「可能断电」保守处理。

## 构建方式（Ground Truth）

- **禁止推送远端，除非用户明确要求**。`git push`（含 tag 推送）必须先得到用户当次明确指令；不得以 CI、同步、收尾等理由自行推送。本地 commit 不受此限。
- **不要在本地编译固件**。本机网络下载 Arduino 工具链极慢，固件构建一律走 GitHub Actions（`.github/workflows/build.yml`，仓库 `febelery/t2can-universal-unlock`）。
- **构建与版本 tag 关联**：推送 `v*` tag 才触发编译并发布同名 Release；main 的普通推送（含临时推送）不编译。也可在 Actions 页手动触发（workflow_dispatch）。产物：`T2CAN-Universal-v3.31-LP_YL.OTA.bin`（网页升级，仅 app 分区）与 `T2CAN-Universal-v3.31-LP_YL.FULLFLASH.merged.bin`（16MB 整片线刷），附 SHA256SUMS.txt。
- 不要为本地编译安装 arduino-cli / esp32 core / mcp2515 库；本地验证仅限 host 测试（`python3 tests/*.py`）与面板重建（`python3 tools/build_dashboard.py`）。

## 对测试与评估的要求

- 编写或评估任何测试（`tests/` 下的 host 测试、台架/实车验证）时，RX/TX 通道路由必须按上述接线判断：Body 报文只应出现在 CAN A，Chassis 报文只应出现在 CAN B。
- 涉及 Party CAN、VH 总线或 YL 拓扑（`VEHICLE_TOPOLOGY_YL_PARTY_VH`）的路径与实车接线不符，不能作为实车行为的验收依据；如需覆盖，仅作代码回归用途并明确标注。
- 提出接线相关改动（如交换 CAN A/B 角色、改引脚定义）前，必须先与本文件的实车事实核对，不得凭假设更改。
- 测试结论中若声明"实车验证通过"，必须确认其总线假设与 13/14=Chassis、9/10=Body 一致。