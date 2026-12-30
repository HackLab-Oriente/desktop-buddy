#!/usr/bin/env bash
# The host tests, several at once. No toolchain and no board.
#
#   ./run.sh              all of them
#   ./run.sh bus ndef     only these
#   JOBS=1 ./run.sh       one at a time
#
# A new test is a function here and its name in ALL. They share this directory,
# so each one writes files of its own; what two of them need goes in prepare().
# On macOS, sentences and pack_change do not link, and those that use cJSON do
# not find it in /usr/include.
set -euo pipefail
cd "$(dirname "$0")"

# The slow ones first, so that none is left for the end.
ALL="berry lab_clocks sentences pack_change face_motion face zones bus ndef
  markov pack settings access brain speech notes home actions blocks clocks
  packcheck latin1 urldecode payload webui setup_page dns gestures net_policy
  net_trial moments boot_button"

PACK="../components/lines/lines.cpp ../components/pack/pack.cpp
  ../components/pack/pack_store.cpp ../components/bus/bus.cpp
  ../components/expressions/face_model.cpp
  ../components/expressions/mood_model.cpp markov.o zero_pack.o"

prepare() {
  cc -std=c11 -Wall -Wextra -fsanitize=address,undefined -fno-sanitize-recover=all \
    -I../components/markov/include \
    -c ../components/markov/markov.c -o markov.o
  # GNU ld only.
  if [ "$(uname)" = Linux ]; then
    python3 ../components/pack/pack_image.py ../../packs/zero zero_pack.bin
    ld -r -b binary -z noexecstack -o zero_pack.o zero_pack.bin
  fi
}

# Event bus. No toolchain, no hardware: the bus is deliberately
# platform-neutral so its behaviour can be tested in seconds on any machine.
bus() {
  c++ -std=c++17 -Wall -Wextra -Wno-unused-parameter \
    -fsanitize=address,undefined -fno-sanitize-recover=all \
    -pthread -I../components/bus/include \
    test_bus.cpp ../components/bus/bus.cpp -o test_bus
  ./test_bus
}

# NDEF decoder. This one parses bytes off an NFC sticker -- untrusted input
# from an object a stranger can leave on your desk -- so it runs under ASan
# and UBSan. That is not theatre: the first version of this decoder had a
# signed-overflow that let a hostile length escape its clamp and read past the
# buffer, and this is what caught it.
ndef() {
  c++ -std=c++17 -Wall -Wextra \
    -fsanitize=address,undefined -fno-sanitize-recover=all \
    -I../components/senses test_ndef.cpp -o test_ndef
  ./test_ndef
}

# Markov generator. It walks corpus text supplied by
# a pack, and a pack is untrusted. The reviewed spike version wrote past a
# fixed offset table at 4095 unique words, spun forever on a full hash table,
# and called abort() on a long word -- turning a corpus edit into a boot loop.
# Every one of those is a case in here now.
markov() {
  SAN="-fsanitize=address,undefined -fno-sanitize-recover=all"
  c++ -std=c++17 -Wall -Wextra $SAN \
    -I../components/markov/include \
    test_markov.cpp markov.o -o test_markov
  ./test_markov
}

# Pack parser. A pack is untrusted input too -- they get shared, mailed, and
# once #21 lands, installed off a card. The bar is that a broken or hostile
# pack yields a dull face, never a crash and never a renderer handed a
# zero-width eye. So the cases that matter are wrong types, absurd numbers and
# truncated files, not the happy path.
pack() {
  c++ -std=c++17 -Wall -Wextra \
    -fsanitize=address,undefined -fno-sanitize-recover=all \
    -I../components/pack -I../components/expressions/include \
    -I/usr/include/cjson \
    test_pack.cpp \
    ../components/expressions/face_model.cpp \
    ../components/expressions/mood_model.cpp \
    -lcjson -o test_pack
  ./test_pack
}

# Face on the panel. Every number of a face comes from a pack or from the web
# UI and ends up as a position in a buffer.
face() {
  c++ -std=c++17 -Wall -Wextra -O1 \
    -fsanitize=address,undefined -fno-sanitize-recover=all \
    -I../components/pack -I../components/expressions -I../components/expressions/include \
    -I/usr/include/cjson \
    test_face.cpp ../components/expressions/face_model.cpp \
    ../components/expressions/mood_model.cpp -lcjson -o test_face
  ./test_face
}

