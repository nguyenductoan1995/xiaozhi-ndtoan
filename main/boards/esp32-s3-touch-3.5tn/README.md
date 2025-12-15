# esp32-s3-touch-3.5tn Board

## 概述

esp32-s3-touch-3.5tn 是一款基于 ESP32-S3 的开发板配置，配备 3.5 英寸 QSPI 触摸显示屏。

## 硬件规格

- **MCU**: ESP32-S3
- **显示屏**: 320x480 QSPI LCD (AXS15231B)
- **触摸屏**: I2C 触摸控制器 (AXS15231B)
- **按钮**: Boot 按钮 (GPIO 0)
- **背光**: PWM 控制 (GPIO 1)
- **音频**: 未配置
- **电池**: ADC 检测 (GPIO 5)

## 引脚配置

### 显示屏 (QSPI)
- CS: GPIO 45
- CLK: GPIO 47
- DATA0: GPIO 21
- DATA1: GPIO 48
- DATA2: GPIO 40
- DATA3: GPIO 39
- TE: GPIO 38 (Tear Effect)
- DC: GPIO 8 (共享触摸 SCL)
- RST: 未使用
- BL: GPIO 1 (背光)

### 触摸屏 (I2C)
- SDA: GPIO 4
- SCL: GPIO 8 (共享显示屏 DC)
- INT: 未配置
- RST: 未配置

### 其他
- Boot 按钮: GPIO 0
- 电池 ADC: GPIO 5

## 编译和烧录

### 使用 release.py 脚本（推荐）

```bash
python scripts/release.py esp32-s3-touch-3.5tn
```

### 手动编译

1. 设置目标芯片：
   ```bash
   idf.py set-target esp32s3
   ```

2. 配置开发板：
   ```bash
   idf.py menuconfig
   ```
   导航到 `Xiaozhi Assistant` -> `Board Type`，选择 `ESP32-S3 Touch 3.5TN`

3. 编译和烧录：
   ```bash
   idf.py build flash monitor
   ```

## 注意事项

- 显示屏使用 QSPI 接口，需要 SPI2_HOST
- 触摸屏使用 I2C 接口，地址为 0x3B
- GPIO 8 同时用于显示屏 DC 和触摸屏 SCL，这是硬件设计
- 音频功能未配置，使用 DummyAudioCodec

## 参考资料

- [自定义开发板指南](../../../docs/custom-board.md)

