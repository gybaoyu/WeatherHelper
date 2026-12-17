# WeatherHelper

基于 Hi3861（OpenHarmony LiteOS-M）的桌面 AI 天气小站：内置温湿度传感器采集室内环境，
通过 Wi-Fi 联网获取深圳实时天气，调用 DeepSeek 大模型生成简短的生活建议，
在 1.3 寸 OLED 上分页展示，并用风扇 / LED / 电机做出联动反馈。

> 课程：鸿蒙南向设备开发高级课程 · 期末大作业 · 题目二「AI 创意智能终端」
> 参考方向②：AI 智能气象播报员

---

## 功能

- **室内感知**：SHT30 温湿度传感器（I2C0），每 2 秒刷新
- **室外天气**：Open-Meteo 免 key 接口，坐标深圳大学（22.5333, 113.9304），每 10 分钟刷新
  - 天气现象（晴/多云/阴/小雨/雷雨…）、室外温度、湿度、风力、云量、今日最高/最低温、今日降雨
- **AI 建议**：DeepSeek `chat/completions`，强制 JSON 输出（`say` / `lines[1~3]` / `fan` / `led`）
  - 提示词同时注入室内温湿度、是否有人（红外）、深圳实时天气、当前时间
  - 每 30 分钟自动请求一次；单击按键可随时手动请求
- **OLED 三页轮播**（每页 5 秒）
  1. 室内页：室内温湿度（带“室内”标识）+ 操作说明
  2. 天气页：深圳实时天气
  3. 建议页：AI 建议（最多 4 行、每行 ≤8 字，可连成一段话；不重复室温）
- **按键**
  - 单击：立即请求一次 AI 建议
  - 双击：切换「是否允许 AI 自动开风扇」（默认关闭；切换结果弹出 2 秒提示）
- **联动**：AI 建议开风扇时以 PWM（25% 占空比）驱动 E53-2 板载电机；LED 按建议亮灭

## 硬件

| 部件 | 型号 | 说明 |
|---|---|---|
| 主控 | Hi3861V100 核心板 V4.0 | 160 MHz RISC-V，352 KB SRAM，2 MB Flash，2.4 G Wi-Fi |
| 底板 | 多功能底板 V0.4 | E53 20 pin 插座 + OLED 7 pin 接口 + 2×10 核心板排针 |
| 屏幕 | 1.3″ SH1106 128×64 OLED | 四线 SPI（SPI0） |
| 扩展板 | E53-2 电机+温湿度板 | SHT30-DIS-B + 按键 + LED + 电机 + 红外，19 pin（相对 20 pin 插座偏移一位） |

### 引脚映射

| 功能 | 位号 | Hi3861 |
|---|---|---|
| OLED SCLK / MOSI / RES / DC / CS | U1 3/4/5/6/7 | GPIO10 / GPIO09 / GPIO08 / GPIO11 / GPIO12 |
| SHT30 SDA / SCL | E53-2 9 / 8（插座 10 / 9） | GPIO13 / GPIO14（I2C0，地址 0x44） |
| 按键 KEY-1 | E53-2 18（插座 19） | GPIO05（低电平有效，板载 1k 上拉） |
| LED1 | E53-2 17（插座 18） | GPIO06（高电平点亮） |
| 电机 motor_sw | E53-2 7（插座 8） | GPIO02（PWM2，高电平转） |
| 红外输出 | E53-2 4（插座 5） | GPIO07（高电平=检测到物体） |
| 串口（烧录/日志） | Type-C → CH340E | UART0 GPIO03/GPIO04，115200 8N1 |

> 注意：E53-2 板与语音板一样是 19 脚，相对 20 脚插座整体偏移一位（引脚 N 插到插座 N+1），
> 电源脚 10/11/12/13 正好对齐插座 11/12/13/14。插的时候不要插错方向。

## 目录结构

```
WeatherHelper/
├── firmware/AITerminal/        # 固件源码（放到 SDK 的 applications/sample/wifi-iot/app/ 下编译）
│   ├── BUILD.gn
│   ├── main.c                  # 入口、三页轮播、按键、定时任务
│   ├── include/                # 头文件（config.h.example 为配置模板，config.h 不进 git）
│   └── src/
│       ├── sht30.c             # SHT30 驱动（I2C0）
│       ├── board_io.c          # 按键 / LED / 电机(PWM) / 红外
│       ├── net_wifi.c          # Wi-Fi STA 连接 + DHCP
│       ├── net_https.c         # mbedTLS HTTPS（GET/POST、chunked 解码、CA 校验）
│       ├── llm.c               # DeepSeek 提示词、JSON 校验、兜底建议
│       ├── weather.c           # Open-Meteo 天气解析
│       ├── clock.c             # 用 HTTP Date 头校时（UTC+8）
│       ├── ui.c / font12.c     # OLED 界面 + 12x12 中文字库（3793 字）
│       └── oled.c / gui.c / spi_screen.c   # SH1106 驱动（SPI0）
├── platform/                   # SDK 侧改动说明与补丁
├── tools/gen_font.py           # TTF → 12x12 点阵 → C 数组
├── docs/verify.md              # 实测记录与踩坑
└── README.md
```

