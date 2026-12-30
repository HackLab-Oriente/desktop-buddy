#include "home.h"

#include <memory>
#include <mutex>

#include "config.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "home_wire.h"
#include "lwip/sockets.h"

static const char* TAG = "home";

namespace buddy {
namespace {

using State = HomeAnswer::State;

constexpr int kConnectMs = 3000;
constexpr int kAnswerMs = 8000;
// "Turn everything off" names each thing it touched, at about 100 bytes each.
constexpr size_t kMaxAnswerBytes = 32 * 1024;
constexpr int kTryMs = 10000;

using Buffer = std::unique_ptr<char, void (*)(void*)>;

std::mutex s_one;   // held for a whole request

// esp_http_client counts its timeout again with every byte that arrives, so a server that
// sends them slowly would hold the brain for hours. This one ends the connection.
class Deadline {
 public:
  bool start(int fd) {
    if (!s_timer) {
      esp_timer_create_args_t args = {};
      args.callback = fire;
      args.name = "home";
      if (esp_timer_create(&args, &s_timer) != ESP_OK) return false;
    }
    std::lock_guard<std::mutex> lock(s_mu);
    s_fd = fd;
    s_until = esp_timer_get_time() + kAnswerMs * 1000LL;
    return esp_timer_start_once(s_timer, kAnswerMs * 1000LL) == ESP_OK;
  }
  // Before the socket is closed: its number could be somebody else's by then.
  bool over() {
    if (s_timer) esp_timer_stop(s_timer);
    std::lock_guard<std::mutex> lock(s_mu);
    const bool late = s_until && s_fd < 0;
    s_fd = -1;
    s_until = 0;
    return late;
  }