# Changing from one face to another.
face_motion() {
  c++ -std=c++17 -Wall -Wextra -O1 \
    -fsanitize=address,undefined -fno-sanitize-recover=all \
    -I../components/pack -I../components/expressions -I../components/expressions/include \
    -I/usr/include/cjson \
    test_face_motion.cpp ../components/expressions/face_model.cpp \
    ../components/expressions/mood_model.cpp -lcjson -o test_face_motion
  ./test_face_motion
}

# Sentences. Banks and Markov settings come from the pack too. It also loads
# the real packs/zero, so an expression without its bank fails here and not in
# a boot log nobody reads.
sentences() {
  c++ -std=c++17 -Wall -Wextra \
    -fsanitize=address,undefined -fno-sanitize-recover=all \
    -Istubs -I../components/lines/include -I../components/markov/include \
    -I../components/pack -I../components/pack/include -I../components/bus/include \
    -I../components/expressions/include -I/usr/include/cjson \
    test_lines.cpp $PACK -lcjson -o test_lines
  ./test_lines
}

# Changes to a pack. Anyone on the network can send these, and they end up in
# flash: what is refused, what a full or missing flash does, and that the pack
# that comes with the firmware is never the one written to.
pack_change() {
  c++ -std=c++17 -Wall -Wextra \
    -fsanitize=address,undefined -fno-sanitize-recover=all \
    -DBUDDY_FLASH='"flash_pack"' \
    -Istubs -I../components/lines/include -I../components/markov/include \
    -I../components/pack -I../components/pack/include -I../components/bus/include \
    -I../components/expressions/include -I/usr/include/cjson \
    test_pack_change.cpp $PACK -lcjson -o test_pack_change
  ./test_pack_change
}

# Settings. Anyone on the network can send these, and one of them is a key
# that must not come back in an error.
settings() {
  c++ -std=c++17 -Wall -Wextra \
    -fsanitize=address,undefined -fno-sanitize-recover=all \
    -Istubs -I../components/config/include -I../components/webui \
    -I../components/bus/include -I../components/pack/include -I/usr/include/cjson \
    test_config.cpp ../components/config/config.cpp ../components/config/access.cpp \
    ../components/bus/bus.cpp -lcjson -o test_config
  ./test_config
}

# Access to the web UI. Every way in without the PIN or the password: guessing
# it, using it twice, or an empty one matching a password that was never set.
access() {
  c++ -std=c++17 -Wall -Wextra \
    -fsanitize=address,undefined -fno-sanitize-recover=all \
    -Istubs -I../components/config/include -I../components/bus/include \
    -I../components/pack/include -I/usr/include/cjson \
    test_access.cpp ../components/config/access.cpp ../components/config/config.cpp \
    ../components/bus/bus.cpp -lcjson -o test_access
  ./test_access
}

# Brain reply. Claude thinks before some answers and sends that block first:
# reading only the first one lost 11 of 20.
brain() {
  c++ -std=c++17 -Wall -Wextra \
    -fsanitize=address,undefined -fno-sanitize-recover=all \
    -I/usr/include/cjson \
    test_brain_reply.cpp ../components/brain/brain_reply.cpp -lcjson -o test_brain_reply
  ./test_brain_reply
  c++ -std=c++17 -Wall -Wextra \
    -fsanitize=address,undefined -fno-sanitize-recover=all \
    -I/usr/include/cjson \
    test_brain_request.cpp ../components/brain/brain_request.cpp \
    ../components/brain/brain_talk.cpp -lcjson -o test_brain_request
  ./test_brain_request
  c++ -std=c++17 -Wall -Wextra \
    -fsanitize=address,undefined -fno-sanitize-recover=all \
    -I/usr/include/cjson \
    test_brain_talk.cpp ../components/brain/brain_talk.cpp \
    ../components/brain/brain_request.cpp -lcjson -o test_brain_talk
  ./test_brain_talk
}

