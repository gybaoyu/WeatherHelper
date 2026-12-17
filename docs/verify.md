# 实测记录 · verify.md

> 2026-12-17 更新：语音模块（E53-7 / VB6602）固件闭源、串口不吐数据（5 档波特率 + 唤醒词实测均无字节），
> 已改为 **E53-2 电机+温湿度板** 方案（按键 + SHT30 + 红外 + LED + 电机），产品名 **WeatherHelper**。
> 当前固件 v7.0：OLED 三页轮播（室内 / 深圳天气 / DS 建议），每 30 分钟自动请求一次 DeepSeek，
> 单击按键查询、双击切换自动风扇，天气来自 Open-Meteo（深圳大学坐标）。
> 已实测通过：SHT30 读数、按键、DeepSeek HTTPS（200 OK + JSON 解析）、Open-Meteo 天气、
> OLED 中文显示、风扇 PWM、HTTP Date 校时。

> 对应《交接文档》§4 的 12 项待验证清单。谁测谁签字，数据直接进报告。

| # | 待验证 | 结论 | 证据 / 数据 | 日期 |
|---|---|---|---|---|
| V1 | E53 第 18/19 脚是否 = GPIO06/GPIO05 | ✅ 已确证 | ① 原理图：19 脚语音板相对 20 脚插座整体偏移一位，电源脚 10/11/12/13 正好对齐 11/12/13/14；② 实测 GPIO07 驱动语音板 LED2 闪 4 下；③ 引脚探测 GPIO5 下拉读到 1（模块 TX 正在驱动高电平），说明 UART 线已接通 | 2026-12-07 |
| V2 | 语音板波特率与帧格式 | ⏳ 未抓到 | 115200/9600/19200/38400/57600 五档轮流监听，念「前进/后退/暂停/小鸿小鸿」，**未收到任何字节**；模块 TX 空闲为高（已接） | 2026-12-07 |
| V3 | 能否播任意中文（TTS） | ⏳ 未验证 | 取决于 V2 协议 | — |
| V4 | 内置词条清单 | ⏳ 部分 | 上电播报「欢迎使用智能电动车」（仅冷上电，RST 不复位 5V）；念「小鸿小鸿」曾有一次声音反应，之后无反应 | 2026-12-07 |
| V5 | E53 第 4 脚 ADC 通道 | ☐ | — | — |
| V6 | OLED 能否点亮 | ✅ 已确证 | SH1106 128×64 四线 SPI，v2 起屏正常显示 4 行 ASCII；SPI 初始化需先 `hi_spi_deinit(HI_SPI_ID_0)` | 2026-12-07 |
| V7 | 三色灯颜色归属 | ⏳ 部分 | GPIO07 → 语音板 LED_SW1 → Q2 → LED2（实测闪 4 下可见）；核心板三色灯对应颜色待逐路确认 | 2026-12-07 |
| V8 | DeepSeek 证书链长度与指纹 | ✅ 已确证 | TLS1.2，`ECDHE-RSA-AES256-GCM-SHA384`；链 3 张（叶子 + TrustAsia DV TLS RSA CA 2025 + DigiCert Global Root G2），PEM 7189 B，DER ≈ 3.3 KB；根证书已内嵌 | 2026-12-07 |
| V9 | 裁剪后单次请求峰值堆 | ✅ 已测 | 池 182272 B；TLS 前 free 92460 B → 握手后 62156 B（≈30 KB）；峰值 used 126328 B，`malloc_fail=0` | 2026-12-07 |
| V10 | 端到端时延基线 | ⏳ 待测 | 需在完整链路（语音→LLM→屏）后测 | — |
| V11 | 固件基线大小 | ✅ | v5（含 mbedTLS）= 774928 B；v4（无 TLS）= 692080 B；应用区约剩 250 KB | 2026-12-07 |
| V12 | UART1 是否与 J2 排针硬连 | ☐ | — | — |

## P2 决策门（原定 12/14）提前通过

v5 固件实测日志（`logs/serial_165458.log`）：

```
[TLS] HANDSHAKE OK version=TLSv1.2
[TLS] cipher=TLS-ECDHE-RSA-WITH-AES-256-GCM-SHA384 verify=00000000
[TLS] request 315 bytes
[TLS] RESPONSE 1092 bytes
---- resp head ----
HTTP/1.1 200 OK
Server: openresty
Content-Type: application/json
x-ds-trace-id: 6951bdad15295a35130683c626b60acf
```

**结论：方案 A（端侧 HTTPS 直连）成立，不需要切方案 B（MQTT 转发）。**

## 环境坑（新环境必读）

1. **USB 控制器会挂**：2026-12-07 16:51 出现 `xhci_hcd ... HC died`，串口与摄像头一起消失。
   救活命令（不用重启）：
   ```bash
   echo 1 | sudo tee /sys/bus/pci/devices/0000:04:00.3/remove
   sleep 2
   echo 1 | sudo tee /sys/bus/pci/rescan
   ```
2. **串口设备名会变**：RST/重插后 CH340 可能在 ttyUSB0/1/2 之间跳。已加 udev 固定别名：
   `/etc/udev/rules.d/99-hi3861.rules` → `/dev/tty3861`。
3. **RST 要“点按”不要长按**：长按复位期间 CH340 的 TX 会串到 RX，工具读到自己的握手帧乱码；而且芯片被按在复位里，ROM 下载窗口永远不会打开。
4. **烧录前清残留进程**：Ctrl+Z 只挂起不退出，会一直占着串口 → 下次烧录必失败。用 `pkill -9 -f hiburn.py`。
5. **烧录脚本**：`~/AIHelper/tools/flash_and_log.sh`（自动清进程、自动等串口重新枚举、自动抓日志）。
6. **SDK 平台改动**：`device/hisilicon/hispark_pegasus/sdk_liteos/app/wifiiot_app/src/app_main.c`
   里 `APP_INIT_EVENT_NUM` 由 4 改为 16，否则 SPI0 与 UART1 只能二选一（事件池耗尽，返回 `0x80000241`）。