 private:
  static void fire(void*) {
    std::lock_guard<std::mutex> lock(s_mu);
    // One that was already on its way when the request before this one ended.
    if (s_fd < 0 || esp_timer_get_time() < s_until) return;
    shutdown(s_fd, SHUT_RDWR);
    s_fd = -1;
  }
  static inline esp_timer_handle_t s_timer = nullptr;
  static inline std::mutex s_mu;
  static inline int s_fd = -1;
  static inline int64_t s_until = 0;
};

// Whether it came whole, into `buf` and ended with a NUL. Otherwise, why in `state`.
bool receive(esp_http_client_handle_t client, const std::string& body, char* buf, State* state) {
  *state = State::kSilent;
  if (esp_http_client_write(client, body.data(), body.size()) != static_cast<int>(body.size()) ||
      esp_http_client_fetch_headers(client) < 0)
    return false;
  const int status = esp_http_client_get_status_code(client);
  if (status != 200) {
    ESP_LOGW(TAG, "HTTP %d", status);
    if (status == 401 || status == 403) *state = State::kNoEntry;
    else if (status > 0) *state = State::kStrange;
    return false;
  }
  size_t size = 0;
  int n;
  while ((n = esp_http_client_read(client, buf + size, kMaxAnswerBytes - size)) > 0) {
    size += n;
    if (size == kMaxAnswerBytes) return false;
  }
  if (n < 0 || !esp_http_client_is_complete_data_received(client)) return false;
  buf[size] = '\0';
  return true;
}

bool post(esp_http_client_handle_t client, const std::string& body, char* buf, State* state) {
  *state = State::kSilent;
  if (esp_http_client_open(client, body.size()) != ESP_OK) return false;
  esp_http_client_set_timeout_ms(client, kAnswerMs);
  Deadline deadline;
  if (!deadline.start(esp_http_client_get_socket(client))) {
    deadline.over();
    *state = State::kUnsent;
    return false;
  }
  const bool whole = receive(client, body, buf, state);
  if (!deadline.over()) return whole;
  *state = State::kSilent;
  return false;
}

struct Try {
  std::string sentence;
  HomeAnswer answer;
  SemaphoreHandle_t done = xSemaphoreCreateBinary();
  ~Try() { if (done) vSemaphoreDelete(done); }
};

void try_task(void* arg) {
  {
    const std::unique_ptr<std::shared_ptr<Try>> mine(static_cast<std::shared_ptr<Try>*>(arg));
    (*mine)->answer = home_ask((*mine)->sentence);
    xSemaphoreGive((*mine)->done);
  }
  vTaskDelete(nullptr);
}

}  // namespace

bool home_connected() {
  const Config config = config_get();
  return !config.home_address.empty() && !config.home_key.empty();
}

// The sentences are ones that its own assistant understands. In Spanish it wants them
// almost to the letter: "arranca la barredora" is nothing to it.
void home_prompt(std::string* out) {
  const Config config = config_get();
  const bool english = config.home_language == "en";
  *out +=
      "\n- home: Home Assistant, which runs your owner's house: lights, robot vacuums and"
      " whatever else they have there. \"value\" is one order or one question, a short plain"
      " sentence in ";
  *out += english ? "English" : "Spanish";
  *out += ", whatever language you are spoken to in. Name each room and thing exactly as it is"
          " called there, and any other number in digits. It only understands sentences like these, so put"
          " what they asked for in one of them: ";
  *out += english
      ? "\"turn off the kitchen lights\", \"turn on the desk lamp\", \"turn off all the lights\","
        " \"set the desk lamp brightness to 30%\", \"which lights are on\", \"start the vacuum\","
        " \"return the vacuum to its base\"."
      : "\"apaga las luces de la sala\", \"enciende la lámpara del escritorio\", \"apaga todas las"
        " luces\", \"pon la lámpara del escritorio al 30%\", \"qué luces están encendidas\","
        " \"inicia la barredora\", \"regresa la barredora a la base\", \"limpia la cocina\".";
  *out +=
      " You do not know how anything in the house is: never say it, ask with a \"home\", and"
      " its answer is said instead of your \"utterance\". It has no orders for cameras, nor"
      " to stop or pause a vacuum: say that you cannot, and never that you did. Never use it"
      " for locks, doors, garages or alarms: say that your owner does those.";
  if (config.home_names.empty()) return;
  *out += " Your owner wrote this about what there is and what it is called: \"";
  *out += config.home_names;
  *out += "\" If it is not clear which one they mean, ask them and do nothing yet.";
}

HomeAnswer home_ask(const std::string& sentence) {
  const Config config = config_get();
  if (config.home_address.empty() || config.home_key.empty()) return {State::kUnset};
  const std::unique_lock<std::mutex> one(s_one, std::try_to_lock);
  if (!one) return {State::kUnsent};
  const std::string body = home_request(sentence, config.home_language);
  // Before it is sent: an order that was done and cannot be read would look like a failure.
  const Buffer buf(static_cast<char*>(heap_caps_malloc_prefer(kMaxAnswerBytes + 1, 2, MALLOC_CAP_SPIRAM,
                                                              MALLOC_CAP_8BIT)), heap_caps_free);
  if (!buf || body.empty()) return {State::kUnsent};

  const std::string url = config.home_address + "/api/conversation/process";
  const std::string key = "Bearer " + config.home_key;
  esp_http_client_config_t http = {};
  http.url = url.c_str();
  http.method = HTTP_METHOD_POST;
  http.timeout_ms = kConnectMs;
  // Whoever answers there does not get to send the key somewhere else.
  http.disable_auto_redirect = true;
  http.buffer_size_tx = 1024;   // the key alone can be 256
  esp_http_client_handle_t client = esp_http_client_init(&http);
  if (!client) return {State::kUnsent};
  esp_http_client_set_header(client, "Content-Type", "application/json");
  esp_http_client_set_header(client, "Authorization", key.c_str());

  HomeAnswer answer;
  const int64_t start = esp_timer_get_time();
  if (post(client, body, buf.get(), &answer.state)) answer = home_answer(buf.get());
  esp_http_client_cleanup(client);
  ESP_LOGI(TAG, "answer %d in %d ms", static_cast<int>(answer.state),
           static_cast<int>((esp_timer_get_time() - start) / 1000));
  return answer;
}

HomeAnswer home_try(const std::string& sentence) {
  const auto shared = std::make_shared<Try>();
  shared->sentence = sentence;
  auto* theirs = new std::shared_ptr<Try>(shared);
  // Not a stack in PSRAM: a task that ends by itself with one needs internal RAM for it, and
  // restarts the board when there is none.
  if (!shared->done || xTaskCreate(try_task, "home_try", 6144, theirs, 4, nullptr) != pdPASS) {
    ESP_LOGW(TAG, "no memory to try it");
    delete theirs;
    return {State::kUnsent};
  }
  if (xSemaphoreTake(shared->done, pdMS_TO_TICKS(kTryMs)) != pdTRUE) return {State::kSilent};
  return shared->answer;
}

}  // namespace buddy
