# SmartKnob —— 基于 ESP32-S3 的联网力反馈智能旋钮

## V2.0

适配 R4.6 主板。主菜单按下旋钮进入，S-Dial 支持短按播放或暂停、长按切换模式和快速逆转返回。管理页支持 Home Assistant 绑定、状态回传和环境记录导出。

[软件审计与测试方法](docs/SOFTWARE_AUDIT.md) · [硬件与软件架构](docs/ARCHITECTURE.md) · [问题记录](docs/BUGS.md)

本版通过主机模拟与 ESP32-S3 构建验证，尚未完成整机带载测试。上电前请阅读审计报告中的台架测试说明。管理页仅限可信网络使用。

> **English summary**: A networked haptic smart knob on ESP32-S3 — 13 BLDC+FOC detent modes
> with an MT6701 encoder, LVGL 9.2 touch UI, BLE HID Surface Dial emulation for Windows
> (track / volume / scroll / system dial modes), MQTT + Home Assistant, SCD40 environment
> monitoring, and a built-in web dashboard with config & OTA. Docs are Chinese-only;
> start from [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) for the full design.

基于 BLDC + FOC 的力反馈旋钮，参考 X-Knob 与 scottbez1/SmartKnob，结合 SimpleFOC 硬件方案实现。

- 本地：LVGL 9.2 终端 UI（旋钮 + 触摸交互）+ 13 种力反馈手感 + 环境监测
- PC：BLE HID 仿 Surface Dial（Windows 10 1903+ 免驱），切歌/音量/滚动/系统拨号盘
- 智能家居：MQTT 接入 Home Assistant，设备槽位可在 Web 上自由配置
- 管理：Web 页面配置 WiFi/MQTT/HA 设备 + 环境趋势 + OTA 固件升级

> 硬件架构、设计决策、历史 Bug 与防回退规则见 [`docs/ARCHITECTURE.md`](docs/ARCHITECTURE.md) 与 [`docs/BUGS.md`](docs/BUGS.md)。

## 硬件

| 部件 | 型号/规格 | 接口 |
|---|---|---|
| 主控 | ESP32-S3 N16R8 | 16MB Flash，8MB PSRAM，CPU 160MHz |
| 显示屏 | ST7789 240x320 RGB565 | SPI2 @80MHz，双缓冲 DMA |
| 触摸 | XPT2046 | 与 LCD 共用 SPI2（CS=14），四点校准 |
| 电机 | BLDC 2804（7 极对） | SimpleFOC 3PWM / MCPWM，12V 供电、限幅 5V |
| 编码器 | MT6701 | ABZ 增量模式，A=GPIO7，B=GPIO4，PPR=1024 (CPR=4096) |
| 旋钮按压（R4.6） | SW3、SW4、SW5 并联 | GPIO42，低电平有效，R24 上拉 |
| 环境传感器 | SCD40（CO2/温/湿） | I2C0 @100kHz（SDA=5，SCL=6） |
| 指示灯 | WS2812 单颗 | RMT，GPIO48 |
| 网络 | WiFi STA + MQTT(HA) + Web 配置/OTA | — |

完整 GPIO 定义见各组件 Kconfig 与源码。

## 功能

- **13 种力反馈手感模式**（无边界/边界/多圈/开关/自动回中/精细/粗略/磁性档位/回中带制动/调节器），SimpleFOC 力反馈算法（snap point、endstop、死区、怠速漂移校正）
- **S-Dial 电脑控制**（BLE HID，Windows 10 1903+ 原生 Surface Dial 协议 + 媒体键兼容模式）：
  - 首次使用默认音量，之后记住上次选择。长按旋钮 0.65 秒或点按屏幕模式键，按音量 → 滚轮 → 表盘 → 切歌循环切换
  - 表盘模式：旋转由 Windows 系统拨号盘处理，长按中央弹系统圆盘菜单
  - 中央短按 = 播放/暂停，上一首/下一首恒可用，触摸手势横滑音量、竖滑滚轮
