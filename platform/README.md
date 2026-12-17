# 平台补丁说明

本仓库的固件依赖两处 SDK 侧的改动（不随本仓库源码分发）：

## 1. 事件池扩容（必须）

`device/hisilicon/hispark_pegasus/sdk_liteos/app/wifiiot_app/src/app_main.c`

```diff
-#define APP_INIT_EVENT_NUM  4
+#define APP_INIT_EVENT_NUM  16
```

原因：默认只有 4 个事件，SPI0（OLED）和 I2C0/UART 等外设初始化会返回
`HI_ERR_EVENT_CREATE_NO_HADNLE (0x80000241)`，导致 OLED 或传感器初始化失败。

## 2. I2C 组合读写 HAL（`hal_iot_i2c_ex.c`）

SHT30 需要用 `IoTI2cWriteread`（写命令后立即读 6 字节），但 SDK 默认没有把
`applications/sample/wifi-iot/app/iot_hardware_hals/src/hal_iot_i2c_ex.c`
编进固件。本仓库 `firmware/AITerminal/BUILD.gn` 里直接引用了这个文件：

```
"../iot_hardware_hals/src/hal_iot_i2c_ex.c",
```

并保留了 `platform/hal_iot_i2c_ex.c` 作为参考副本（内容与 SDK 自带的一致）。
