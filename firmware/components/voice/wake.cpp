#include "wake.h"

#include <algorithm>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_partition.h"
#include "esp_timer.h"
#include "esp_wn_iface.h"
#include "esp_wn_models.h"
#include "model_path.h"

namespace buddy {
namespace {

constexpr char TAG[] = "wake";
constexpr char kPartition[] = "model";

// The INMP441 is quiet, and nobody calls a buddy from as near as they talk to it.
constexpr int kGain = 4;

const esp_wn_iface_t* s_engine = nullptr;
model_iface_data_t* s_model = nullptr;
int16_t* s_piece = nullptr;
size_t s_samples = 0;

// esp-sr trusts the partition, and app-flash leaves it as it was: on a board
// that never got the model it would read a garbage count and garbage offsets.
bool partition_has_models() {
  const esp_partition_t* part = esp_partition_find_first(
      ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY, kPartition);
  int32_t header[2] = {};
  if (!part || esp_partition_read(part, 0, header, sizeof header) != ESP_OK)
    return false;
  const char* name = reinterpret_cast<const char*>(&header[1]);
  return header[0] > 0 && header[0] <= 8 && name[0] == 'w' && name[1] == 'n';
}

bool load(size_t samples) {
  const int64_t t0 = esp_timer_get_time();
  const size_t before = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
  srmodel_list_t* models = esp_srmodel_init(kPartition);
  char* name = models ? esp_srmodel_filter(models, "wn", nullptr) : nullptr;
  s_engine = name ? esp_wn_handle_from_name(name) : nullptr;
  s_model = s_engine ? s_engine->create(name, DET_MODE_90) : nullptr;
  if (!s_model) {
    ESP_LOGE(TAG, "cannot load the wake word");
    return false;
  }
  if (static_cast<size_t>(s_engine->get_samp_chunksize(s_model)) != samples) {
    ESP_LOGE(TAG, "the model wants %d samples at a time", s_engine->get_samp_chunksize(s_model));
    return false;
  }
  s_samples = samples;
  s_piece = static_cast<int16_t*>(
      heap_caps_aligned_alloc(16, samples * sizeof(int16_t), MALLOC_CAP_SPIRAM));
  if (!s_piece) return false;
  ESP_LOGI(TAG, "listening for \"%s\": %d ms to load, %d bytes of internal RAM",
           s_engine->get_word_name(s_model, 1),
           static_cast<int>((esp_timer_get_time() - t0) / 1000),
           static_cast<int>(before) -
               static_cast<int>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)));
  return true;
}

}  // namespace

bool wake_start(size_t samples) {
  if (!partition_has_models()) {
    ESP_LOGE(TAG, "no model in flash: run idf.py flash, not app-flash");
    return false;
  }
#if CONFIG_SPIRAM_USE_MALLOC
  // A model is hundreds of small blocks, which would go to internal RAM. See
  // SpareInternalRam in pack.cpp.
  heap_caps_malloc_extmem_enable(0);
  const bool loaded = load(samples);
  heap_caps_malloc_extmem_enable(CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL);
  return loaded;
#else
  return load(samples);
#endif
}

bool wake_heard(const int16_t* pcm) {
  for (size_t i = 0; i < s_samples; i++)
    s_piece[i] = static_cast<int16_t>(std::clamp(pcm[i] * kGain, -32768, 32767));
  return s_engine->detect(s_model, s_piece) == WAKENET_DETECTED;
}

void wake_reset() { s_engine->clean(s_model); }

}  // namespace buddy
