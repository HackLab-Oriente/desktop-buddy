#pragma once
// Senses: inputs that emit events. Each sense owns its polling task and
// publishes to the bus — no sense ever calls another driver, and none of them
// subscribes to anything.
//
// Both start functions return false instead of aborting: a sense is optional
// hardware and a loose wire must not cost the creature its face.

// The IDF's own type behind i2c_master_bus_handle_t, named here so that this
// header does not drag the driver's into everyone who includes it.
struct i2c_master_bus_t;

namespace buddy {

// Capacitive petting pad.
// Emits: touch.down · touch.poke (release < 400 ms) · touch.pet (>= 400 ms)
//        touch.hold (still down at 10 s; the release still emits touch.pet)
//        payload: pad_name
bool touch_start(int gpio_touch_pad, const char* pad_name = "pad0");

// PN532 NFC reader over I2C, address 0x24. ISO14443A UIDs and NDEF text.
// The bus belongs to the caller and other sensors may share it.
// Emits: nfc.tag  · lowercase hex uid, e.g. "04a1b2c9"
//        nfc.text · decoded text, only when the tag carries readable content
//        nfc.gone · empty
//
// The firmware never interprets what a tag says (#24): these are three facts,
// and a pack reflex decides what they mean. There is no UID registry here.
// nfc.tag always precedes nfc.text for the same presentation.
//
// On true the driver keeps the handle, so the bus must never be deleted. On
// false it has let go of it.
bool nfc_start(i2c_master_bus_t* i2c);

}  // namespace buddy
