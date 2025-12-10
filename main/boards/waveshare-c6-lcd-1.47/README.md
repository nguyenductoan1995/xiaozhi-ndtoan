# Waveshare ESP32-C6-LCD-1.47

## 产品链接 / Product Links

- [Waveshare Store](https://www.waveshare.com/esp32-c6-lcd-1.47.htm)
- [Wiki](https://www.waveshare.com/wiki/ESP32-C6-LCD-1.47)

## 主要硬件特性

- ESP32-C6FH4（单核 RISC-V，4MB Flash）
- 1.47" ST7789 LCD，172×320，背光使用 `GPIO22`
- 板载 TF Card（SPI: CS=GPIO4，MOSI=GPIO6，MISO=GPIO5，SCLK=GPIO7）
- 单颗 WS2812 RGB LED（GPIO8）
- BOOT 按键（GPIO9）以及复位按键（EN）
- USB Type-C（原生 USB-Serial/JTAG）

> ⚠️ 板载并未集成麦克风或功放。本配置默认使用 `NoAudioCodecSimplex`，需要通过 12PIN GPIO 排针连接 I2S 麦克风 / 喇叭模块。可根据实际连线修改 `config.h` 中的音频引脚定义。

## 编译步骤

```bash
git clone https://github.com/78/xiaozhi-esp32.git
cd xiaozhi-esp32
idf.py set-target esp32c6
idf.py menuconfig    # Xiaozhi Assistant -> Board Type -> Waveshare ESP32-C6-LCD-1.47
idf.py build
idf.py -p /dev/ttyACM0 flash monitor
```

## 操作说明

- **BOOT**：接入 Wi-Fi 前点击进入配网；已联网时点击用于唤醒/打断对话
- **RGB LED**：指示设备状态，可通过系统设置调整亮度
- **TF Card**：与 LCD 共享 SPI 总线，默认 `spi_host=SPI2_HOST`；如需禁用可注释 `TF_CARD_*` 宏并在板级代码中跳过初始化

## 进一步定制

- 若需要启用 TF 卡文件系统，可仿照 `wireless-tag-wtp4c5mp07s` 开发板，在 `esp32-c6-lcd-1.47.cc` 中挂载 SDSPI，并复用 `SPI2_HOST`
- 如需外接音频编解码器（ES8311 / ES7210），可复用 `I2S` 引脚并在 `GetAudioCodec()` 中更换对应实现
- 文本/图标字体、表情资源等可在 `main/CMakeLists.txt` 中参照其它开发板进行调整
