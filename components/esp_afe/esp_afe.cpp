#ifdef USE_ESP32

#include "esp_afe.h"
#include "esphome/core/log.h"

#include <esp_heap_caps.h>

namespace esphome {
namespace esp_afe {

static const char *const TAG = "esp_afe";

float EspAfeComponent::get_setup_priority() const { return setup_priority::AFTER_WIFI; }

void EspAfeComponent::setup() {
  ESP_LOGI(TAG, "Initializing ESP-AFE...");

  // 1. Load SR models from partition
  this->sr_models_ = esp_srmodel_init("model");
  if (!this->sr_models_) {
    ESP_LOGE(TAG, "Failed to init SR models. Check 'model' partition in partition table.");
    this->mark_failed();
    return;
  }

  // 2. Find WakeNet model
  char *wn_name = esp_srmodel_filter(this->sr_models_, ESP_WN_PREFIX, NULL);
  if (!wn_name) {
    ESP_LOGE(TAG, "No WakeNet model found. Ensure the model is enabled in sdkconfig.");
    this->mark_failed();
    return;
  }
  ESP_LOGI(TAG, "WakeNet model found: %s", wn_name);

  // 3. Configure AFE for single mic, no AEC, with NS + VAD + WakeNet
  afe_config_t afe_config = AFE_CONFIG_DEFAULT();
  afe_config.wakenet_model_name = wn_name;
  afe_config.wakenet_model_name_2 = NULL;
  afe_config.wakenet_init = true;
  afe_config.aec_init = false;   // No echo cancellation (no speaker reference)
  afe_config.se_init = false;    // No BSS (single mic)
  afe_config.ns_init = true;     // Noise suppression
  afe_config.vad_init = true;    // Voice activity detection
  afe_config.agc_init = false;
  afe_config.pcm_config.total_ch_num = 1;
  afe_config.pcm_config.mic_num = 1;
  afe_config.pcm_config.ref_num = 0;
  afe_config.pcm_config.sample_rate = 16000;
  afe_config.memory_alloc_mode = AFE_MEMORY_ALLOC_MORE_PSRAM;
  afe_config.afe_perferred_core = 1;
  afe_config.afe_perferred_priority = 5;
  afe_config.afe_ringbuf_size = 50;
  afe_config.afe_mode = AFE_MODE_LOW_COST;

  // 4. Create AFE instance
  this->afe_handle_ = (esp_afe_sr_iface_t *) &ESP_AFE_SR_HANDLE;
  this->afe_data_ = this->afe_handle_->create_from_config(&afe_config);
  if (!this->afe_data_) {
    ESP_LOGE(TAG, "Failed to create AFE instance. Check PSRAM availability.");
    this->mark_failed();
    return;
  }

  // 5. Get chunk sizes
  this->feed_chunk_size_ = this->afe_handle_->get_feed_chunksize(this->afe_data_);
  ESP_LOGI(TAG, "AFE feed chunk size: %d samples", this->feed_chunk_size_);

  // 6. Create ring buffer (store ~500ms of audio)
  size_t rb_size = this->feed_chunk_size_ * sizeof(int16_t) * 16;
  this->ring_buffer_ = RingBuffer::create(rb_size);
  if (!this->ring_buffer_) {
    ESP_LOGE(TAG, "Failed to allocate ring buffer (%u bytes)", rb_size);
    this->mark_failed();
    return;
  }

  // 7. Register microphone data callback
  this->mic_source_->add_data_callback([this](const std::vector<uint8_t> &data) {
    if (this->state_ == State::RUNNING && this->ring_buffer_) {
      this->ring_buffer_->write((void *) data.data(), data.size());
    }
  });

  // 8. Create detection queue
  this->detection_queue_ = xQueueCreate(1, sizeof(int));
  if (!this->detection_queue_) {
    ESP_LOGE(TAG, "Failed to create detection queue");
    this->mark_failed();
    return;
  }

  // 9. Create FreeRTOS tasks
  BaseType_t ret;
  ret = xTaskCreatePinnedToCore(feed_task_entry, "afe_feed", 4096, this, 5, &this->feed_task_handle_, 1);
  if (ret != pdPASS) {
    ESP_LOGE(TAG, "Failed to create feed task");
    this->mark_failed();
    return;
  }

  ret = xTaskCreatePinnedToCore(detect_task_entry, "afe_detect", 4096, this, 5, &this->detect_task_handle_, 0);
  if (ret != pdPASS) {
    ESP_LOGE(TAG, "Failed to create detect task");
    this->mark_failed();
    return;
  }

  this->state_ = State::STARTING;
  ESP_LOGI(TAG, "ESP-AFE setup complete, starting detection...");
}

void EspAfeComponent::loop() {
  switch (this->state_) {
    case State::STARTING:
      this->mic_source_->start();
      this->state_ = State::RUNNING;
      ESP_LOGI(TAG, "Wake word detection active");
      break;

    case State::RUNNING: {
      int wake_word_index = 0;
      if (xQueueReceive(this->detection_queue_, &wake_word_index, 0) == pdTRUE) {
        ESP_LOGI(TAG, "Wake word detected! index=%d, model=%s",
                 wake_word_index, this->wake_word_model_.c_str());
        // Stop detection after wake word (user calls start() to resume)
        this->mic_source_->stop();
        this->state_ = State::IDLE;
        this->wake_word_detected_trigger_.trigger(this->wake_word_model_);
        ESP_LOGI(TAG, "Detection paused. Call start() to resume.");
      }
      break;
    }

    case State::STOPPING:
      this->afe_handle_->disable_wakenet(this->afe_data_);
      this->mic_source_->stop();
      this->state_ = State::IDLE;
      ESP_LOGI(TAG, "Wake word detection stopped");
      break;

    case State::IDLE:
    default:
      break;
  }
}

void EspAfeComponent::start() {
  if (this->state_ == State::RUNNING || this->state_ == State::STARTING) {
    return;
  }
  ESP_LOGI(TAG, "Starting wake word detection");
  this->afe_handle_->enable_wakenet(this->afe_data_);
  this->state_ = State::STARTING;
}

void EspAfeComponent::stop() {
  if (this->state_ != State::RUNNING) {
    return;
  }
  ESP_LOGI(TAG, "Stopping wake word detection");
  this->state_ = State::STOPPING;
}

void EspAfeComponent::dump_config() {
  ESP_LOGCONFIG(TAG, "ESP-AFE Wake Word:");
  ESP_LOGCONFIG(TAG, "  Model: %s", this->wake_word_model_.c_str());
  if (this->feed_chunk_size_ > 0) {
    ESP_LOGCONFIG(TAG, "  Feed chunk size: %d samples", this->feed_chunk_size_);
  }
}

// --- FreeRTOS task implementations ---

void EspAfeComponent::feed_task_entry(void *param) {
  auto *self = static_cast<EspAfeComponent *>(param);
  self->feed_task_();
}

void EspAfeComponent::detect_task_entry(void *param) {
  auto *self = static_cast<EspAfeComponent *>(param);
  self->detect_task_();
}

void EspAfeComponent::feed_task_() {
  const size_t chunk_bytes = this->feed_chunk_size_ * sizeof(int16_t);
  int16_t *audio_buf = (int16_t *) heap_caps_malloc(chunk_bytes, MALLOC_CAP_8BIT | MALLOC_CAP_SPIRAM);
  if (!audio_buf) {
    ESP_LOGE(TAG, "Feed task: failed to allocate audio buffer (%u bytes)", chunk_bytes);
    vTaskDelete(nullptr);
    return;
  }

  while (true) {
    if (this->state_ != State::RUNNING) {
      vTaskDelay(pdMS_TO_TICKS(10));
      continue;
    }

    // Read a full chunk from ring buffer (blocking with timeout)
    size_t bytes_read = this->ring_buffer_->read((void *) audio_buf, chunk_bytes, pdMS_TO_TICKS(100));
    if (bytes_read == chunk_bytes) {
      this->afe_handle_->feed(this->afe_data_, audio_buf);
    }
    // If we didn't get enough data, just try again next iteration
  }

  // Should never reach here
  heap_caps_free(audio_buf);
  vTaskDelete(nullptr);
}

void EspAfeComponent::detect_task_() {
  while (true) {
    if (this->state_ != State::RUNNING) {
      vTaskDelay(pdMS_TO_TICKS(10));
      continue;
    }

    afe_fetch_result_t *result = this->afe_handle_->fetch(this->afe_data_);
    if (!result || result->ret_value == ESP_FAIL) {
      continue;
    }

    if (result->wakeup_state == WAKENET_CHANNEL_VERIFIED || result->wakeup_state == WAKENET_DETECTED) {
      ESP_LOGD(TAG, "WakeNet triggered, state=%d, index=%d",
               result->wakeup_state, result->wake_word_index);
      int index = result->wake_word_index;
      xQueueSend(this->detection_queue_, &index, 0);

      // Disable WakeNet to prevent repeated triggers during voice interaction
      this->afe_handle_->disable_wakenet(this->afe_data_);
    }
  }

  vTaskDelete(nullptr);
}

}  // namespace esp_afe
}  // namespace esphome

#endif  // USE_ESP32
