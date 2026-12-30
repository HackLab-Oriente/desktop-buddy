#pragma once
// Expressions: outputs that consume actions from the bus.
// Actions are events too — "face.emotion", "led.mood" — so reflexes (C++ now,
// Berry later) drive them without linking against any driver.

#include <string>

namespace buddy {

// The face — parametric eyes with blink, saccades, emotions and a text mode.
// One backend, the GC9A01 round colour panel, reading its pins from Kconfig.
// The emotion model is in face_model.h.
// Consumes: face.emotion (any expression NAME in the pack's table — see
//                         face_model.h; the built-ins are neutral, happy,
//                         curious, sleepy, surprised, angry, sad, suspicious)
//           face.say     (short text shown on screen: under the face, which talks if
//                         there is a voice, or on all of it over the clock or the QR)
//           speech.say   (which of those words have a voice: with voice.answers in
//                         "voice" they are only shown if it fails)
//           face.look    (where the eyes go for a moment)
//           face.clock   (the time instead of the eyes: "on", "off", or "idle"
//                         for one that goes for good as soon as somebody talks)
//           config.setup · config.closed  (the portal's QR, instead of the eyes)
//           touch.down · nfc.tag · brain.owner · voice.listening  (somebody is here:
//                         the idle clock goes, and touch.down takes either away, or
//                         only the notice if there is one over it)
//           brain.owner  (they did talk: takes the notice that they talked over)
//           voice.thinking · voice.idle · brain.thinking · brain.reply · brain.idle ·
//           brain.error  (the ring around the eyes, and the bars and the dots on
//                         the clock)
// Asks:     access_pin(), the web UI's PIN, which covers the face while it lasts
//           timers_list(), for the rings of the countdowns, on the rim
//           wifi_portal_password(), for the QR
// Follows the expression table: when it changes, so does the face.
void face_start();

// What must not go by unseen: on the screen until somebody touches the buddy or talks to
// it, for a minute at most. With several the last one is first, and each touch takes one.
// By call, because a full bus drops events. From any task; it does not wait for a frame.
void face_notice(const std::string& text);

// The same for as long as it takes. Then `seen` gets its `id`, on the bus task: only when
// it was really on the screen. `id` is never 0.
void face_notice_until_seen(const std::string& text, uint32_t id, void (*seen)(uint32_t id));
void face_notice_drop(uint32_t id);   // it is not needed any more; from any task

// How loud it is while the buddy listens, in dBFS, for the ring around
// the eyes or the bars on the clock. By call: thirty a second would fill the bus. From
// one task; it returns at once.
void face_hearing(float dbfs);

// The voice that reads the words on the screen, for the mouth and to turn them with it.
// `on` from before its sound comes until the last of it. By call, from any task; both
// return at once.
void face_voice(bool on);
void face_voice_level(float dbfs);   // every few ms, while it sounds
// The voice of this sentence failed, maybe half way. If its words were hidden, now they show.
void face_unsaid(const std::string& text);

// Mood indicator — the backend (single PWM LED or WS2812 ring) is chosen in
// menuconfig.
// Consumes: led.mood     (any mood NAME in the pack's table — see mood_model.h;
//                         built-ins are calm|excited|thinking|off)
//           face.emotion (ring colour, and the expression's default mood;
//                         a led.mood published afterwards still wins)
void led_start();

}  // namespace buddy
