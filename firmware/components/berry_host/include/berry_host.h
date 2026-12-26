#pragma once
// Berry VM host: loads the active pack's reflexes/main.be, bridges bus events into script
// handlers, and swaps in an uploaded script when asked.
//
// Consumes: *              every event, so a pack can react to anything the
//                          firmware publishes without a firmware change
//           system.reload  only a wake-up for reflexes_replace(); deliberately
//                          not forwarded to scripts
// Emits:    system.reload  see above
//           whatever a reflex publishes, except the system.*, config.*, boot.*
//           and pack.* prefixes, which are firmware's and the web UI's
//
// Threading: the VM is fed events and reloaded only from the bus dispatch
// task, so it never needs locks. The FIRST load runs on the main task, from
// berry_host_start(), before the "*" subscription exists — which is the only
// reason that is safe.
//
// A reflex is code, and it arrives over HTTP or inside a shared pack. The
// sandbox is port/berry_conf.h, not this file: the prelude is ergonomics.

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>

#ifndef BUDDY_FLASH   // the host test points it at a temporary directory
#define BUDDY_FLASH "/flash"
#endif

namespace buddy {

// How the last boot ended, as far as the reflexes can tell. The same answer every
// time it is asked. With kReflexesFailed, berry_host_start() leaves main.be out;
// kNewPackFailed is for whoever calls it, who has to give it another main.be.
enum class LastBoot : uint8_t {
  kFine,
  kReflexesFailed,   // main.be crashed or hung the board
  kNewPackFailed,    // the same, right after reflexes_switch()
};
LastBoot reflexes_last_boot();

// Returns false when Berry isn't compiled in (submodule missing) — main.cpp
// falls back to C reflexes so PoCs still run.
//
// `main_script` is where the reflexes are. `save_to`, if given, is asked on the
// bus task where an accepted upload goes, which may be another place from then
// on: the pack that comes with the firmware is not written to. It returns false
// if there is nowhere to put it.
bool berry_host_start(const std::string& main_script,
                      bool (*save_to)(std::string* main_script) = nullptr);

constexpr size_t kMaxScriptBytes = 32 * 1024;

// Where an upload waits. Outside reflexes/ because it is not part of the pack.
constexpr char kStagedScript[] = BUDDY_FLASH "/main.be.new";

enum class ReloadStatus : uint8_t {
  kLoaded,    // running, and saved as main.be
  kRefused,   // it has an error; nothing changed
  kNotSaved,  // the filesystem failed; nothing changed
  kBusy,      // the bus task did not get to it in time; nothing changed
  kStuck,     // main.be is blocking the bus; the board restarts without it
  kOtherPack, // `still` said no; nothing changed
  kNoBerry,   // this firmware was built without Berry
};
struct ReloadResult {
  ReloadStatus status;
  std::string error;   // Berry's message, only with kRefused
};

// Tries kStagedScript on the bus task and moves it to main.be only if it
// loads. Takes over the staged file: the caller never deletes it.
//
// A call and not an event: it is an order with one caller waiting for one
// answer, and the bus drops events when a script floods it, which is when
// replacing the script matters most.
//
// `still`, if given, is asked on the bus task right before: whether what is there is
// still what the caller meant to replace.
//
// Blocks for up to about 20 s. One caller at a time, never the bus task.
ReloadResult reflexes_replace(const std::function<bool()>& still = nullptr);

// The reflexes of another pack. Runs `main_script` beside the ones there are and,
// if it loads, asks `accept`: only when that says true do the old ones go. A pack
// may have none, and then nothing reacts. False: nothing changed, and `error` is
// Berry's message, or empty if it was `accept` that refused.
//
// On the bus task, and never while a script is running.
bool reflexes_switch(const std::string& main_script, const std::function<bool()>& accept,
                     std::string* error);

// What buddy.pack_load(id) does. It is called on the bus task once every script
// handler of that event has finished, because it frees the VM they were running
// on. Firmware that subscribed later than this hears that event afterwards.
void reflexes_on_pack_load(void (*use)(const std::string& id));

}  // namespace buddy
