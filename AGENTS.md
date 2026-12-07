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

## 对测试与评估的要求

- 编写或评估任何测试（`tests/` 下的 host 测试、台架/实车验证）时，RX/TX 通道路由必须按上述接线判断：Body 报文只应出现在 CAN A，Chassis 报文只应出现在 CAN B。
- 涉及 Party CAN、VH 总线或 YL 拓扑（`VEHICLE_TOPOLOGY_YL_PARTY_VH`）的路径与实车接线不符，不能作为实车行为的验收依据；如需覆盖，仅作代码回归用途并明确标注。
- 提出接线相关改动（如交换 CAN A/B 角色、改引脚定义）前，必须先与本文件的实车事实核对，不得凭假设更改。
- 测试结论中若声明"实车验证通过"，必须确认其总线假设与 13/14=Chassis、9/10=Body 一致。