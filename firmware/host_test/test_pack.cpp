// Pack JSON -> expression/mood tables, under ASan and UBSan.
//
// A pack is untrusted input: they get shared, mailed, and (once #21 lands)
// installed from a card someone leaves on your desk. The bar is that a hostile
// or merely broken pack yields a dull face, never a crash and never a renderer
// handed nonsense. So the interesting cases here are not the happy path --
// they are wrong types, absurd numbers, and truncated files.
#include "pack_parse.h"

#include <cassert>
#include <cstdio>
#include <string>
#include <vector>

using namespace buddy;
using namespace buddy::packparse;

static int checks = 0;
#define CHECK(c) do { checks++; if (!(c)) { \
  std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #c); return 1; } } while (0)

static int test_expressions() {
  std::vector<Emotion> v;

  // Happy path: every field honoured.
  CHECK(parse_expressions(
      R"({"neutral":{"eye":{"width":26,"height":30,"openness":100,"lift":2,"brow":-1},
          "blink_ms":3800,"color":"#00beff","mood":"calm"}})", v));
  CHECK(v.size() == 1);
  CHECK(v[0].name == "neutral");
  CHECK(v[0].eye.width == 26 && v[0].eye.height == 30);
  CHECK(v[0].eye.lift == 2 && v[0].eye.brow == -1);
  CHECK(v[0].blink_period_ms == 3800);
  CHECK(v[0].r == 0x00 && v[0].g == 0xbe && v[0].b == 0xff);
  CHECK(v[0].mood == "calm");

  // Colour without '#', and upper case.
  CHECK(parse_expressions(R"({"a":{"color":"FF8800"}})", v));
  CHECK(v[0].r == 0xff && v[0].g == 0x88 && v[0].b == 0x00);

  // Absent fields fall back to the struct defaults, they do not zero out.
  CHECK(parse_expressions(R"({"bare":{}})", v));
  CHECK(v[0].eye.width == 26 && v[0].blink_period_ms == 3800);
  CHECK(v[0].g == 190 && v[0].b == 255);

  // Wrong types are ignored, not coerced: a string where a number belongs must
  // not become 0 and hand the renderer a zero-width eye.
  CHECK(parse_expressions(R"({"a":{"eye":{"width":"wide"},"blink_ms":[1,2]}})", v));
  CHECK(v[0].eye.width == 26);
  CHECK(v[0].blink_period_ms == 3800);

  // eye as a non-object is skipped rather than walked.
  CHECK(parse_expressions(R"({"a":{"eye":42}})", v));
  CHECK(v[0].eye.width == 26);

  // Absurd numbers clamp to what the renderer survives.
  CHECK(parse_expressions(
      R"({"a":{"eye":{"width":99999,"openness":-40,"brow":7,"lift":-3},"blink_ms":1}})", v));
  CHECK(v[0].eye.width == 120);
  CHECK(v[0].eye.openness == 1);   // 1, not 0 -- see the blank-panel case below
  CHECK(v[0].eye.brow == 1);
  CHECK(v[0].eye.lift == 0);
  CHECK(v[0].blink_period_ms == 200);

  // A bad colour leaves the default rather than taking the entry down.
  CHECK(parse_expressions(R"({"a":{"color":"#gggggg"}})", v));
  CHECK(v[0].g == 190);
  CHECK(parse_expressions(R"({"a":{"color":"#fff"}})", v));
  CHECK(v[0].g == 190);
  CHECK(parse_expressions(R"({"a":{"color":""}})", v));
  CHECK(v[0].g == 190);

  // Accented names survive byte-for-byte -- packs are authored in Spanish and
  // the filename of the phrase bank is derived from this string.
  CHECK(parse_expressions("{\"hura\xc3\xb1o\":{}}", v));
  CHECK(v[0].name == "hura\xc3\xb1o");

  // Non-object entries are skipped, and the rest of the pack still loads.
  CHECK(parse_expressions(R"({"a":1,"b":{},"c":"x"})", v));
  CHECK(v.size() == 1 && v[0].name == "b");

  // Rejections.
  CHECK(!parse_expressions("", v));
  CHECK(!parse_expressions("{", v));
  CHECK(!parse_expressions("[]", v));
  CHECK(!parse_expressions("null", v));
  CHECK(!parse_expressions("{}", v));           // parses, but yields nothing
  CHECK(!parse_expressions(R"({"":{}})", v));   // empty name is not a name

  // The entry cap holds.
  std::string big = "{";
  for (int i = 0; i < 200; i++) {
    if (i) big += ",";
    big += "\"e" + std::to_string(i) + "\":{}";
  }
  big += "}";
  CHECK(parse_expressions(big.c_str(), v));
  CHECK(v.size() == kMaxEntries);

  // openness 0 is the field that blanks the whole panel: the renderer divides
  // by height * openness to place the squint, so zero became an infinite
  // offset that pushed every pixel of BOTH eyes out of range. Every field was
  // individually inside its range, which is why per-field clamps missed it.
  CHECK(parse_expressions(R"({"neutral":{"eye":{"openness":0,"lift":14}}})", v));
  CHECK(v[0].eye.openness >= 1);
  CHECK(parse_expressions(R"({"neutral":{"eye":{"openness":1e999}}})", v));
  CHECK(v[0].eye.openness == 100);
  CHECK(parse_expressions(R"({"a":{"blink_ms":1e999}})", v));
  CHECK(v[0].blink_period_ms == 60000);
  CHECK(parse_expressions(R"({"a":{"blink_ms":-1e999}})", v));
  CHECK(v[0].blink_period_ms == 200);

  // A name becomes lines/<name>.txt, so it is screened, not just non-empty.
  CHECK(!parse_expressions(R"({"a/b":{}})", v));
  CHECK(!parse_expressions(R"({"../../flash/reflexes/main":{}})", v));
  CHECK(!parse_expressions(R"({"..":{}})", v));
  // Accented and ñ names are the point of the format and must survive.
  CHECK(parse_expressions(R"({"neutral":{},"huraño":{"mood":"fuego"}})", v));
  CHECK(v.size() == 2 && v[1].name == "huraño");
  // Every name goes to the API, and one it refuses would cost every answer.
  std::vector<std::string> problems;
  CHECK(parse_expressions("{\"neutral\":{},\"hura\xF1o\":{},\"neutral\":{}}", v, &problems));
  CHECK(v.size() == 1 && problems.size() == 2);
  CHECK(parse_expressions(R"({"a":{"blink_ms":900},"a":{"blink_ms":800}})", v));
  CHECK(v.size() == 1 && v[0].blink_period_ms == 900);

  // register is postponed (#16): a pack may still declare it, and the loader
  // ignores it the way it ignores any key it does not know.
  CHECK(parse_expressions(R"({"neutral":{"register":"seco","blink_ms":900}})", v));
  CHECK(v.size() == 1 && v[0].blink_period_ms == 900);

  // set_emotions() validates the table and installs it.
  {
    std::vector<Emotion> good;
    CHECK(parse_expressions(R"({"neutral":{"blink_ms":1234}})", good));
    CHECK(set_emotions(good));
    CHECK(emotions()->size() == 1);

    // "neutral" is canonised to slot 0 whatever order the pack lists it in: the
    // render task starts at slot 0 and holds there until the first face.emotion
    // event, so the startup frame must be neutral, not whatever came first.
    std::vector<Emotion> ordered;
    CHECK(parse_expressions(
        R"({"happy":{"blink_ms":900},"neutral":{"blink_ms":1234}})", ordered));
    CHECK(ordered.size() == 2 && ordered[0].name == "happy");  // parse order
    CHECK(set_emotions(ordered));
    CHECK((*emotions())[0].name == "neutral");                    // install order

    // No "neutral" is refused, and the good table stands.
    std::vector<Emotion> no_neutral;
    CHECK(parse_expressions(R"({"happy":{}})", no_neutral));
    CHECK(!set_emotions(no_neutral));
    CHECK((*emotions())[0].name == "neutral");

    // A model may change the case of a name it was given.
    std::vector<Emotion> cased;
    CHECK(parse_expressions(R"({"neutral":{},"Feliz":{},"feliz":{},"ácido":{},"3×":{}})", cased));
    CHECK(set_emotions(cased));
    CHECK(emotion_index_any_case(emotions(), "feliz") == 2 && emotion_index_any_case(emotions(), "Feliz") == 1);
    CHECK(emotion_index_any_case(emotions(), "Ácido") == 3 && emotion_index_any_case(emotions(), "ÁCIDO") == 3);
    CHECK(emotion_index_any_case(emotions(), "3÷") == -1 && emotion_index_any_case(emotions(), "\xC3") == -1);
    CHECK(emotion_index_any_case(emotions(), "") == -1 && emotion_index("Neutral") == -1);
    CHECK(set_emotions(ordered));

    // Whoever was drawing keeps the table they had, and the index of a name is not
    // the same in the next one.
    const Emotions before = emotions();
    CHECK(emotion_index(before, "happy") == 1);
    std::vector<Emotion> other;
    CHECK(parse_expressions(R"({"neutral":{"blink_ms":4321}})", other));
    CHECK(set_emotions(other));
    CHECK((*before)[1].name == "happy" && (*before)[0].blink_period_ms == 1234);
    CHECK((*emotions())[0].blink_period_ms == 4321 && emotion_index("happy") == -1);
    set_emotions(before);
    CHECK(emotions() == before);

    std::vector<Mood> m;
    CHECK(!set_moods(m));
    CHECK(parse_moods(R"({"solo":{"anim":"spin"}})", m, /*bare_map=*/true));
    const Moods old = moods();
    CHECK(set_moods(m) && moods()->size() == 1 && old->size() > 1);
  }
  return 0;
}

static int test_moods() {
  std::vector<Mood> v;

  // Wrapped in a manifest, which is how pack.json actually ships it.
  CHECK(parse_moods(
      R"({"id":"zero","moods":{"fuego":{"anim":"pulse","period_ms":1800,
          "floor":0.1,"dir":"ccw","colors":["#ff3300","#ff8800"]}}})", v));
  CHECK(v.size() == 1);
  CHECK(v[0].name == "fuego");
  CHECK(v[0].anim == Anim::Pulse);
  CHECK(v[0].period_ms == 1800);
  CHECK(v[0].dir == -1);
  CHECK(v[0].colors.size() == 2);
  CHECK(v[0].colors[0].r == 0xff && v[0].colors[1].g == 0x88);

  // A bare map is accepted too.
  CHECK(parse_moods(R"({"off":{"anim":"off"}})", v, /*bare_map=*/true));
  CHECK(v[0].anim == Anim::Off);

  // Every primitive resolves, and an unknown one falls back to Breathe --
  // something visible and slow, never something fast or dark.
  CHECK(parse_moods(R"({"a":{"anim":"solid"}})", v, /*bare_map=*/true)); CHECK(v[0].anim == Anim::Solid);
  CHECK(parse_moods(R"({"a":{"anim":"spin"}})", v, /*bare_map=*/true));  CHECK(v[0].anim == Anim::Spin);
  CHECK(parse_moods(R"({"a":{"anim":"nope"}})", v, /*bare_map=*/true));  CHECK(v[0].anim == Anim::Breathe);
  CHECK(parse_moods(R"({"a":{}})", v, /*bare_map=*/true));               CHECK(v[0].anim == Anim::Breathe);
  CHECK(parse_moods(R"({"a":{"anim":"SPIN"}})", v, /*bare_map=*/true));  CHECK(v[0].anim == Anim::Breathe);

  // No colours means "follow the face", which is the empty vector.
  CHECK(parse_moods(R"({"a":{}})", v, /*bare_map=*/true));
  CHECK(v[0].colors.empty());

  // A period below one frame would be a strobe, not an animation.
  // The floor is two ring frames, not one: at one frame the phase advances by
  // exactly 1.0 and floor() puts it back to zero, so the ring FREEZES.
  CHECK(parse_moods(R"({"a":{"period_ms":0}})", v, /*bare_map=*/true));   CHECK(v[0].period_ms == kMinPeriodMs);
  CHECK(parse_moods(R"({"a":{"period_ms":-5}})", v, /*bare_map=*/true));  CHECK(v[0].period_ms == kMinPeriodMs);
  CHECK(kMinPeriodMs >= 2 * kRingFrameMs);
  CHECK(parse_moods(R"({"a":{"floor":9}})", v, /*bare_map=*/true));       CHECK(v[0].floor == 1.0f);
  CHECK(parse_moods(R"({"a":{"floor":-9}})", v, /*bare_map=*/true));      CHECK(v[0].floor == 0.0f);

  // Bad colours are dropped individually; good ones in the same array survive.
  CHECK(parse_moods(R"({"a":{"colors":["#zzz","#00ff00",7,null,"#0000ff"]}})", v, /*bare_map=*/true));
  CHECK(v[0].colors.size() == 2);
  CHECK(v[0].colors[0].g == 0xff && v[0].colors[1].b == 0xff);

  // colors of the wrong shape entirely.
  CHECK(parse_moods(R"({"a":{"colors":"#ff0000"}})", v, /*bare_map=*/true));
  CHECK(v[0].colors.empty());

  // The colour cap holds.
  std::string many = R"({"a":{"colors":[)";
  for (int i = 0; i < 40; i++) many += (i ? ",\"#010203\"" : "\"#010203\"");
  many += "]}}";
  CHECK(parse_moods(many.c_str(), v, /*bare_map=*/true));
  CHECK(v[0].colors.size() == kMaxColors);

  CHECK(!parse_moods("{", v, /*bare_map=*/true));
  CHECK(!parse_moods(R"({"moods":{}})", v, /*bare_map=*/true));

  // A manifest is NOT a bare mood map. Read as one, every top-level key became
  // a mood: {"id":"zero","expressions":{...}} produced a mood called
  // "expressions" and replaced all four built-ins. One typo -- "mood" for
  // "moods" -- was enough, and the ring then sat on it forever.
  CHECK(!parse_moods(R"({"id":"zero","name":"B","expressions":{"map":"x"}})", v));
  CHECK(!parse_moods(R"({"id":"zero","mood":{"fuego":{"anim":"pulse"}}})", v));
  CHECK(!parse_moods(R"({"moods":42,"expressions":{"map":"x"}})", v));
  // With the flag it is still accepted, which is what a standalone file needs.
  CHECK(parse_moods(R"({"solo":{"anim":"spin"}})", v, /*bare_map=*/true));

  // dir is reported, not silently defaulted.
  CHECK(parse_moods(R"({"a":{"dir":"ccw"}})", v, /*bare_map=*/true));
  CHECK(v[0].dir == -1 && !v[0].unknown_dir);
  CHECK(parse_moods(R"({"a":{"dir":"cw"}})", v, /*bare_map=*/true));
  CHECK(v[0].dir == 1 && !v[0].unknown_dir);
  CHECK(parse_moods(R"({"a":{"dir":"left"}})", v, /*bare_map=*/true));
  CHECK(v[0].dir == 1 && v[0].unknown_dir);

  // 1e999 is valid JSON syntax; cJSON stores +inf with type Number, so this is
  // real input, not a thought experiment. Collapsing a non-finite to the LOW
  // end inverted every clamp -- period_ms landed on the strobe the range
  // exists to forbid.
  CHECK(parse_moods(R"({"a":{"period_ms":1e999}})", v, /*bare_map=*/true));
  CHECK(v[0].period_ms == 600000);
  CHECK(parse_moods(R"({"a":{"period_ms":-1e999}})", v, /*bare_map=*/true));
  CHECK(v[0].period_ms == kMinPeriodMs);
  CHECK(parse_moods(R"({"a":{"floor":1e999}})", v, /*bare_map=*/true));
  CHECK(v[0].floor == 1.0f);

  // Names are capped and screened: one becomes lines/<name>.txt.
  CHECK(!parse_moods(R"({"a/b":{"anim":"spin"}})", v, /*bare_map=*/true));
  CHECK(!parse_moods(R"({"../../flash/reflexes/main":{}})", v, /*bare_map=*/true));
  {
    const std::string big = std::string("{\"") + std::string(200, 'x') + "\":{}}";
    CHECK(!parse_moods(big.c_str(), v, /*bare_map=*/true));
  }

  // Nesting depth is checked BEFORE cJSON sees the document. cJSON_Parse is
  // recursive at ~96 bytes of stack per level against an 8 KB main task, so
  // ~85 levels panics inside the parser -- before the face exists, from a
  // pack that persists. A permanent boot loop out of 200 bytes.
  {
    const std::string deep = std::string(200, '[') + std::string(200, ']');
    CHECK(!parse_moods(deep.c_str(), v, /*bare_map=*/true));
    std::vector<Emotion> e;
    CHECK(!parse_expressions(deep.c_str(), e));
    // A bracket inside a string must not count towards the depth.
    CHECK(parse_moods(R"({"a":{"anim":"spin","dir":"[[[[[[[[[[cw"}})", v,
                      /*bare_map=*/true));
  }

  // has_object_member tells an OMITTED section from a MALFORMED one, so the
  // loader can keep the built-ins for a pack that customises only one table,
  // yet reject a pack whose "moods" is present but junk (which would install a
  // good expression half beside a built-in mood half, or the reverse).
  CHECK(has_object_member(R"({"moods":{"x":{"anim":"spin"}}})", "moods"));  // present, good
  CHECK(has_object_member(R"({"moods":"nonsense"})", "moods"));  // present, wrong type -> malformed
  CHECK(has_object_member(R"({"moods":{}})", "moods"));          // present, empty -> malformed
  CHECK(!has_object_member(R"({"id":"zero","name":"B"})", "moods"));  // omitted
  CHECK(!has_object_member("not json at all", "moods"));         // unparseable
  CHECK(!has_object_member(R"(["moods"])", "moods"));            // root not an object
  return 0;
}

static int test_moments() {
  Moments m = parse_moments(R"({"moments":{"thinking":"curious","listening":"hura\u00f1o","x":"y"}})");
  CHECK(m.thinking == "curious" && m.listening == "hura\xC3\xB1o");
  for (const char* none : {"", "{", "[]", "{}", R"({"moments":7})", R"({"moments":["curious"]})",
                           R"({"moments":{"thinking":7,"listening":{"a":"b"}}})"}) {
    m = parse_moments(none);
    CHECK(m.thinking.empty() && m.listening.empty());
  }
  m = parse_moments(R"({"moments":{"thinking":")" + std::string(kMaxName + 1, 'a') + "\"}}");
  CHECK(m.thinking.empty());
  CHECK(parse_moments(R"({"moments":)" + std::string(5000, '[')).thinking.empty());
  return 0;
}

static int test_phrases() {
  packparse::Phrases p = packparse::parse_phrases(R"({"phrases":{"timer":"Time! {time}","no_clock":7,"x":"y"}})");
  CHECK(p.text[0] == "Time! {time}" && p.text[1].empty() && p.text[3].empty());
  for (const std::string& none : {std::string(), std::string("[]"), std::string(R"({"phrases":"a"})"),
                                  R"({"phrases":{"timer":")" + std::string(121, 'a') + "\"}}",
                                  std::string("{\"phrases\":{\"timer\":\"a\xff\"}}"),
                                  R"({"phrases":)" + std::string(5000, '[')})
    CHECK(packparse::parse_phrases(none).text[0].empty());
  return 0;
}

static int test_voices() {
  const packparse::Voices v = packparse::parse_voices(R"({"voice":{"elevenlabs":"AbCdEf0123456789wxYZ","openai":"marin"}})");
  CHECK(v.elevenlabs == "AbCdEf0123456789wxYZ" && v.openai == "marin");
  CHECK(packparse::parse_voices(R"({"voice":{"elevenlabs":"a/b","openai":"cedar"}})").openai == "cedar");
  const std::string longest(64, 'a');   // as many as the settings page takes
  CHECK(packparse::parse_voices(R"({"voice":{"elevenlabs":")" + longest + "\"}}").elevenlabs == longest);
  CHECK(packparse::parse_voices(R"({"voice":{"voice_id":"warm_host"}})").ignored);
  CHECK(!v.ignored && !packparse::parse_voices("{}").ignored);
  // It goes into a URL as it is: no path, no query and no line of its own.
  for (const std::string& none : {std::string(), std::string("{}"), std::string(R"({"voice":"abc"})"),
                                  std::string(R"({"voice":{"elevenlabs":7}})"),
                                  std::string(R"({"voice":{"elevenlabs":"../user"}})"),
                                  std::string(R"({"voice":{"elevenlabs":"a?b=c"}})"),
                                  std::string(R"({"voice":{"elevenlabs":"a\r\nx: y"}})"),
                                  R"({"voice":{"elevenlabs":")" + std::string(65, 'a') + "\"}}",
                                  R"({"voice":)" + std::string(5000, '[')})
    CHECK(packparse::parse_voices(none).elevenlabs.empty());
  return 0;
}

static int test_language() {
  CHECK(packparse::parse_language(R"({"language":"es"})") == "es");
  // It goes into a request as it is, so it must not bring a line of its own.
  for (const std::string& none : {std::string(), std::string("{}"), std::string(R"({"language":7})"),
                                  std::string(R"({"language":"ES"})"), std::string(R"({"language":"e"})"),
                                  std::string(R"({"language":"es-CO"})"), std::string(R"({"language":"\r\n"})"),
                                  std::string(R"({"language":"es\r\n--x"})"),
                                  R"({"language":)" + std::string(5000, '[')})
    CHECK(packparse::parse_language(none).empty());
  return 0;
}

static int test_system_prompt() {
  const char* problem;
  auto parse = [&](const std::string& json) { return parse_system_prompt(json, &problem); };
  auto prompt = [&](const std::string& text) {
    return parse("{\"brain\":{\"system_prompt\":\"" + text + "\"}}");
  };

  CHECK(prompt("Eres un ni\xC3\xB1o.\\nHablas poco.") == "Eres un ni\xC3\xB1o.\nHablas poco.");
  CHECK(!problem);

  // Not saying who the buddy is is allowed, and is not a problem.
  for (const char* none : {"", "{}", R"({"brain":{}})", R"({"system_prompt":"x"})"})
    CHECK(parse(none).empty() && !problem);
  CHECK(prompt(" \\n\\t ").empty() && !problem);

  // Something there that cannot be used is.
  for (const char* bad : {"{", "[]", "null", R"({"brain":"x"})", R"({"brain":["x"]})",
                          R"({"brain":null})", R"({"brain":{"system_prompt":7}})",
                          R"({"brain":{"system_prompt":null}})",
                          R"({"brain":{"system_prompt":["x"]}})"})
    CHECK(parse(bad).empty() && problem);
  CHECK(parse(R"({"brain":)" + std::string(5000, '[')).empty() && problem);

  // Too long is refused, not cut: half a character may say the opposite.
  CHECK(prompt(std::string(kMaxSystemPrompt, 'a')).size() == kMaxSystemPrompt && !problem);
  CHECK(prompt(std::string(kMaxSystemPrompt + 1, 'a')).empty() && problem);

  // \u0000 cut the text there: "never" stayed and what it forbade was gone.
  CHECK(prompt("Nunca\\u0000 hables de medicinas.").empty() && problem);
  CHECK(prompt("\\u0000Eres un gato.").empty() && problem);
  // Each one of these is six bytes in the request.
  CHECK(prompt("Eres\\u0001 un gato.").empty() && problem);

  // Not read yet, so it is said. The rest of the character stands.
  CHECK(parse(R"({"brain":{"system_prompt":"Eres un gato.","guardrails":"x"}})") ==
        "Eres un gato.");
  CHECK(problem);
  CHECK(parse(R"({"brain":{"guardrails":"x"}})").empty() && problem);

  // A pack.json saved as Latin-1 parses, and then the API refuses every
  // question: a buddy whose brain never answers, from one ñ.
  CHECK(prompt("Eres un ni\xF1o.").empty() && problem);
  CHECK(utf8_ok("a\xC3\xB1\xE2\x82\xAC\xF0\x9F\xA4\x96"));
  CHECK(utf8_ok("\xED\x9F\xBF\xEE\x80\x80\xF4\x8F\xBF\xBF"));
  for (const char* bad : {"\x80", "\xC3", "\xC3(", "\xC0\xAF", "\xE0\x80\xAF", "\xE2\x82",
                          "\xED\xA0\x80", "\xF0\x80\x80\x80", "\xF0\x9F\xA4",
                          "\xF4\x90\x80\x80", "\xF5\x80\x80\x80", "\xFF"})
    CHECK(!utf8_ok(bad));
  return 0;
}

int main() {
  if (test_expressions()) return 1;
  if (test_moods()) return 1;
  if (test_moments()) return 1;
  if (test_phrases()) return 1;
  if (test_voices()) return 1;
  if (test_language()) return 1;
  if (test_system_prompt()) return 1;
  std::printf("pack parser: %d checks passed\n", checks);
  return 0;
}
