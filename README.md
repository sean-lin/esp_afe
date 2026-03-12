# ESP-AFE 语音唤醒组件

ESPHome 自定义组件，基于 ESP32 的 AFE（Audio Front End）实现本地语音唤醒功能。

## 功能特性

- 基于 ESP-SR 框架的本地语音唤醒
- 支持多种中文唤醒词模型
- 集成噪声抑制（NS）和语音活动检测（VAD）
- 使用 FreeRTOS 多任务处理音频流
- 支持 PSRAM 内存分配优化

## 支持的唤醒词

| 模型 | 唤醒词 |
|------|--------|
| wn9_hilexin | 你好小乐 |
| wn9_hiesp | 你好小智 |
| wn9_xiaoying | 小影小影 |
| wn9_nihaoxiaozhi | 你好小智 |

## 使用方法

### 1. 添加到 ESPHome 配置

```yaml
external_components:
  - source:
      type: local
      path: components

esp_afe:
  microphone:
    adc:
      pin: GPIO35
  wake_word_model: wn9_hilexin
  on_wake_word_detected:
    - logger.log: "Wake word detected!"
```

### 2. 分区表配置

确保 `partitions.csv` 包含模型分区：

```
model,  data, spiffs, , 4M,
```

### 3. 硬件要求

- ESP32 系列芯片（推荐 ESP32-S3）
- PSRAM 建议 8MB 以上
- 单麦克风输入

## 依赖

- ESPHome >= 2023.12.0
- ESP-IDF >= 5.0
- esp-sr v1.8.0

## 许可证

MIT License