# Speech providers. What they answer comes from the network, and the audio in
# it goes to the speaker.
speech() {
  c++ -std=c++17 -Wall -Wextra \
    -fsanitize=address,undefined -fno-sanitize-recover=all \
    -I../components/voice -I../components/voice/include -I/usr/include/cjson \
    test_speech_wire.cpp ../components/voice/speech_wire.cpp -lcjson -o test_speech_wire
  ./test_speech_wire
  c++ -std=c++17 -Wall -Wextra -O1 \
    -fsanitize=address,undefined -fno-sanitize-recover=all \
    -I../components/voice test_loudness.cpp -o test_loudness
  ./test_loudness
  # When a turn begins and ends after the wake word.
  c++ -std=c++17 -Wall -Wextra \
    -fsanitize=address,undefined -fno-sanitize-recover=all \
    -I../components/voice test_talk_gate.cpp -o test_talk_gate
  ./test_talk_gate
}

# What it knows about its owner. It goes with every question: a byte the API
# refuses would silence the buddy.
notes() {
  c++ -std=c++17 -Wall -Wextra -fsanitize=address,undefined -fno-sanitize-recover=all \
    -I../components/notes -I../components/notes/include -I../components/pack/include \
    test_notes.cpp -o test_notes
  ./test_notes
  C=../components
  c++ -std=c++17 -Wall -Wextra -fsanitize=address,undefined -fno-sanitize-recover=all \
    -Istubs -I$C/actions/include -I$C/brain -I$C/brain/include -I$C/bus/include \
    -I$C/clock/include -I$C/notes -I$C/notes/include -I$C/pack/include \
    -I$C/timers/include -I$C/reminders -I$C/reminders/include -I$C/home/include \
    -I/usr/include/cjson \
    test_owner_actions.cpp $C/actions/actions.cpp $C/actions/actions_parse.cpp \
    $C/notes/notes.cpp $C/reminders/reminders.cpp $C/brain/brain_reply.cpp $C/bus/bus.cpp -lcjson -o test_owner_actions
  ./test_owner_actions
}

# Home Assistant. It answers from the network, and one that was done must not
# look like a failure.
home() {
  C=../components
  c++ -std=c++17 -Wall -Wextra -fsanitize=address,undefined -fno-sanitize-recover=all \
    -Istubs -I$C/home -I$C/home/include -I$C/config/include -I$C/pack/include \
    -I/usr/include/cjson \
    test_home.cpp $C/home/home.cpp $C/home/home_wire.cpp -lcjson -o test_home
  ./test_home
}

# Actions, countdowns and clock. What a model may make the buddy do is a
# closed list, and it can be talked into writing anything.
actions() {
  SAN="-std=c++17 -Wall -Wextra -fsanitize=address,undefined -fno-sanitize-recover=all"
  C=../components
  c++ $SAN -I$C/actions -I$C/actions/include -I$C/timers/include -I$C/clock/include -I$C/home/include \
    -I$C/pack/include -I/usr/include/cjson \
    test_actions.cpp $C/actions/actions_parse.cpp -lcjson -o test_actions
  ./test_actions
  c++ $SAN -I$C/timers/include test_timers.cpp -o test_timers
  ./test_timers
  c++ $SAN -I$C/clock/include -I$C/config/include test_clock.cpp $C/clock/clock.cpp -o test_clock
  ./test_clock
  # The date is a model's, and a restart must not lose one or tell it twice.
  c++ $SAN -Istubs -I$C/reminders -I$C/reminders/include -I$C/pack/include \
    -I$C/bus/include -I$C/clock/include \
    test_reminders.cpp $C/reminders/reminders.cpp $C/bus/bus.cpp -o test_reminders
  ./test_reminders
  c++ $SAN -I$C/expressions test_notices.cpp -o test_notices
  ./test_notices
}