- **LVGL 9.2 页面系统**（居中放大焦点，按功能区分灯光开关、空调调节、媒体控制和手感表盘）
- **Home Assistant**：MQTT Discovery（传感器 + 设备自动化触发器 + level 通道），
  在网页“家居”里管理灯和空调（最多 6 台）。点“绑定与测试”即可复制单台自动化，或下载专属蓝图，保存至 HA 后测试双向状态回传
- **环境监测**：SCD40 CO2/温湿度，设备端 2 小时趋势图 + Web 24 小时趋势 + HA 状态
- **Web 管理台**：[五页管理台](docs/ARCHITECTURE.md#16-webcfg)，含手感与蓝牙遥控、环境曲线与 Excel / CSV 导出、Wi-Fi/MQTT 配置、[家居绑定与测试](docs/ARCHITECTURE.md#161-apiset)、OTA 和网页配置清除。限可信隔离网络。
- **BLE HID Surface Dial 协议**：Windows 免驱识别（Rudimentary Dial），支持系统圆盘菜单
- 主菜单旋转选中，按下旋钮立即进入高亮项，触摸仍可直接进入。返回时保留焦点。SW3、SW4、SW5 共同构成一个按键。
- 家居列表点选设备。灯光可点开关或旋转控制。空调右上角为电源，点温度区或风速标题后旋转，风速档位也能直接点选。青色边框表示当前旋钮控制的项目。未同步的数值显示为 -- 或不高亮档位。
- 编辑设置时按下旋钮撤销本次预览，点按编辑区保存。家居控制和工厂触摸测试先退到各自的列表。手感测试中快速旋转用于体验手感，按旋钮或横滑返回。
- S-Dial 短按旋钮播放/暂停，长按切换模式。快速连续逆时针转 10 格（350 ms 内）返回主菜单，也可以点左上角。普通逆转停顿约 100 ms 后发送，避免退出时误操作电脑。按住屏幕中央键操作 Windows 表盘时不触发甩动返回。
- 屏幕亮度/自动熄屏（NVS 持久化）+ 工厂测试页

## 注意

- 分区表含 otadata、应用分区 3MB×3；**首次烧录建议先 `idf.py erase-flash`**。
- BLE HID 报文协议是"纯数据"形态（不带 Report ID 前缀），改动前必读
  [`docs/ARCHITECTURE.md` §14.2](docs/ARCHITECTURE.md)。
- Motor FOC 校准只持久化接线方向，零电角每次开机重新锚定（ABZ 增量编码器无绝对
  零位，跨重启复用零电角会导致开机失控，见 `docs/BUGS.md` BUG-021）。

## 软件结构

ESP-IDF 组件化（`components/`）：

```
main/          应用入口、任务编排
components/
  motor/       电机控制任务 + 力反馈引擎（SimpleFOC + MT6701，独占 core1）
  display/     ST7789 + XPT2046 + LVGL 移植层
  ui/          页面系统（smartknob_ui + pages/，page_mgr 生命周期管理）
  input/       旋钮输入（Motor 快照、按压去抖 → 事件队列）
  blehid/      BLE HID（Surface Dial + Consumer + Mouse）
  mqtt_ha/     Home Assistant MQTT（发现/动作/level 通道）
  hass_cfg/    HA 设备槽位配置解析（Web 表单 → NVS）
  webcfg/      Web 管理台 + OTA + NVS 配置
  wifi/        WiFi STA + SoftAP 配网回退
  scd40/       SCD40 驱动（上电 1s 时序 + 全链路失败自愈退避）
  env_hist/    环境历史环形缓冲（PSRAM）
  app_state/   跨任务环境/网络状态快照
  led/         WS2812 状态灯（RMT，多任务互斥）
```

## 构建与烧录

依赖：ESP-IDF v5.5.5（LVGL 9.2.0、esp_simplefoc 1.4.1 等第三方组件由
`main/idf_component.yml` 声明，编译时自动拉取到 `managed_components/`）。

Windows 项目脚本（推荐）：

```powershell
powershell -ExecutionPolicy Bypass -File tools\build.ps1 build
powershell -ExecutionPolicy Bypass -File tools\build.ps1 flash
```

脚本会自动探测 ESP-IDF 安装位置；探测不到时显式指定一次：

```powershell
powershell -ExecutionPolicy Bypass -File tools\build.ps1 -IdfPath C:\Espressif\frameworks\esp-idf-v5.5.5 build
```

也可以在官方 "ESP-IDF PowerShell" 里直接用 `idf.py`，不必经过本脚本。

标准 idf.py 流程：

```bash
idf.py set-target esp32s3
idf.py build
idf.py -p COMx flash monitor
```

**首次烧录建议先 `idf.py erase-flash`**（分区表含 otadata，应用分区 3MB×3）。

## 配置

- R4.6 默认启用 `CONFIG_KNOB_PRESS_ENABLE`。旧硬件若将 GPIO42 用于其他功能，在 `menuconfig → Knob Input` 中关闭此项。
- WiFi / MQTT / HA 设备：设备开机后通过 Web 管理页（`http://<设备IP>`，
  配网模式 `192.168.4.1`）写入 NVS，**凭据不提交到仓库**（`sdkconfig` 已被
  `.gitignore` 排除，`sdkconfig.defaults` 无敏感默认值）。
- 中文 UI 文案修改后运行 `python tools/gen_msyh_font.py` 重新生成字库，
  再用 `python tools/check_glyphs.py` 校验覆盖。
- 触摸首次使用会进入四点校准向导（XPT2046 通用数据手册的轴向与本面板
  玻璃接线不一致，必须以实测校准为准）。

## 文档

- [R4.6 软件审计和样机验收清单](docs/SOFTWARE_AUDIT.md) —— 包含已修复问题、未验证风险、主机回归及首测边界
- [`docs/ARCHITECTURE.md`](docs/ARCHITECTURE.md) —— 软件架构、任务/数据流、
  校准与 NVS 设计、防回退规则（改代码前先读）
- [`docs/BUGS.md`](docs/BUGS.md) —— 历史 Bug 记录、根因、回归防护、硬件实测清单

## 致谢与第三方声明

本项目站在这些开源项目的肩膀上（按借鉴内容标注许可证与范围）：

| 项目 | 许可证 | 借鉴内容 |
|---|---|---|
| [scottbez1/SmartKnob](https://github.com/scottbez1/SmartKnob) | 见其仓库 | 力反馈旋钮思路、手感参数体系（未复制代码，算法自行实现） |
| [SmallPond/X-Knob](https://github.com/SmallPond/X-Knob) | MIT | LVGL UI 风格（三副本循环列表/Apple 风格表盘）、页面架构思路 |
| [esp32-surface-dial](https://github.com/) | Apache-2.0 | Surface Dial BLE HID 协议验证参考 |
| [super-dial](https://github.com/) | MIT | ESP32-S3 Surface Dial 量产实现参考 |
| [Surface_Dial_Arduino](https://github.com/)（含 TrinketHidCombo，GPL-3.0） | AGPL-3.0 / GPL-3.0 | Rudimentary Dial 报文约定与描述符形态参考 |
| [Espressif esp-iot-solution `usb_surface_dial`](https://github.com/espressif/esp-iot-solution) | Apache-2.0 | 官方 Surface Dial HID 描述符与报文编码参考 |

第三方编译依赖（随 `main/idf_component.yml` 自动拉取，各组件自带许可证文件）：
LVGL 9.2.0（MIT）、esp_simplefoc 1.4.1（MIT）、ESP-IDF 5.5.5（Apache-2.0）。

本项目自身代码以 [GPL-3.0](LICENSE) 发布——该许可与上述所有参考项目的许可证兼容；
如认定某借鉴构成衍生，其原始许可义务（保留版权声明/许可文本）依各项目条款履行。

## 许可证

本项目以 [GPL-3.0](LICENSE) 发布。
