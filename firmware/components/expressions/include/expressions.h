#pragma once
// Expressions: outputs that consume actions from the bus.
// Actions are events too — "face.emotion", "led.mood" — so reflexes (C++ now,
// Berry later) drive them without linking against any driver.

namespace buddy {

// The face — parametric eyes with blink, saccades, emotions and a text mode.
// One backend, the GC9A01 round colour panel, reading its pins from Kconfig.
// The emotion model is in face_model.h.
// Consumes: face.emotion (any expression NAME in the pack's table — see
//                         face_model.h; the built-ins are neutral, happy,
//                         curious, sleepy, surprised, angry, sad, suspicious)
//           face.say     (short text shown on screen)
// Asks:     access_pin(), the web UI's PIN, which covers the face while it lasts
// Follows the expression table: when it changes, so does the face.
void face_start();

// Mood indicator — the backend (single PWM LED or WS2812 ring) is chosen in
// menuconfig.
// Consumes: led.mood     (any mood NAME in the pack's table — see mood_model.h;
//                         built-ins are calm|excited|thinking|off)
//           face.emotion (ring colour, and the expression's default mood;
//                         a led.mood published afterwards still wins)
void led_start();

}  // namespace buddy