# Berry script guard. A main.be with 40 nested ifs put an S3 in a boot loop:
# it overflowed the task, and it is recompiled at every boot. The per-file
# flags are the firmware's, from redirects.txt. UBSan covers only our side;
# leaks are off because a refused script leaks the lexer's buffers.
berry() {
  export ASAN_OPTIONS=detect_leaks=0
  B=../components/berry_host
  (cd $B/berry && mkdir -p generate &&
    python3 tools/coc/coc -o generate src default -c ../port/berry_conf.h)
  INC="-I$B/port -I$B/berry/src -I$B/berry/default -I$B/berry/generate"
  mkdir -p berry_obj
  for f in $B/berry/src/*.c $B/berry/default/be_modtab.c $B/berry/default/be_port.c $B/port/pack_sandbox.c; do
    EXTRA=$(sed -n "s/^$(basename $f) //p" $B/port/redirects.txt)
    cc -w -g -O1 -fsanitize=address $EXTRA $INC -c $f -o berry_obj/$(basename $f .c).o
  done
  c++ -std=c++17 -Wall -Wextra \
    -fsanitize=address,undefined -fno-sanitize-recover=all $INC \
    test_berry_guard.cpp $B/port/vm_guard.cpp berry_obj/*.o \
    -lm -o test_berry_guard
  ./test_berry_guard
  # Replacing the reflexes: a refused upload changes nothing, and a
  # script that crashes, hangs or floods the bus can still be replaced.
  c++ -std=c++17 -Wall -Wextra -pthread \
    -fsanitize=address,undefined -fno-sanitize-recover=all \
    -Istubs -I$B/include -I../components/bus/include $INC \
    test_reflex_replace.cpp $B/port/vm_guard.cpp ../components/bus/bus.cpp \
    berry_obj/*.o -lm -o test_reflex_replace
  ./test_reflex_replace
}

# Blocks of the reflex editor. Saved programs keep opening and writing the
# same Berry, and what they write cannot ask itself for ever or outgrow the
# parser: each case is one a review found.
blocks() {
  node test_blocks.mjs
}

# Time zones. The page works out the rule the buddy counts with, for every
# zone there is.
zones() {
  node test_zone.mjs
}

# Technical clocks. Their names are in the settings, the firmware and the
# page, and two of their tables in the last two.
clocks() {
  node test_clocks.mjs
}

# Pack check. The page and the terminal say what is wrong with a pack before
# the buddy does. Its limits are compared with the firmware's, and packs/ has
# to pass.
packcheck() {
  cd ../..
  node firmware/host_test/test_packcheck.mjs
  node tools/validar-pack.mjs packs/*/
}

# Latin-1 text normaliser. It walks UTF-8
# from an LLM into a fixed buffer. The interesting cases are truncated
# sequences and a two-byte character landing on the last free byte.
latin1() {
  c++ -std=c++17 -Wall -Wextra \
    -fsanitize=address,undefined -fno-sanitize-recover=all \
    -I../components/expressions test_latin1.cpp -o test_latin1
  ./test_latin1
  c++ -std=c++17 -Wall -Wextra -fsanitize=address,undefined -fno-sanitize-recover=all \
    -I../components/expressions -I../components/expressions/include test_face_text.cpp -o test_face_text
  ./test_face_text
  c++ -std=c++17 -Wall -Wextra -fsanitize=address,undefined -fno-sanitize-recover=all \
    -I../components/expressions test_clock_show.cpp -o test_clock_show
  ./test_clock_show
  c++ -std=c++17 -Wall -Wextra \
    -fsanitize=address,undefined -fno-sanitize-recover=all \
    -I../components/expressions -I../components/expressions/include -I../components/timers/include \
    test_hearing_show.cpp -o test_hearing_show
  ./test_hearing_show
  c++ -std=c++17 -Wall -Wextra \
    -fsanitize=address,undefined -fno-sanitize-recover=all \
    -I../components/expressions -I../components/expressions/include -I../components/timers/include \
    test_timer_rings.cpp -o test_timer_rings
  ./test_timer_rings
}

# The technical clocks, drawn. The slowest one here.
lab_clocks() {
  c++ -std=c++17 -Wall -Wextra -O1 \
    -fsanitize=address,undefined -fno-sanitize-recover=all \
    -I../components/expressions -I../components/expressions/include \
    test_lab_clocks.cpp -o test_lab_clocks
  ./test_lab_clocks
}

# URL Decoder. Tests the captive portal payload decoder. The interesting cases
# are bounds checks, invalid characters, and truncation.
urldecode() {
  c++ -std=c++17 -Wall -Wextra \
    -fsanitize=address,undefined -fno-sanitize-recover=all \
    -I../components/webui test_urldecode.cpp -o test_urldecode
  ./test_urldecode
}

# Payload Parser. Tests the captive portal payload parser.
payload() {
  c++ -std=c++17 -Wall -Wextra \
    -fsanitize=address,undefined -fno-sanitize-recover=all \
    -I../components/webui test_payload_parser.cpp -o test_payload_parser
  ./test_payload_parser
}

