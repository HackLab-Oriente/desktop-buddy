#include "lines.h"

#include <cstdlib>
#include <cstring>
#include <memory>
#include <utility>

#include "markov.h"

#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#endif

namespace buddy {
namespace {

// Banks are read once per sentence, and internal RAM is what WiFi, TLS and
// audio fight over. malloc() only moves blocks of 2 KB or more out of it.
template <class T>
struct ColdAllocator {
  using value_type = T;
  ColdAllocator() = default;
  template <class U>
  ColdAllocator(const ColdAllocator<U>&) {}
  T* allocate(size_t n) {
    void* p = nullptr;
#ifdef ESP_PLATFORM
    p = heap_caps_malloc(n * sizeof(T), MALLOC_CAP_SPIRAM);
#endif
    if (!p) p = std::malloc(n * sizeof(T));
    if (!p) std::abort();   // what operator new does without exceptions
    return static_cast<T*>(p);
  }
  void deallocate(T* p, size_t) { std::free(p); }
  template <class U>
  bool operator==(const ColdAllocator<U>&) const { return true; }
  template <class U>
  bool operator!=(const ColdAllocator<U>&) const { return false; }
};
template <class T>
using ColdVector = std::vector<T, ColdAllocator<T>>;

// All chains together. 920 sentences need about 190 KB, and the PSRAM is 8 MB.
constexpr size_t kMaxChainBytes = 1024 * 1024;
constexpr int kGenerateTries = 4;

struct ChainFree {
  void operator()(markov_chain_t* c) const { markov_free(c); }
};
using ChainPtr = std::shared_ptr<markov_chain_t>;

struct Bank {
  std::string expression;
  ColdVector<char> text;
  ColdVector<uint32_t> starts;   // one more than there are sentences
  MarkovOpts opts;
  ChainPtr chain;                // shared by the expressions of a pool
  uint32_t said[kMaxNoRepeat] = {};   // hashes, a ring
  size_t said_total = 0;