## 编译

环境：OpenHarmony 1.0（Hi3861 SDK，含 `hb` 与 `riscv32-unknown-elf` 工具链）。

```bash
# 1) SDK 侧改动：事件池 4 -> 16（见 platform/README.md）
#    device/hisilicon/hispark_pegasus/sdk_liteos/app/wifiiot_app/src/app_main.c
#    #define APP_INIT_EVENT_NUM  4   ->   16

# 2) 拷贝固件
cp -r firmware/AITerminal <SDK>/applications/sample/wifi-iot/app/

# 3) 配置（不进 git）
cd <SDK>/applications/sample/wifi-iot/app/AITerminal/include
cp config.h.example config.h
# 编辑 config.h：WIFI_SSID / WIFI_PASSWORD / DEEPSEEK_API_KEY

# 4) 在 app/BUILD.gn 的 features 中启用 "AITerminal"（并注释掉 08WiFiSTA / 09OLED）

# 5) 编译
cd <SDK 根目录> && ./build_local.sh
# 产物：out/hispark_pegasus/wifiiot_hispark_pegasus/Hi3861_wifiiot_app_burn.bin
```

## 烧录

USB 接核心板 Type-C（CH340E，115200 8N1）。使用 `hiburn` 协议工具（如课程环境里的
`~/hi3861-flash/flash.sh`）：

```bash
cd hi3861-flash
./flash.sh /dev/ttyUSB0
# 看到“等待设备复位…”后点一下 RST（不要长按）
# 出现 Done. 烧录完成！后再点一下 RST 运行新固件
pyserial-miniterm /dev/ttyUSB0 115200
```

## 网络接口

| 用途 | 接口 | 说明 |
|---|---|---|
| AI 建议 | `POST https://api.deepseek.com/chat/completions` | `response_format: json_object`，`stream: false`，Bearer Key |
| 深圳天气 | `GET https://api.open-meteo.com/v1/forecast?...` | 免 key；坐标 22.5333, 113.9304；时区 Asia/Shanghai |
| TLS | mbedTLS 2.16（SDK 预编译 `libmbedtls.a`） | TLS 1.2；内嵌 DigiCert Global Root G2 + ISRG Root X1；无 RTC 不校验有效期 |
| 时间 | HTTP 响应头 `date:` | 取 UTC 换算 UTC+8 |

## 提示词（节选）

```
你是WeatherHelper，桌面上的AI天气小站。根据室内温湿度、是否有人和深圳实时天气给出简短建议。
只输出json，不要markdown、解释或表情符号。
字段：say一句口语播报不超过20个汉字；
lines为1到4行建议，每行不超过8个汉字，可以连成一段通顺的话，不要强行四字词语，只写建议，不要写室内温湿度；
fan为0或1是否建议开小风扇；led只能是red、green、blue、off。
可结合室外天气（下雨带伞、温差添衣），不要编造数据。
```

User 内容示例：

```
当前18:53；室内26.3℃，湿度60%，红外：无人；深圳：阴，室外18.7℃，湿度75%，风2级，今日降雨0.2mm，13.7~20.4℃。请给建议。
```

端侧校验：HTTP 200 才解析；外层 JSON → `choices[0].message.content` → 内层 JSON；
`lines` 最多 3 项、每项最多 8 个字符；显示前过滤字库中没有的字符（emoji/生僻字直接跳过）；
失败时使用本地兜底建议（按温度/湿度给出）。

## 已知限制

- 板子无 RTC：首次请求成功前状态栏时间显示 `--:--`，之后靠 tick 走时。
- 传感器在板子上，受 3.3V 降压、LED/电机驱动和笔记本 USB 口的自发热影响，
  读数可能比房间中央高 1~3℃（可加校准偏移，见 `sht30.c`）。
- 风扇仅在显示 AI 建议页期间运行，随后自动停止。
- `config.h`（含 Wi-Fi 密码与 API Key）已加入 `.gitignore`，仓库中只有 `config.h.example`。