# WebUI HTTP utilities.
webui() {
  c++ -std=c++17 -Wall -Wextra \
    -fsanitize=address,undefined -fno-sanitize-recover=all \
    -I../components/webui test_webui.cpp -o test_webui
  ./test_webui
}

# Portal form. It echoes the network name into the page, and a name is 32
# bytes of anything, a <script> included.
setup_page() {
  c++ -std=c++17 -Wall -Wextra \
    -fsanitize=address,undefined -fno-sanitize-recover=all \
    -I../components/webui -I../components/net/include \
    -I../components/config/include test_setup_page.cpp -o test_setup_page
  ./test_setup_page
}

# Captive DNS Parser. A failed recvfrom() arrived here as a length of SIZE_MAX
# and the label walk read past the 512-byte buffer.
dns() {
  c++ -std=c++17 -Wall -Wextra \
    -fsanitize=address,undefined -fno-sanitize-recover=all \
    -I../components/net test_dns.cpp -o test_dns
  ./test_dns
}

# Touch Gestures FSM. The 10 s hold once swallowed the release, so a long pet
# never ended.
gestures() {
  c++ -std=c++17 -Wall -Wextra \
    -fsanitize=address,undefined -fno-sanitize-recover=all \
    -I../components/senses test_touch_fsm.cpp -o test_touch_fsm
  ./test_touch_fsm
}

# WiFi portal policy. A router slower than 15 s left the buddy as a QR code
# until somebody power-cycled it (#90). Every way in and out of the portal is
# a case.
net_policy() {
  c++ -std=c++17 -Wall -Wextra \
    -fsanitize=address,undefined -fno-sanitize-recover=all \
    -I../components/net test_net_policy.cpp -o test_net_policy
  ./test_net_policy
}

# Trying a network from the portal. A right password can take several
# attempts, and a wrong one must be told while the person is still looking at
# the page (#87).
net_trial() {
  c++ -std=c++17 -Wall -Wextra \
    -fsanitize=address,undefined -fno-sanitize-recover=all \
    -I../components/net -I../components/net/include \
    -I../components/config/include test_net_trial.cpp -o test_net_trial
  ./test_net_trial
}

# Face while listening and thinking. It goes back to the face there was,
# unless another one came meanwhile.
moments() {
  c++ -std=c++17 -Wall -Wextra \
    -fsanitize=address,undefined -fno-sanitize-recover=all \
    -I../components/pack/include test_moments.cpp -o test_moments
  ./test_moments
}

# BOOT button. 3 s opens the portal and 10 s erases everything, on the same
# button.
boot_button() {
  c++ -std=c++17 -Wall -Wextra \
    -fsanitize=address,undefined -fno-sanitize-recover=all \
    -I../main test_boot_button.cpp -o test_boot_button
  ./test_boot_button
}

one() {
  local log=".run/$1.log" from=$SECONDS state=ok
  # Not `if "$1"`: inside a condition, bash ignores set -e.
  bash "$PWD/run.sh" --only "$1" >"$log" 2>&1 || state=FAILED
  # A single write, so that two tests do not mix their lines.
  printf '%s\n' "$(
    [ -z "${GITHUB_ACTIONS:-}" ] || echo "::group::$1: $state, $((SECONDS - from)) s"
    [ -n "${GITHUB_ACTIONS:-}" ] || echo "== $1: $state, $((SECONDS - from)) s"
    cat "$log"
    [ -z "${GITHUB_ACTIONS:-}" ] || echo "::endgroup::"
  )"
  [ $state = ok ] || { echo "$1" >>.run/failed; return 1; }
}

case "${1:-}" in
  --only) "$2"; exit ;;
  --one) one "$2"; exit ;;
esac

for name in "$@"; do
  case " $(echo $ALL) " in *" $name "*) ;; *) echo "no test called $name; there are: "$ALL >&2; exit 2 ;; esac
done

rm -rf .run && mkdir .run
prepare
jobs=${JOBS:-$(getconf _NPROCESSORS_ONLN)}
if printf '%s\n' ${@:-$ALL} | xargs -P "$jobs" -n 1 bash "$PWD/run.sh" --one; then
  echo "all passed"
else
  echo "FAILED: $(sort .run/failed 2>/dev/null | tr '\n' ' ')"
  exit 1
fi
