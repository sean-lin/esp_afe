#pragma once

#ifdef USE_ESP32

#include "esphome/core/component.h"
#include "esphome/core/automation.h"
#include "esphome/core/ring_buffer.h"
#include "esphome/components/microphone/microphone_source.h"

#include "esp_afe_sr_iface.h"
#include "esp_afe_sr_models.h"
#include "esp_wn_iface.h"
#include "esp_wn_models.h"
#include "model_path.h"

#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <freertos/queue.h>

#include <memory>
#include <string>

namespace esphome {
namespace esp_afe {

enum class State : uint8_t {
  IDLE,
  STARTING,
  RUNNING,
  STOPPING,
};

class EspAfeComponent : public Component {
 public:
  void setup() override;
  void loop() override;
  float get_setup_priority() const override;
  void dump_config() override;

  void start();
  void stop();
  bool is_running() const { return this->state_ == State::RUNNING; }

  void set_microphone_source(microphone::MicrophoneSource *source) { this->mic_source_ = source; }
  void set_wake_word_model(const std::string &model) { this->wake_word_model_ = model; }

  Trigger<std::string> *get_wake_word_detected_trigger() { return &this->wake_word_detected_trigger_; }

 protected:
  // AFE handles
  esp_afe_sr_iface_t *afe_handle_{nullptr};
  esp_afe_sr_data_t *afe_data_{nullptr};
  srmodel_list_t *sr_models_{nullptr};
  int feed_chunk_size_{0};

  // Audio
  microphone::MicrophoneSource *mic_source_{nullptr};
  std::shared_ptr<RingBuffer> ring_buffer_;

  // FreeRTOS
  TaskHandle_t feed_task_handle_{nullptr};
  TaskHandle_t detect_task_handle_{nullptr};
  QueueHandle_t detection_queue_{nullptr};

  // Trigger
  Trigger<std::string> wake_word_detected_trigger_;

  // Config
  std::string wake_word_model_{"wn9_hilexin"};
  volatile State state_{State::IDLE};

  // Task entry points
  static void feed_task_entry(void *param);
  static void detect_task_entry(void *param);
  void feed_task_();
  void detect_task_();
};

}  // namespace esp_afe
}  // namespace esphome

#endif  // USE_ESP32
