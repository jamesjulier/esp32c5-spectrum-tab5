// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 James Julier
//
// See launcher.h. Plain ESP-IDF: the partition table says where the factory app is, and selecting it
// erases otadata, so the bootloader starts it on the next boot.
#include "launcher.h"

#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_partition.h"
#include "esp_system.h"
#include "esp_task_wdt.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

namespace launcher {
namespace {

const char* TAG = "launcher";

const esp_partition_t* Factory() {
  const esp_partition_t* factory =
      esp_partition_find_first(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_FACTORY, nullptr);
  const esp_partition_t* running = esp_ota_get_running_partition();
  if (!factory || !running || factory->address == running->address) return nullptr;
  esp_app_desc_t desc;
  if (esp_ota_get_partition_description(factory, &desc) != ESP_OK) return nullptr;   // nothing there
  return factory;
}

}  // namespace

bool Available() { return Factory() != nullptr; }

void Return() {
  const esp_partition_t* factory = Factory();
  if (!factory) return;
  if (esp_ota_set_boot_partition(factory) != ESP_OK) {
    ESP_LOGE(TAG, "could not select the launcher");
    return;
  }
  ESP_LOGI(TAG, "back to the launcher");
  esp_task_wdt_add(nullptr);   // a shutdown handler that hangs still ends in a reset
  vTaskDelay(pdMS_TO_TICKS(100));
  esp_restart();
}

}  // namespace launcher