  size_t count() const { return starts.size() - 1; }
  const char* line(size_t i) const { return text.data() + starts[i]; }
  size_t length(size_t i) const { return starts[i + 1] - starts[i] - 1; }
};

std::vector<Bank> s_banks;
uint32_t s_rng = 1;

uint32_t next_random() {
  s_rng ^= s_rng << 13;
  s_rng ^= s_rng >> 17;
  s_rng ^= s_rng << 5;
  return s_rng;
}

uint32_t hash_of(const char* s, size_t n) {
  uint32_t h = 2166136261u;
  for (size_t i = 0; i < n; i++) h = (h ^ static_cast<uint8_t>(s[i])) * 16777619u;
  return h;
}

bool said_lately(const Bank& b, uint32_t hash, size_t last) {
  if (last > b.said_total) last = b.said_total;
  for (size_t i = 1; i <= last; i++)
    if (b.said[(b.said_total - i) % kMaxNoRepeat] == hash) return true;
  return false;
}

void remember(Bank& b, uint32_t hash) {
  b.said[b.said_total++ % kMaxNoRepeat] = hash;
}

bool generate(Bank& b, std::string& out) {
  if (!b.chain) return false;
  // Room for well over kMaxLineBytes, and the chain is built with a word limit
  // above every max_words: a sentence cut short is always over a limit here,
  // so it is thrown away and never said with its end missing.
  char buf[4 * kMaxLineBytes];
  for (int i = 0; i < kGenerateTries; i++) {
    const size_t n = markov_generate(b.chain.get(), buf, sizeof buf);
    if (n == 0 || n > kMaxLineBytes) continue;
    int words = 1;
    for (size_t k = 0; k < n; k++) words += buf[k] == ' ';
    if (words > b.opts.max_words) continue;
    const uint32_t hash = hash_of(buf, n);
    if (said_lately(b, hash, b.opts.no_repeat_last)) continue;
    remember(b, hash);
    out.assign(buf, n);
    return true;
  }
  return false;
}

void pick_written(Bank& b, std::string& out) {
  const size_t count = b.count();
  // Never so many that nothing is left to say.
  size_t last = b.opts.no_repeat_last;
  if (last > count - 1) last = count - 1;
  const size_t start = next_random() % count;
  size_t pick = start;
  // A bank with the same sentence twice can have all of them said lately: look
  // less far back, so that at least the last one does not come out again.
  for (bool found = false; !found && last > 0; last /= 2) {
    for (size_t i = 0; i < count && !found; i++) {
      const size_t at = (start + i) % count;
      if (said_lately(b, hash_of(b.line(at), b.length(at)), last)) continue;
      pick = at;
      found = true;
    }
  }
  remember(b, hash_of(b.line(pick), b.length(pick)));
  out.assign(b.line(pick), b.length(pick));
}

Bank* find(std::vector<Bank>& banks, const std::string& expression) {
  for (Bank& b : banks)
    if (b.expression == expression) return &b;
  return nullptr;
}

int clamp(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

}  // namespace

size_t normalize_bank(std::string& text) {
  static const char kBlank[] = " \t\r";
  std::string out;
  out.reserve(text.size() + 1);
  size_t dropped = 0;
  size_t at = text.compare(0, 3, "\xEF\xBB\xBF") == 0 ? 3 : 0;   // a BOM
  while (at < text.size()) {
    size_t end = text.find('\n', at);
    if (end == std::string::npos) end = text.size();
    size_t a = at, b = end;
    while (a < b && std::strchr(kBlank, text[a])) a++;
    while (b > a && std::strchr(kBlank, text[b - 1])) b--;
    if (b - a > kMaxLineBytes) dropped++;
    else if (b > a) out.append(text, a, b - a).push_back('\n');
    at = end + 1;
  }
  text = std::move(out);
  return dropped;
}

bool set_lines(std::vector<LineBank> in, const LinePools& pools,
               const std::map<std::string, MarkovOpts>& opts, uint32_t seed) {
  std::vector<Bank> banks;
  for (LineBank& src : in) {
    normalize_bank(src.text);
    if (src.text.empty() || find(banks, src.expression)) continue;
    Bank b;
    b.expression = std::move(src.expression);
    b.text.assign(src.text.begin(), src.text.end());
    size_t count = 0;
    for (const char c : b.text) count += c == '\n';
    b.starts.reserve(count + 1);
    b.starts.push_back(0);
    for (size_t i = 0; i < b.text.size(); i++)
      if (b.text[i] == '\n') b.starts.push_back(static_cast<uint32_t>(i + 1));
    const auto o = opts.find(b.expression);
    if (o != opts.end()) b.opts = o->second;
    b.opts.order = clamp(b.opts.order, 1, MARKOV_MAX_ORDER);
    b.opts.max_words = clamp(b.opts.max_words, 1, kMaxWords);
    b.opts.no_repeat_last = clamp(b.opts.no_repeat_last, 0, kMaxNoRepeat);
    banks.push_back(std::move(b));
  }
  if (banks.empty()) return false;

  s_rng = seed ? seed : 1;
  size_t chain_bytes = 0;
  std::map<std::pair<std::string, int>, ChainPtr> shared;
  for (Bank& b : banks) {
    if (!b.opts.use_markov || !(b.opts.mix > 0)) continue;
    const auto pool = b.opts.pool.empty() ? pools.end() : pools.find(b.opts.pool);
    std::vector<markov_corpus_t> corpus;
    if (pool != pools.end()) {
      const auto known = shared.find({pool->first, b.opts.order});
      if (known != shared.end()) { b.chain = known->second; continue; }
      for (const std::string& name : pool->second)
        if (const Bank* m = find(banks, name))
          corpus.push_back({m->text.data(), m->text.size()});
    }
    // An unknown pool, or one with no banks in it: its own sentences, and so a
    // chain that nobody else may share.
    const bool pooled = !corpus.empty();
    if (!pooled) corpus.push_back({b.text.data(), b.text.size()});
    if (chain_bytes >= kMaxChainBytes) break;
    markov_cfg_t cfg = {};
    cfg.order = static_cast<uint8_t>(b.opts.order);
    cfg.max_words = kMaxWords + 1;
    cfg.seed = next_random();
    cfg.max_bytes = static_cast<uint32_t>(kMaxChainBytes - chain_bytes);
    b.chain = ChainPtr(markov_build(corpus.data(), corpus.size(), &cfg), ChainFree());
    chain_bytes += markov_bytes(b.chain.get());
    if (pooled) shared[{pool->first, b.opts.order}] = b.chain;
  }
  s_banks = std::move(banks);
  return true;
}

void clear_lines() { s_banks.clear(); }

bool lines_has(const char* expression) {
  return expression && find(s_banks, expression);
}

bool lines_say(const char* expression, std::string& out) {
  out.clear();
  Bank* b = expression ? find(s_banks, expression) : nullptr;
  if (!b) b = find(s_banks, "neutral");
  if (!b && !s_banks.empty()) b = &s_banks.front();
  if (!b) return false;
  const bool roll = next_random() % 1000 < static_cast<uint32_t>(
      b->opts.mix >= 1 ? 1000 : b->opts.mix > 0 ? b->opts.mix * 1000 : 0);
  if (!(roll && generate(*b, out))) pick_written(*b, out);
  return true;
}

LineStats lines_stats() {
  LineStats s;
  s.banks = s_banks.size();
  std::vector<const markov_chain_t*> seen;
  for (const Bank& b : s_banks) {
    s.lines += b.count();
    s.bytes += b.text.size() + b.starts.size() * sizeof(uint32_t);
    if (!b.chain) continue;
    bool counted = false;
    for (const markov_chain_t* c : seen) counted |= c == b.chain.get();
    if (counted) continue;
    seen.push_back(b.chain.get());
    s.chains++;
    s.bytes += markov_bytes(b.chain.get());
  }
  return s;
}

}  // namespace buddy
