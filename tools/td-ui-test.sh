#!/usr/bin/env bash
# Chat behaviour of the TDLib version on the scenario transport (xvfb, no account), checked from its debug state:
#   1. reaching the start of a chat leaves the screen where it was (the reserve above goes without a jump to the end);
#   2. only the rows near the screen keep their photos decoded, and photos far off come back the same;
#   3. the decodes of a chat that closed don't go on;
#   4. a group with topics: its list of topics, a topic with only its messages, a message sent and one received
#      landing only in their topics, the list closed when the group stops having topics;
#   5. forwarding: the chats to choose from (Saved Messages first, a search), a topic asked for, the message
#      waiting in the chosen place, sent with a comment and the sender's name, or alone as a copy;
#   6. pinned messages: the bar shows the newest, a tap goes back through them and round, the picture in it keeps
#      its size, the list of them, unpinning and pinning with the questions, a bar hidden in a topic where only
#      admins pin until a new message is pinned there;
#   7. reactions: the chips under messages, a tap setting and taking back, one reaction at a time, the double tap's
#      quick one, custom emoji as pictures, the menu's strip and all of them, who reacted in a group, the heart in
#      the list going once the message is seen, and a channel scrolled while reactions keep coming without building
#      a row again;
#   8. reading and writing: a channel's sponsored message (seen, its button counted), a video's progress and its
#      opening by itself, a file stopped and opened with a second tap, a GIF and a sticker opened, links, mentions,
#      a spoiler and a bot command among emoji, Save and Copy in the menu, a menu closed with its chat, a failed
#      send sent again, a slow one that doesn't move when confirmed, the up arrow, deleting only here.
#   9. places: a place, a venue and a live location in a chat with their maps, a location's map with the distance,
#      the picker sending the device's position, a place nearby, a place found by name and a point on the map;
#      live locations: the bar, one's own sent, moved, on the shared map and stopped there, and going on after a
#      restart; the chat's card with a group's members, a member's card, muting from it; the contacts with a
#      search; About; a call from a person's card;
#   11. the fullscreen media viewer: full size, zoom, pan, save, swipes between media and down to dismiss,
#      hidden panels and spoiler media, video, and textures released when closed.
#   12. the player: a voice message downloading plays, pauses, plays on, the next voice message follows by itself; a
#      song downloaded slower than it plays waits for its data, a seek far ahead moves the download there, the next
#      song follows; a drag along the bar; it plays on with the chat closed; stopped, its thread is gone.
#   13. recording a voice message: the microphone only with an empty field, held and let go it is sent as Ogg Opus
#      with its waveform and plays; a tap only says to hold, slid left it is deleted, slid up it records on with the
#      chat closed and is sent from it opened again; another chat ends it; it pauses what plays.
#   14. sending files: the refused ones and why, the dialog's tiles, removing one, its title and switches, a photo and a
#      video in an album with the caption on the photo, as documents, twelve photos in albums of ten and two in
#      order, the caption's limit, the upload's progress and a tap that stops it; pasting a picture, files and text
#      (and paste-test, which needs a display); no dialog where media are forbidden; slow mode: one message at a
#      time, then the time left;
#   15. invite links: a chat joined opens, another asks to join and opens, an expired one says so; tg://settings; a
#      file saved before it came is saved with its chat closed.
#   16. bots: the menu with the commands, the suggestions for a "/", a command sent from the menu and answered; the
#      reply keyboard: a button sends its text, the bot takes the keyboard away and brings a one-time one, the toggle;
#      the inline keyboard: a link, a callback as a toast and as an alert, a text copied, a login with its question,
#      a disabled button; a group's bots in its menu; a bot's empty chat with Restart, started with a keyboard;
#      an invitation to a bot's chat, a bot's widget and an on-chain offer for a gift as text; a rich message, and its
#      first lines in the pinned bar, a reply and the chat list.
#   17. accounts: a second account added and shown, the settings' list of accounts and a switch from it, a third
#      account's sign-in given up from its login, the state file, logging out of one account leaves the other, and
#      out of the last one the login comes. Proxies on the login of a first start: added, used, checked, turned off,
#      Back to the number typed, a proxy's link asked about at once, the same list after the sign-in; an account
#      added starts with them and keeps its own, its sign-in given up with them open; a server with markup in its
#      name shown as it is; the proxy button on the code, password and name pages, Back from the proxies to them.
#   17g. failed sends and requests: a toast says why, in the language pack's words (FLOOD_WAIT with its time), once
#      for the same error in a row, with the account's name when another account is shown; nothing left as sending.
#   17f. sound stuck in OpenAL's first setup (tests/openal-hang.c, as in the Flatpak on FuriOS): a voice message,
#      a recording, call tones and account switches while they hang leave the interface answering, and the
#      interface asks OpenAL nothing itself.
#   18. touch: the chat list's swipes, message reply without catching vertical scrolling, bottom sheet actions.
#   19. chat pictures: each chat's picture comes into its row once downloaded, and stays through fast scrolling.
#   20. the keyboard (with python-xlib): a chat's menu with Shift+F10, a chat opened with Return, Tab onto the
#      newest message, its menu with the Menu key, Reply from it, Escape; a tap leaves the focus off the message;
#      new messages in the open chat announced, several at once as their number. Names: tools/a11y-test.sh.
#   21. a language pack that never comes (TDLib offline, nothing cached): switching accounts doesn't wait for it.
#   22. names, titles, messages and a bot's answer with "<", ">", "&" and "<b>" in them: shown as they are, no
#      markup warnings, nothing escaped twice.
#   23. links that ask before they open: a text link saying something else (Cancel, Open, Copy Link), a link showing
#      its address opens at once, a look-alike address in punycode, a long one whole, a bot's link button; a bot
#      command tapped goes into the field, not to the chat.
#   24. a new version: the notice under the chat list for one out there and for one installed, closed until a newer
#      one comes (also after a restart), an update's progress, failure and refusal (where to allow it), and the
#      update or Restart starting the program again in place of the running one, with its window.
#   25. database key error: a wrong key shows the error page without deleting or recreating the account, and Try again
#      retries opening it.
#   tools/td-ui-test.sh [binary]        default build-td/agent-chat/contrail
set -euo pipefail
BIN=$(realpath "${1:-build-td/agent-chat/contrail}")
# Built in the Debian container: what is named otherwise here comes from that container (as mem-scenario.sh does).
missing=$(ldd "$BIN" | awk '/not found/{print $1}')
if [[ -n $missing ]]; then
  LIBS=~/.cache/contrail-scenario/libs
  mkdir -p "$LIBS"
  export LD_LIBRARY_PATH=$LIBS${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}
  # A library copied may need others missing here (FFmpeg's do): ldd sees them once it is there.
  for _ in 1 2 3 4 5; do
    [[ -n $missing ]] || break
    for lib in $missing; do
      [[ -e $LIBS/$lib ]] || podman run --rm -v "$LIBS":/out:z localhost/contrail-desktop \
        sh -c "cp -L /usr/lib/x86_64-linux-gnu/$lib /out/" || { echo "no $lib in localhost/contrail-desktop" >&2; exit 1; }
    done
    missing=$(ldd "$BIN" | awk '/not found/{print $1}')
  done
fi
if [[ -z ${CONTRAIL_UI_INNER:-} ]]; then
  work=$(mktemp -d)
  mkdir -m 700 "$work/runtime"
  exec env CONTRAIL_UI_INNER=1 CONTRAIL_UI_WORK="$work" XDG_RUNTIME_DIR="$work/runtime" XDG_CACHE_HOME="$work/cache" \
    XDG_CONFIG_HOME="$work/config" XDG_DATA_HOME="$work/data" XDG_STATE_HOME="$work/state" \
    dbus-run-session -- xvfb-run -a -s '-screen 0 420x900x24' "$0" "$BIN"
fi
command -v import > /dev/null && command -v compare > /dev/null || { echo "needs ImageMagick (import, compare)" >&2; exit 2; }
WORK=${CONTRAIL_UI_WORK:-$(mktemp -d)}
unset CONTRAIL_TD_DIR
P=
# GTK's complaints that aren't Contrail's: Vulkan's, and libadwaita 1.7's (Debian 13, carried by the DEB). Its
# AdwAlertDialog measures a heading's unwrapped label for the dialog's width even when the label is wider
# (measure_heading(), fixed in 1.8.0), as with the log-out question on a window this narrow; the wrapped heading
# shows in full.
NOT_OURS=Vulkan
[[ $(pkg-config --modversion libadwaita-1 2>/dev/null) == 1.7.* ]] && NOT_OURS+='|Trying to measure GtkLabel'
# The portal's gvfs and document mounts can stay busy a moment: their removal doesn't decide the result.
trap '[[ -n $P ]] && kill "$P" 2>/dev/null; rm -rf "$WORK" 2>/dev/null || true' EXIT
fail() { echo "FAIL: $*"; echo "log: $WORK/log.txt (kept)"; trap - EXIT; [[ -n $P ]] && kill "$P" 2>/dev/null; exit 1; }

start() {
  mkdir -p "$WORK/data" "$WORK/config"
  # Saved files go here, not to the user's folders.
  printf 'XDG_DOWNLOAD_DIR="%s/downloads"\nXDG_PICTURES_DIR="%s/pictures"\n' "$WORK" "$WORK" > "$WORK/config/user-dirs.dirs"
  CONTRAIL_SCENARIO=$1 CONTRAIL_SCENARIO_PHOTOS=1 CONTRAIL_DEBUG=1 G_MESSAGES_DEBUG=all GSETTINGS_BACKEND=memory \
    XDG_CONFIG_HOME=$WORK/config \
    GTK_A11Y=none XDG_DATA_HOME=$WORK/data LANG=${CONTRAIL_UI_LANG:-C.UTF-8} ADW_DISABLE_PORTAL=1 GDK_BACKEND=x11 \
    LD_PRELOAD=${PRELOAD:-${LD_PRELOAD:-}} "$BIN" > "$WORK/log.txt" 2>&1 &
  P=$!
  for _ in $(seq 100); do
    gdbus introspect --session --dest io.github.x_vlad_x.Contrail.Devel --object-path /io/github/x_vlad_x/Contrail/Devel \
      > /dev/null 2>&1 && break
    kill -0 "$P" 2>/dev/null || fail "it exited: $(tail -3 "$WORK/log.txt")"
    sleep 0.2
  done
  sleep 2
}
stop() { kill "$P" 2>/dev/null || true; wait "$P" 2>/dev/null || true; P=; rm -rf "$WORK/data"; }
c() {
  gdbus call --session --dest io.github.x_vlad_x.Contrail.Devel --object-path /io/github/x_vlad_x/Contrail/Devel \
    --method org.gtk.Actions.Activate debug "[<'$1'>]" '{}' > /dev/null
  sleep "${2:-0.3}"
}
# One field of the chat state, asked for now.
state() {
  local before
  before=$(grep -c 'chat state:' "$WORK/log.txt" || true)
  c state 0
  for _ in $(seq 50); do (( $(grep -c 'chat state:' "$WORK/log.txt" || true) > before )) && break; sleep 0.1; done
  local value
  value=$(grep 'chat state:' "$WORK/log.txt" | tail -1 | sed -n "s/.* $1=\([-0-9]*\).*/\1/p")
  [[ -n $value ]] || fail "no $1 in the chat state"
  echo "$value"
}
# The newest log line with $1, after asking for it with the debug command $2.
asked() {
  local before
  before=$(grep -c "$1" "$WORK/log.txt" || true)
  c "$2" 0
  for _ in $(seq 50); do (( $(grep -c "$1" "$WORK/log.txt" || true) > before )) && break; sleep 0.1; done
  grep "$1" "$WORK/log.txt" | tail -1
}

echo "1. The start of a chat"
start 150
c 'chat 0' 3
reached=0
for _ in $(seq 12); do
  c 'scroll -3000' 0.6
  if [[ $(state top) == 1 && $(state reserve) == 0 ]]; then reached=1; break; fi
done
(( reached )) || fail "the start of the chat wasn't reached"
value=$(state value) upper=$(state upper) page=$(state page)
[[ $(state stick) == 0 ]] || fail "it sticks to the bottom after reaching the start"
(( value + page < upper - 1000 )) || fail "the screen went to the end of the chat (value=$value upper=$upper)"
echo "   ok: value=$value of $upper"
stop

echo "2. Photos near the screen and far off"
# Scrollbars that stay instead of fading after a scroll: what the shots below show doesn't depend on when they
# are taken. GTK reads the file once, at the start.
mkdir -p "$WORK/config/gtk-4.0"
printf '[Settings]\ngtk-overlay-scrolling=false\n' > "$WORK/config/gtk-4.0/settings.ini"
start 400
rm "$WORK/config/gtk-4.0/settings.ini"
c 'chat 0' 3
for _ in $(seq 6); do c 'scroll -600' 0.4; done
sleep 2
import -window root "$WORK/before.png"
for _ in $(seq 20); do c 'scroll -1500' 0.3; done
sleep 2
rows=$(state rows) near=$(state nearRows)
(( near > 0 && near * 2 < rows )) || fail "rows with photos decoded: $near of $rows"
echo "   ok: $near of $rows rows hold their photos"
for _ in $(seq 20); do c 'scroll 1500' 0.3; done
sleep 1.5
import -window root "$WORK/back.png"
diff=$(compare -metric AE -fuzz 2% "$WORK/before.png" "$WORK/back.png" null: 2>&1 | cut -d' ' -f1) || true
[[ $diff =~ ^[0-9.e+]+$ ]] || fail "compare: $diff"
diff=$(LC_ALL=C printf '%.0f' "$diff")
(( diff < 200 )) || fail "the screen differs after coming back: $diff pixels"
echo "   ok: back where it was, $diff pixels differ"

echo "3. A closed chat's decodes"
# A fling's worth of photos asked for, and the chat closed before they are all decoded.
for _ in $(seq 8); do c 'scroll -3000' 0.05; done
c back 0.2
decodes=$(grep -c 'Picture: [0-9]' "$WORK/log.txt" || true)
sleep 3
later=$(grep -c 'Picture: [0-9]' "$WORK/log.txt" || true)
# Only the ones already running finish: two decode threads.
(( later - decodes <= 2 )) || fail "pictures still decoded after the chat closed: $((later - decodes))"
echo "   ok: $((later - decodes)) decodes finished after closing"
stop

echo "4. Topics of a group"
start 120
# The scenario's group with topics is below the 40 friends.
c 'chat 40' 2
line=$(asked 'topics chat=' topic-state)
[[ $line == *": [2 pinned unread=0] [4 muted unread=0] [3 unread=2] [1 unread=0]" ]] || fail "topics: $line"
c 'topic 2' 2
line=$(asked 'chat topic=' state)
[[ $line == *"topic=3 topics=3 "* ]] || fail "topic 3 holds other messages: $line"
c 'send hello topic' 1
line=$(asked 'chat topic=' state)
[[ $line == *'topics=3 newestText="hello topic"'* ]] || fail "sent in topic 3: $line"
# Somebody writes in General while topic 3 is open.
c 'send /in 1 ping general' 1
line=$(asked 'chat topic=' state)
[[ $line == *'topics=3 newestText="hello topic"'* ]] || fail "a message of General in topic 3: $line"
line=$(asked 'topics chat=' topic-state)
[[ $line == *"[3 unread=0 current]"*"[1 unread=1]"* ]] || fail "topics after the messages: $line"
c 'topic 2' 2
line=$(asked 'chat topic=' state)
[[ $line == *'topic=1 topics=1 newestText="ping general"'* ]] || fail "General: $line"
c 'send /unforum' 1.5
line=$(asked 'list shown=' list-state)
[[ $line == *"selected=-1"* ]] || fail "the topic is still open: $line"
before=$(grep -c 'topics chat=' "$WORK/log.txt" || true)
c topic-state 1
(( $(grep -c 'topics chat=' "$WORK/log.txt" || true) == before )) || fail "the topics stay without a forum"
echo "   ok"
stop

echo "5. Forwarding"
start 120
# Friend 2's newest message, 120, is this account's.
c 'chat 1' 3
c forward 1
line=$(asked 'forward picker:' forward-picker)
[[ $line == *'page=chats forum=0 shown=47 messages=1 rows: "Saved Messages" "Friend 1" "Friend 2" '* ]] \
  || fail "the chats to forward to: $line"
c 'forward-search club' 0.5
line=$(asked 'forward picker:' forward-picker)
[[ $line == *'shown=1 messages=1 rows: "Contrail Club"' ]] || fail "the search: $line"
c forward-enter 1.5
line=$(asked 'forward picker:' forward-picker)
# The closed topic is not offered.
[[ $line == *'page=topics forum=-400 shown=3 messages=1 rows: "Help" "Random" "General"' ]] || fail "topics: $line"
c 'forward-pick-topic 1' 2
line=$(asked 'chat topic=' state)
[[ $line == *"topic=3 "* ]] || fail "Random isn't open: $line"
line=$(asked 'chat forward:' state)
[[ $line == *'waiting=1 names=1 bar=1 sendable=1 title="Forward Message" text="Vlad: Message 120"'* ]] \
  || fail "the bar: $line"
# It waits there while other chats are open.
c 'chat 0' 2
c 'chat 40' 2
c 'topic 2' 2
line=$(asked 'chat forward:' state)
[[ $line == *"waiting=1 names=1 bar=1 "* ]] || fail "gone after leaving: $line"
c 'send with a comment' 1.5
line=$(asked 'chat forward:' state)
[[ $line == *'waiting=0 '*' ["with a comment"] ["Message 120" from="Vlad"]' ]] || fail "sent with a comment: $line"
line=$(asked 'chat topic=' state)
[[ $line == *"topic=3 topics=3 "* ]] || fail "not in the topic: $line"
# Without the names and without a comment: a copy.
c 'chat 0' 2
c forward 1
c 'forward-search friend 3' 0.5
c forward-enter 2
c 'forward-mode no-names' 0.5
line=$(asked 'chat forward:' state)
[[ $line == *'waiting=1 names=0 bar=1 sendable=1 title="Forward Message" text="Sender names removed: Message 120"'* ]] \
  || fail "no names: $line"
c send 1.5
line=$(asked 'chat forward:' state)
[[ $line == *'waiting=0 '*' ["Message 120"]' && $line != *from=* ]] || fail "sent as a copy: $line"
echo "   ok"
stop
echo "6. Pinned messages"
start 120
c 'chat 0' 3
pinned() { asked 'chat pinned:' pinned-state; }
line=$(pinned)
[[ $line == *'ids=[30,70,100] total=3 current=100 '*'title="Pinned message" text="Message 100" preview=0 '*' list=1 close=0' ]] \
  || fail "the bar: $line"
height=$(sed -n 's/.* bar=[0-9]*x\([0-9]*\) .*/\1/p' <<< "$line")
c pinned-bar 1.5
line=$(pinned)
[[ $line == *'current=70 clicked=100 '*'title="Pinned message #2" text="Photo, Pinned photo" preview=1 36x36 picture=36x36 '* ]] \
  || fail "the second tap: $line"
[[ $line == *" bar=410x$height "* ]] || fail "the picture changed the bar's height ($height): $line"
c pinned-bar 1.5
line=$(pinned)
[[ $line == *'current=30 clicked=70 '*'title="Pinned message #1" text="Message 30" preview=0 '* ]] || fail "the oldest: $line"
c pinned-bar 1.5
line=$(pinned)
[[ $line == *'current=100 clicked=30 '* ]] || fail "not round to the newest: $line"
# Jumping down to the newest goes on with the one before it.
c pinned-bar 1.5
line=$(pinned)
[[ $line == *'current=70 clicked=100 '* ]] || fail "after the newest: $line"
c pinned-list 1.5
line=$(asked 'pinned list:' pinned-list-state)
[[ $line == *'title="3 pinned messages" rows=3 action="Unpin all 3 messages" '*'"Message 100"]'*'"Photo, Pinned photo"]'*'"Message 30"]' ]] \
  || fail "the list: $line"
c 'pinned-list-pick 2' 2
line=$(pinned)
[[ $line == *'clicked=30 '* ]] || fail "picked from the list: $line"
c 'unpin 100' 1
line=$(asked 'dialog:' dialog)
[[ $line == *'heading="Would you like to unpin this message?"'* ]] || fail "the question: $line"
c 'dialog-answer unpin' 1
line=$(pinned)
[[ $line == *'ids=[30,70] total=2 '* ]] || fail "unpinned: $line"
c 'scroll bottom' 1
c 'pin 110' 1
line=$(asked 'dialog:' dialog)
[[ $line == *'heading="Would you like to pin this message?" body="" check="Also pin for Friend" checked=0' ]] \
  || fail "the question: $line"
c 'dialog-answer pin' 1.5
line=$(pinned)
[[ $line == *'ids=[30,70,110] total=3 current=110 '*'text="Message 110"'* ]] || fail "pinned: $line"
# Only admins pin in the group: the bar can be hidden, until something new is pinned.
c 'chat 40' 2
c 'topic 2' 2
line=$(pinned)
[[ $line == *'ids=[103] total=1 current=103 clicked=0 shown=1 hidden=0 canPin=0 '*' close=1' ]] || fail "in the topic: $line"
c pinned-close 1
line=$(asked 'dialog:' dialog)
[[ $line == *'body="Do you want to hide the pinned message bar?'* ]] || fail "the question: $line"
c 'dialog-answer hide' 1
line=$(pinned)
[[ $line == *'shown=0 hidden=1 '* ]] || fail "not hidden: $line"
c 'chat 0' 2
c 'chat 40' 2
c 'topic 2' 2
line=$(pinned)
[[ $line == *'ids=[103] '*'shown=0 hidden=1 '* ]] || fail "back after leaving: $line"
c 'send /pin 20' 1.5
line=$(pinned)
[[ $line == *'ids=[103,203] total=2 current=203 clicked=0 shown=1 hidden=0 '* ]] || fail "a new one pinned: $line"
echo "   ok"
stop
echo "7. Reactions"
start 120
# The chat list's heart: Friend 2's newest message has a new reaction.
hearts() {
  c tree 1
  awk '/Message: .* tree$/ { n = NR } { line[NR] = $0 } END { for (i = n; i <= NR; ++i) print line[i] }' "$WORK/log.txt" \
    | grep -c 'GtkLabel "❤" ' || true
}
(( $(hearts) == 1 )) || fail "no heart in the list"
react() { asked 'chat reactions:' "reactions-state $1"; }
c 'chat 0' 3
line=$(react 112)
[[ $line == *'message=112 [ 👍=1 ❤=1* ] chips=[👍 avatar][❤* avatar] '* ]] || fail "the chips: $line"
builds=$(sed -n 's/.* builds=\([0-9]*\) .*/\1/p' <<< "$line")
c 'react 👍 112' 0.5
line=$(react 112)
# One reaction at a time: the heart goes.
[[ $line == *'[ 👍=2* ] chips=[👍* avatar avatar] '*" builds=$builds rebuilds=0 "* ]] || fail "a tap on the chip: $line"
c 'react 👍 112' 0.5
line=$(react 112)
[[ $line == *'[ 👍=1 ] chips=[👍 avatar] '* ]] || fail "taken back: $line"
c 'react-quick 118' 0.5
line=$(react 118)
[[ $line == *'[ ❤=1* ] '*' quick=❤ '* ]] || fail "the quick reaction: $line"
c 'react-quick 118' 0.5
line=$(react 118)
[[ $line == *'[ ] chips= '* ]] || fail "the quick reaction taken back: $line"
line=$(react 117)
[[ $line == *'chips=[👍 avatar][custom:5000000001 picture=18px@18x18 avatar] '* ]] || fail "a custom emoji: $line"
line=$(react 116)
[[ $line == *'chips=[custom:5000000002 picture=18px@18x18 avatar] '* ]] || fail "an animated custom emoji: $line"
line=$(react 115)
[[ $line == *'chips=[custom:5000000003 alt=🐟'*' avatar] '* ]] || fail "a custom emoji without a still picture: $line"
c 'menu 117' 1
line=$(asked 'chat reactions menu:' 'reactions-state 117')
[[ $line == *': 6 [👍][❤][🔥][🥰][👏][😁]' ]] || fail "the menu: $line"
c 'reactions-more 117' 1
line=$(asked 'chat reactions all:' 'reactions-state 117')
[[ $line == *': 10 [👍][❤][🔥][🥰][👏][😁][🤔][🤯][😱][🎉]' ]] || fail "all of them: $line"
# Seen: the heart goes (the dialog goes with the chat).
c 'chat 1' 3
line=$(react 120)
[[ $line == *'[ 🔥=1 ] '*' unread=0 chatUnread=0 '* ]] || fail "not read: $line"
c back 1
(( $(hearts) == 0 )) || fail "the heart stays"
# Friend 6: two mentions and a reaction screens above the end, and the round buttons to them. A tap goes to the
# oldest, which is read once seen; a long press reads them all; the "@" in the list goes with them.
c 'chat 5' 3
line=$(asked 'chat state:' state)
[[ $line == *' toBottom=0 toBottomCount=- mentions=2 mentionsButton=1 reactions=1 reactionsButton=1 '* ]] \
  || fail "the buttons to the unread: $line"
c 'jump mentions' 3
grep -q 'chat jump: mentions found=2 of 2 oldest=20' "$WORK/log.txt" || fail "the oldest mention wasn't asked for"
line=$(asked 'chat state:' state)
[[ $line == *' toBottom=1 toBottomCount=- mentions=1 mentionsButton=1 reactions=1 reactionsButton=1 '* ]] \
  || fail "the mention jumped to wasn't read: $line"
c 'read-all mentions' 1
line=$(asked 'chat state:' state)
[[ $line == *' mentions=0 mentionsButton=0 reactions=1 reactionsButton=1 '* ]] || fail "not all mentions read: $line"
c 'jump reactions' 3
grep -q 'chat jump: reactions found=1 of 1 oldest=30' "$WORK/log.txt" || fail "the unread reaction wasn't asked for"
line=$(asked 'chat state:' state)
[[ $line == *' mentions=0 mentionsButton=0 reactions=0 reactionsButton=0 '* ]] || fail "the reaction jumped to wasn't read: $line"
c back 1
c tree 1
awk '/Message: .* tree$/ { n = NR } { line[NR] = $0 } END { for (i = n; i <= NR; ++i) print line[i] }' "$WORK/log.txt" \
  | grep -q 'GtkLabel "@" ' && fail 'the "@" stays in the list'
# The unread count on the button to the end.
c 'chat 3' 3
c 'scroll -3000' 1
line=$(asked 'chat state:' state)
[[ $line == *' toBottom=1 toBottomCount=4 '* ]] || fail "the unread count on the way down: $line"
c back 1
# Who reacted, in a group.
c 'chat 40' 2
c 'topic 0' 2
line=$(react 292)
[[ $line == *'[ 👍=2 ] chips=[👍 avatar avatar] who=1 '* ]] || fail "in the group: $line"
c 'reacted 292' 1
line=$(asked 'chat reactions who:' 'reactions-state 292')
[[ $line == *'title="2 Reacted" rows: "Clara M" "Anna K"' ]] || fail "who reacted: $line"
stop
# A busy channel: reactions come to its posts all the time while it is scrolled through.
start 400
c 'chat 41' 3
for _ in $(seq 12); do c 'scroll -1500' 0.4; done
for _ in $(seq 12); do c 'scroll 1500' 0.4; done
sleep 1
line=$(react 400)
rows=$(sed -n 's/.* rows=\([0-9]*\) .*/\1/p' <<< "$line")
builds=$(sed -n 's/.* builds=\([0-9]*\) .*/\1/p' <<< "$line")
bars=$(sed -n 's/.* bars=\([0-9]*\) .*/\1/p' <<< "$line")
updates=$(sed -n 's/.* updates=\([0-9]*\) .*/\1/p' <<< "$line")
[[ $line == *' rebuilds=0 '* ]] || fail "rows built again: $line"
(( updates > 50 && bars == builds && rows > 100 )) || fail "the chips made again: $line"
echo "   ok: $updates reactions came to $rows rows, none built again"
stop
echo "8. Reading and writing: a sponsored message, media, links, the menu, failed and slow sends"
start 120
c 'chat 42' 3
line=$(asked 'chat sponsored:' sponsored)
[[ $line == *'received=1 waiting=0 placed=1 after=20 shown=1 viewed=1 clicks=0' ]] || fail "the sponsored message: $line"
grep -q 'Scenario: sponsored message 5 viewed' "$WORK/log.txt" || fail "the sponsored message wasn't counted as seen"
c 'menu -1' 1.5
line=$(asked 'chat menu:' menu-state)
[[ $line == *'open=0 '* ]] || fail "the sponsored message has a menu: $line"
# Its button: the click is counted, then its t.me link opens the chat it leads to.
c 'tap -1' 2
grep -q 'Scenario: sponsored message 5 clicked, media=0' "$WORK/log.txt" || fail "the click wasn't counted"
[[ $(asked 'chat topic=' state) == *' id=1' ]] || fail "the sponsored link didn't open Friend 1"
c back 1
c 'chat 42' 3
# A video plays in the viewer: how much of it came while it downloads, then its player; nothing opens outside.
c 'tap 4' 0.6
line=$(asked 'viewer:' viewer-state)
[[ $line == *'open=1 '*'video=1 '*'progress="'*' % · '*' / '*'B"'* ]] || fail "the video's progress in the viewer: $line"
sleep 5
line=$(asked 'viewer:' viewer-state)
[[ $line == *'open=1 '*'loading=0 '*'progress=""'* ]] || fail "the video in the viewer once here: $line"
grep -q 'open: file://.*showcase-3000001.bin' "$WORK/log.txt" && fail "the video opened in another app"
c 'viewer-close' 0.5
# A file: a tap downloads it, another while it comes stops it; once here a second tap opens it.
c 'tap 14' 0.6
line=$(asked 'chat media:' 'media 14')
[[ $line == *' downloading '*'document="'*' MB · '*'progress='*'icon=process-stop-symbolic'* ]] || fail "the file's progress: $line"
c 'tap 14' 0.5
line=$(asked 'chat media:' 'media 14')
[[ $line == *' stopped '* && $line != *progress=* ]] || fail "the download didn't stop: $line"
c 'tap 14' 3.5
grep -q 'showcase-3000004' "$WORK/log.txt" && fail "the file opened without a second tap"
c 'tap 14' 0.5
grep -q 'open: file://.*showcase-3000004.bin' "$WORK/log.txt" || fail "the file didn't open"
# A GIF and a sticker go to the system's player and viewer.
c 'tap 5' 3.5
grep -q 'open: file://.*showcase-3000002.bin' "$WORK/log.txt" || fail "the GIF didn't open"
c 'tap 6' 0.5
grep -q 'open: file://.*sticker.png' "$WORK/log.txt" || fail "the sticker didn't open"
# Entities among emoji are where they belong; a spoiler opens with a tap; links lead to their chats.
line=$(asked 'chat tap:' 'tap-text 2 a tg link')
[[ $line == *'tg://resolve?domain=friend2 "a tg link"' ]] || fail "the tg link: $line"
sleep 1.5
[[ $(asked 'chat topic=' state) == *' id=2' ]] || fail "the tg link didn't open Friend 2"
c back 1
c 'chat 42' 3
line=$(asked 'chat tap:' 'tap-text 2 t.me/friend1/5')
[[ $line == *'https://t.me/friend1/5 "t.me/friend1/5"' ]] || fail "the message link: $line"
sleep 1.5
[[ $(asked 'chat topic=' state) == *' id=1' && $(state oldest) == 1 ]] || fail "the message link didn't open message 5"
c back 1
c 'chat 42' 3
for part in 'a link' '/help' '@friend1'; do
  line=$(asked 'chat tap:' "tap-text 2 $part")
  [[ $line == *"\"$part\"" ]] || fail "$part isn't where it belongs: $line"
  # The text link asks first (section 23).
  if [[ $part == 'a link' ]]; then c 'dialog-answer open' 0.3; fi
done
grep -q 'open: https://example.org/page' "$WORK/log.txt" || fail "the web link didn't open"
sleep 1.5
[[ $(asked 'chat topic=' state) == *' id=1' ]] || fail "the mention didn't open Friend 1"
c back 1
c 'chat 42' 3
line=$(asked 'chat tap:' 'tap-text 18 hidden')
[[ $line == *'spoiler "hidden words"' ]] || fail "the spoiler: $line"
line=$(asked 'chat tap:' 'tap-text 18 hidden')
[[ $line == *'no link with "hidden"'* ]] || fail "the spoiler stays hidden: $line"
c 'tap-text 18 Friend 2' 1.5
[[ $(asked 'chat topic=' state) == *' id=2' ]] || fail "the mention didn't open Friend 2"
c back 1
c 'chat 42' 3
# The menu: a photo saved to Pictures, a file to Downloads, a text copied; a sticker isn't saved.
c 'menu 20' 1.5
[[ $(asked 'chat menu:' menu-state) == *'[Save As...=msg.save]'* ]] || fail "no Save for a photo"
c 'menu-do save' 1
grep -q 'toast: photo_.*\.jpg' "$WORK/log.txt" || fail "the photo wasn't saved"
ls "$WORK"/pictures/photo_*.jpg > /dev/null 2>&1 || fail "no photo in Pictures"
c 'menu 14' 1.5
c 'menu-do save' 1
grep -q 'toast: Image was saved to your Downloads folder' "$WORK/log.txt" || fail "the file wasn't saved"
[[ -f $WORK/downloads/report.pdf ]] || fail "no report.pdf in Downloads"
c 'menu 6' 1.5
[[ $(asked 'chat menu:' menu-state) != *'msg.save'* ]] || fail "a sticker can be saved"
c 'menu 15' 1.5
c 'menu-do copy' 0.5
grep -q 'toast: Text copied to clipboard.' "$WORK/log.txt" || fail "no toast for a copied text"
# A menu open when the chat closes goes with it.
c 'menu 18' 1.5
c back 1
grep -q 'Finalizing GtkListBoxRow' "$WORK/log.txt" && fail "a row was finalized with its menu"
# Writing: a send that fails is shown and sent again; one the server confirms later stays where it is.
c 'chat 0' 3
c 'send /fail broken message' 1
line=$(asked 'chat media:' 'media 0')
[[ $line == *'local=1 failed=1 '*'status=dialog-error-symbolic'* ]] || fail "the failed send: $line"
c 'menu 0' 1.5
[[ $(asked 'chat menu:' menu-state) == *'[Retry=msg.retry]'* ]] || fail "no Retry"
c 'menu-do retry' 1
[[ $(asked 'chat media:' 'media 0') == *'local=0 failed=0 '*'status=contrail-check-symbolic'* ]] || fail "not sent again"
c 'send /slow slow message' 0.2
before=$(asked 'chat media:' 'media 0')
[[ $before == *'local=1 '*'status=contrail-clock-symbolic'* ]] || fail "the slow send: $before"
sleep 2
after=$(asked 'chat media:' 'media 0')
[[ $after == *'local=0 '* ]] || fail "not confirmed: $after"
[[ $(sed -n 's/.* y=\([-0-9]*\) .*/\1/p' <<< "$before") == $(sed -n 's/.* y=\([-0-9]*\) .*/\1/p' <<< "$after") ]] \
  || fail "the message moved when confirmed: $before / $after"
c 'edit-last' 1
[[ $(state editing) == 122 ]] || fail "the up arrow doesn't edit the last message"
c 'send edited' 1
c 'menu 120' 1.5
c 'menu-do delete' 1
[[ $(asked 'dialog:' dialog) == *'check="Delete for everyone" checked=1' ]] || fail "no choice for whom to delete"
c 'dialog-check 0' 0.2
c 'dialog-answer delete' 1
(( $(state messages) == 101 )) || fail "not deleted"
# A bot command in a message goes into the field with a tap, and is sent from there.
c 'chat 2' 3
c 'tap-text 120 /help' 1
c 'send /help' 1.5
[[ $(asked 'chat topic=' state) == *'newestText="/help"'* ]] || fail "the bot command wasn't sent"
# A hashtag: the chat list searches for it.
c back 1
c 'chat 42' 3
c 'tap-text 2 #contrail' 1
c tree 0.5
grep -q 'GtkSearchEntry "#contrail"' "$WORK/log.txt" || fail "the hashtag isn't searched for"
stop

# Section places: locations in a chat, their map, the picker.
section_places() {
  echo "9. Places"
  start 150
  c 'chat 43' 3
  [[ $(asked 'chat media:' 'media 2') == *'location map='*' shown'* ]] || fail "no map of the place: $(asked 'chat media:' 'media 2')"
  [[ $(asked 'chat media:' 'media 4') == *'live="updated 2 minutes ago" left="4'?'m"'* ]] \
    || fail "the live location: $(asked 'chat media:' 'media 4')"
  c tree 0.5
  grep -q 'GtkLabel "Red Square"' "$WORK/log.txt" || fail "no venue's name"
  # A place on the map: how far it is only after "my location".
  c 'tap 2' 1
  [[ $(asked 'Location viewer:' loc-state) == *'"Location" "" details="55.75580, 37.61730" distance="" '*'watching=0'* ]] \
    || fail "the place's map: $(grep 'Location viewer:' "$WORK/log.txt" | tail -1)"
  c loc-mine 0.3
  c 'loc-fix 55.7558 37.6273 8' 0.3
  [[ $(asked 'Location viewer:' loc-state) == *'distance="626 m away"'*'watching=1'* ]] \
    || fail "no distance: $(grep 'Location viewer:' "$WORK/log.txt" | tail -1)"
  c loc-close 0.5
  c 'tap 4' 1
  [[ $(asked 'Location viewer:' loc-state) == *'"Live Location" "Boris Places" details="updated 2 minutes ago"'* ]] \
    || fail "the live location's map: $(grep 'Location viewer:' "$WORK/log.txt" | tail -1)"
  c loc-close 0.5
  # The picker: the device's position, places nearby, a place found by name, a point on the map.
  c 'attach-menu location' 1
  [[ $(asked 'Location picker:' loc-state) == *'sensitive=1'*'watching=1'* ]] \
    || fail "the picker: $(grep 'Location picker:' "$WORK/log.txt" | tail -1)"
  c 'loc-fix 55.7000 37.6000 12' 1.5
  [[ $(asked 'Location picker:' loc-state) == *'send="Send My Current Location" "Accurate to 12 m" sensitive=1 pin=0 follow=1 venues=3'* ]] \
    || fail "the position in the picker: $(grep 'Location picker:' "$WORK/log.txt" | tail -1)"
  c 'loc-venue 1' 1
  [[ $(asked 'chat media:' 'media 6') == *'location map='* ]] || fail "the place nearby wasn't sent"
  grep -q 'Scenario: sent to Places:  55.70200 37.60000 "City Park"' "$WORK/log.txt" || fail "not the place chosen"
  c loc-picker 1
  c 'loc-search Pizza' 1.5
  grep -q 'Scenario: places near 55.70000 37.60000 "Pizza"' "$WORK/log.txt" || fail "no search by name"
  c 'loc-move 55.8000 37.7000' 1.5
  [[ $(asked 'Location picker:' loc-state) == *'send="Send This Location" "55.80000, 37.70000" sensitive=1 pin=1 follow=0'* ]] \
    || fail "a point on the map: $(grep 'Location picker:' "$WORK/log.txt" | tail -1)"
  c loc-send 1
  grep -q 'Scenario: sent to Places:  55.80000 37.70000 "" period 0' "$WORK/log.txt" || fail "the point wasn't sent"
  c 'loc-state' 0.3
  grep -q 'Location: no dialog shown' "$WORK/log.txt" || fail "the picker stayed"
  # Live locations: Boris's in the bar, one's own started from the picker, moved, seen on the shared map, stopped there.
  [[ $(asked 'Live bar:' live-bar) == *'revealed=1 text="Boris" stop=0 active=1' ]] || fail "no bar with Boris"
  c loc-picker 1
  c 'loc-fix 55.7000 37.6000 12' 1
  c loc-live 1
  c 'dialog-answer 15m' 1.5
  [[ $(asked 'Live bar:' live-bar) == *'text="Boris and you" stop=1 active=2' ]] \
    || fail "one's own live location isn't in the bar: $(grep 'Live bar:' "$WORK/log.txt" | tail -1)"
  [[ $(asked 'chat media:' 'media 8') == *'live="updated just now" left="1'?'m"'* ]] \
    || fail "the live location sent: $(grep 'chat media:' "$WORK/log.txt" | tail -1)"
  c live-update 0.3
  c 'loc-fix 55.7100 37.6100 10' 1
  grep -q 'Scenario: live location 8 moved to 55.71000 37.61000' "$WORK/log.txt" || fail "the live location didn't move"
  c live-bar-tap 1.5
  [[ $(asked 'Live map:' live-state) == *'pins=2 share="Stop Sharing My Location" watching=1 moved=0 rows: ["You" "updated just now"] ["Boris Places" "updated 2 minutes ago · '* ]] \
    || fail "the shared map: $(grep 'Live map:' "$WORK/log.txt" | tail -1)"
  c live-share 1
  grep -q 'Scenario: live location 8 stopped' "$WORK/log.txt" || fail "not stopped from the shared map"
  [[ $(asked 'Live map:' live-state) == *'pins=1 share="Share My Live Location"'* ]] \
    || fail "the shared map after stopping: $(grep 'Live map:' "$WORK/log.txt" | tail -1)"
  c loc-close 0.5
  [[ $(asked 'Live bar:' live-bar) == *'text="Boris" stop=0 active=1' ]] || fail "the bar after stopping"
  # The chat's card: the group's description and members, a member's card, muting from it.
  c profile 1.5
  [[ $(asked 'Profile: name' profile-state) == *'name="Places" status="3 members" mute=0 calls=0 info: [Description=Where we meet] members: "Vlad" "Anna Places" "Boris Places"'* ]] \
    || fail "the group's card: $(grep 'Profile: name' "$WORK/log.txt" | tail -1)"
  c 'profile-member 1' 1.5
  [[ $(asked 'Profile: name' profile-state) == *'name="Anna Places" status="last seen '*'mute=0 calls=2 info: [Mobile=+79990001001] [Bio=Loves maps]'* ]] \
    || fail "a member's card: $(grep 'Profile: name' "$WORK/log.txt" | tail -1)"
  c profile-mute 1
  [[ $(asked 'Profile: name' profile-state) == *'name="Anna Places"'*' mute=1 '* ]] || fail "not muted from the card"
  c loc-close 0.5
  c back 1
  # A person's card calls, as the chat's header does.
  c profile 1.5
  c 'profile-member 1' 1.5
  c 'profile-call 0' 1.5
  [[ $(asked 'call-state:' call-state) == *'active=1'* ]] || fail "the card's call didn't start: $(asked 'call-state:' call-state)"
  c call-hangup 1
  # The contacts: all of them, a search with the server's answer, a tap opening the chat; About.
  c contacts 1.5
  [[ $(asked 'Contacts:' contacts-state) == *'rows: "Anna Places" "Boris Places" "Friend 1" "Friend 2" "Friend 3"' ]] \
    || fail "the contacts: $(grep 'Contacts:' "$WORK/log.txt" | tail -1)"
  c 'contacts-search bor' 1.5
  [[ $(asked 'Contacts:' contacts-state) == *'query="bor" empty="" rows: "Boris Places"' ]] \
    || fail "the contacts found: $(grep 'Contacts:' "$WORK/log.txt" | tail -1)"
  c 'contacts-open 0' 2
  [[ $(asked 'chat topic=' state) == *' id=3002'* ]] || fail "the contact's chat didn't open"
  c about 1
  grep -q 'About: shown' "$WORK/log.txt" || fail "no About"
  stop
  # After a restart TDLib tells about one's own live location still shared: it goes on.
  CONTRAIL_SCENARIO_LIVE=1 start 150
  [[ $(asked 'Live locations: shares' live-locations) == *'shares=1 waiting=1 '*'[-700/6 period=2147483647 '* ]] \
    || fail "the live location of the last run: $(grep 'Live locations: shares' "$WORK/log.txt" | tail -1)"
  c 'loc-fix 55.7700 37.6300 8' 1
  grep -q 'Scenario: live location 6 moved to 55.77000 37.63000' "$WORK/log.txt" || fail "it didn't go on"
  stop
}
section_places
# Section background: the settings, the app without its window, the tray icon, notifications, the proxy. A fake
# notification server and tray watcher (td-fake-desktop.py) stand for the desktop.
section_background() {
  echo "10. Settings and the app in the background"
  local desktop=$WORK/desktop.txt fake
  : > "$desktop"
  "$(dirname "$(realpath "$0")")/td-fake-desktop.py" "$desktop" &
  fake=$!
  for _ in $(seq 50); do grep -q '^ready' "$desktop" && break; sleep 0.1; done
  grep -q '^ready' "$desktop" || fail "the fake desktop didn't start"
  bg() { asked 'bg: ' bg-state; }
  clean() { ! grep -E 'CRITICAL|Gtk-WARNING' "$WORK/log.txt" | grep -vE "$NOT_OURS" | head -3 | grep . || fail "GTK complained"; }
  start 120
  c settings 1.5
  local line
  line=$(asked 'settings:' settings-state)
  [[ $line == *'notify=1 sound=1 preview=1 background=0 account="Vlad" phone=15550001000'* ]] \
    || fail "the settings: $line"
  c tree 0.5
  for text in 'Notifications and Sounds' 'Desktop notifications' 'Allow sound' 'Show message text' \
      'Privacy and Security' 'Privacy' 'Active sessions' \
      'Run in the background' 'About Contrail' 'Log out' 'Saved Messages' '+15550001000'; do
    grep -q "\"$text\"" "$WORK/log.txt" || fail "no \"$text\" in the settings"
  done
  c 'settings-set notify 0' 0.3
  c tree 0.5
  grep 'AdwSwitchRow "Allow sound"' "$WORK/log.txt" | tail -1 | grep -q insensitive \
    || fail "the sound can be turned on without notifications"
  c 'settings-set notify 1' 0.3
  # In the background: the tray icon with the unread chats, the window closed and opened again on the same chat.
  [[ $(bg) == *'window=1 visible=1 background=0 tray=none'* ]] || fail "a tray icon without the background: $(bg)"
  c 'settings-set background 1' 1.5
  line=$(bg)
  [[ $line == *'background=1 tray=registered unread=10'* ]] || fail "no tray icon: $line"
  grep -q '^tray-register' "$desktop" || fail "the tray icon didn't register with the watcher"
  local item="org.kde.StatusNotifierItem-$P-1"
  [[ $(gdbus call --session --dest "$item" --object-path /StatusNotifierItem \
      --method org.freedesktop.DBus.Properties.Get org.kde.StatusNotifierItem Title) == *"Contrail (10)"* ]] \
    || fail "the tray icon's title has no unread chats"
  c back 0.5
  c 'chat 3' 2
  local chat place
  chat=$(bg | sed -n 's/.* chat=\([-0-9]*\).*/\1/p')
  [[ -n $chat && $chat != 0 ]] || fail "no chat opened: $(bg)"
  # Up from the end: the window built again comes back to the same place, not to the end.
  for _ in 1 2 3; do c 'scroll -900' 0.5; done
  sleep 1
  place=$(bg | sed -n 's/.* place=\([0-9]*\/[0-9]*\) .*/\1/p')
  [[ -n $place && $place != 0/* ]] || fail "no place up in the chat: $(bg)"
  c bg-close 2
  line=$(bg)
  [[ $line == *'window=0 '*'chat=0'* ]] || fail "the window stayed: $line"
  kill -0 "$P" || fail "it quit instead of staying in the background"
  grep -q 'background: the window is released' "$WORK/log.txt" || fail "the interface wasn't released"
  gdbus call --session --dest "$item" --object-path /StatusNotifierItem \
    --method org.kde.StatusNotifierItem.Activate 0 0 > /dev/null
  sleep 2
  line=$(bg)
  [[ $line == *"window=1 visible=1 "*"place=$place chat=$chat "* ]] || fail "the tray icon didn't bring the chat back: $line"
  c bg-close 2
  c bg-open 2
  [[ $(bg) == *"window=1 visible=1 "*"place=$place chat=$chat "* ]] || fail "the launcher didn't bring the chat back: $(bg)"
  # A topic comes back where it was too, not at its reading place further down: its message on top is shown again.
  c 'chat 40' 2
  c 'topic 2' 2
  for _ in 1 2 3; do c 'scroll -900' 0.5; done
  sleep 1
  local top again
  top=$(bg | sed -n 's/.* place=\([0-9]*\)\/.*/\1/p')
  [[ -n $top && $top != 0 ]] || fail "no place up in the topic: $(bg)"
  c bg-close 2
  c bg-open 3
  [[ $(asked 'chat topic=' state) == *'chat topic=3 '* ]] || fail "the topic didn't come back: $(asked 'chat topic=' state)"
  again=$(bg | sed -n 's/.* place=\([0-9]*\)\/.*/\1/p')
  [[ -n $again && $again != 0 ]] && (( again <= top )) || fail "the topic came back at $again, not at $top"
  clean
  # A network gone and back: TDLib is told once each time.
  [[ $(asked 'network:' net-state) == *'sent=0'* ]] || fail "the network type sent at the start: $(asked 'network:' net-state)"
  c 'net-simulate none' 0.2
  c 'net-simulate none' 0.2
  c 'net-simulate mobile' 0.5
  (( $(grep -c 'scenario: network' "$WORK/log.txt") == 2 )) || fail "the network changes weren't told once each"
  # The settings stay for the next start.
  kill "$P"; wait "$P" 2>/dev/null || true; P=
  # The restart in the background is off on the scenario unless asked for: its account would start from scratch.
  CONTRAIL_BACKGROUND_RESTART=1 start 120
  [[ $(bg) == *'background=1 tray=registered'* ]] || fail "the background setting was lost: $(bg)"
  [[ $(asked 'mem-guard:' mem-guard) == *'level=normal'* ]] || fail "no memory guard"
  c 'mem-simulate low' 0.5
  grep -q 'memory low, .* freeing what can be freed' "$WORK/log.txt" || fail "low memory isn't handled"
  # Notifications: two messages to a chat that isn't open, the window closed; one notification for both.
  notes() { grep -c "^$1" "$desktop" || true; }
  c 'chat 0' 2
  [[ $(bg) != *' chat=5 '* ]] || fail "the chat that gets messages is open"
  c 'send /notify2' 0.3
  c bg-close 3
  line=$(grep '^notify ' "$desktop" | tail -1)
  [[ $line == *'summary=Friend 5 body=Are you coming tonight? 1\nAre you coming tonight? 2 '* ]] \
    || fail "the notification: $line"
  [[ $line == *'actions=default,mark-read,inline-reply '*'sound=message-new-instant'* ]] || fail "its buttons: $line"
  (( $(notes notify) == 2 )) && [[ $line == *' replaces='[1-9]* ]] || fail "not one notification for the chat: $line"
  local id
  id=$(sed -n 's/^notify id=\([0-9]*\) .*/\1/p' <<< "$line")
  [[ $(asked 'notify:' notify-state) == *"[group=1 chat=5 shown=$id count=2 adopted=0]"* ]] || fail "$(asked 'notify:' notify-state)"
  # Answered from the notification: sent to the chat, which is read then, and the notification goes.
  gdbus call --session --dest org.contrail.FakeDesktop --object-path /org/freedesktop/Notifications \
    --method org.contrail.FakeDesktop.Reply "$id" 'On my way' > /dev/null
  sleep 1
  grep -q 'scenario: sent to 5 "On my way" reply_to=0' "$WORK/log.txt" || fail "the answer wasn't sent"
  grep -q "^close id=$id" "$desktop" || fail "the notification stayed after the chat was read"
  [[ $(bg) == *'window=0 '* ]] || fail "answering opened the window"
  # Without the text of messages; a tap opens the chat.
  c bg-open 2
  c settings 1
  c 'settings-set preview 0' 0.3
  c back 0.5
  c 'chat 0' 2
  c 'send /notify' 0.3
  c bg-close 3
  line=$(grep '^notify ' "$desktop" | tail -1)
  [[ $line == *'summary=Friend 5 body=You have a new message '* ]] || fail "the text is shown: $line"
  id=$(sed -n 's/^notify id=\([0-9]*\) .*/\1/p' <<< "$line")
  gdbus call --session --dest org.contrail.FakeDesktop --object-path /org/freedesktop/Notifications \
    --method org.contrail.FakeDesktop.Invoke "$id" default > /dev/null
  sleep 2
  [[ $(bg) == *'window=1 visible=1 '*' chat=5 '* ]] || fail "a tap didn't open the chat: $(bg)"
  # Started again without the window, so without the GPU's driver: the same process, a notification from before taken
  # over (gone in the new start, it is closed), the window back on the same chat.
  c 'chat 0' 2
  chat=$(bg | sed -n 's/.* chat=\([-0-9]*\) .*/\1/p')
  c 'send /notify' 0.3
  c bg-close 3
  line=$(grep '^notify ' "$desktop" | tail -1)
  id=$(sed -n 's/^notify id=\([0-9]*\) .*/\1/p' <<< "$line")
  line=$(bg)
  [[ $line == *'window=0 '*' gpu=1 restart=ready' ]] || fail "not ready to start again: $line"
  c bg-restart 0
  for _ in $(seq 100); do grep -q 'background: started again without the window' "$WORK/log.txt" && break; sleep 0.1; done
  grep -q 'background: started again without the window' "$WORK/log.txt" || fail "it didn't start again: $(tail -3 "$WORK/log.txt")"
  kill -0 "$P" || fail "the process is gone"
  sleep 2
  line=$(bg)
  [[ $line == *'window=0 '*' gpu=0 restart=no-gpu' ]] || fail "started again with a window or the driver: $line"
  grep -q "^close id=$id" "$desktop" || fail "the notification from before wasn't taken over"
  c bg-open 3
  [[ $(bg) == *"window=1 visible=1 "*" chat=$chat gpu=1 "* ]] || fail "the chat didn't come back after the restart: $(bg)"
  # Turned off: nothing comes.
  c settings 1
  c 'settings-set preview 1' 0.3
  c 'settings-set notify 0' 0.3
  local before
  before=$(notes notify)
  c back 0.5
  c 'chat 0' 2
  c 'send /notify' 2.5
  (( $(notes notify) == before )) || fail "a notification came with them turned off"
  c settings 1
  c 'settings-set notify 1' 0.3
  c 'settings-set background 0' 1
  [[ $(bg) == *'window=1 visible=1 background=0 tray=none'* ]] || fail "the tray icon stayed: $(bg)"
  # The proxies: added through the dialog, used, checked, edited, removed, turned off and on.
  proxies() { asked 'proxy: use' proxy-state; }
  c settings 1
  c proxy 1
  [[ $(proxies) == *'proxy: use=0' ]] || fail "proxies before any was added: $(proxies)"
  c 'proxy-add socks5 good.example 1080 user secret' 0.5
  line=$(proxies)
  [[ $line == *'use=1 [0 SOCKS5 good.example:1080 enabled status="connecting…"]' ]] || fail "not used: $line"
  sleep 2
  [[ $(proxies) == *'[0 SOCKS5 good.example:1080 enabled status="online"]' ]] || fail "not connected: $(proxies)"
  c 'proxy-add mtproto down.example 443' 0.5
  grep -q 'proxy: dialog save=0' "$WORK/log.txt" || fail "an MTProto proxy without a secret can be saved"
  c 'proxy-add mtproto down.example 443 dd0123456789abcdef' 2.5
  line=$(proxies)
  [[ $line == *'[0 SOCKS5 good.example:1080 status="available (ping: 42 ms)"] [1 MTProto down.example:443 enabled status="online"]' ]] \
    || fail "two proxies: $line"
  c 'proxy-enable 0' 2.5
  [[ $(proxies) == *'enabled status="online"] [1 MTProto down.example:443 status="not available"]' ]] \
    || fail "the other one: $(proxies)"
  c 'proxy-edit 0 http good.example 8080' 1
  c 'proxy-remove 1' 1
  [[ $(proxies) == *'use=1 [0 HTTP good.example:8080 enabled status="'* ]] || fail "edited and removed: $(proxies)"
  [[ $(proxies) != *'[1 '* ]] || fail "not removed: $(proxies)"
  c 'proxy-use 0' 1
  [[ $(proxies) == *'use=0 [0 HTTP good.example:8080 status="available (ping: 42 ms)"]' ]] || fail "turned off: $(proxies)"
  c 'proxy-use 1' 2.5
  [[ $(proxies) == *'use=1 [0 HTTP good.example:8080 enabled status="online"]' ]] || fail "turned on again: $(proxies)"
  # A proxy link asks first.
  c 'proxy-link tg://socks?server=link.example&port=1081' 1
  [[ $(asked 'dialog:' dialog) == *'heading="Enable proxy" body="link.example:1081 (SOCKS5)"'* ]] \
    || fail "no question for a proxy link: $(asked 'dialog:' dialog)"
  c 'dialog-answer connect' 1
  c back 0.5
  c proxy 1.5
  [[ $(proxies) == *'[1 SOCKS5 link.example:1081 enabled status="'* ]] || fail "the link's proxy: $(proxies)"
  c back 0.5
  c back 0.5
  # Logging out asks first; then a new session starts, without "you were logged out".
  c settings-logout 0.5
  [[ $(asked 'dialog:' dialog) == *'heading="Are you sure you want to log out?"'* ]] || fail "no question before logging out"
  c 'dialog-answer logout' 3
  grep -q 'You were logged out' "$WORK/log.txt" && fail "logging out was taken for a lost session"
  c tree 0.5
  grep -q '"Friend 1"' <(sed -n '/tree$/,$p' "$WORK/log.txt" | tail -400) || fail "no chats after logging out"
  clean
  stop
  kill "$fake" 2>/dev/null || true
  echo "   ok"
}
section_background
# Section media-view: the photo viewer.
viewer() { asked 'viewer:' viewer-state; }
section_media_view_viewer() {
  echo "11. The photo viewer"
  CONTRAIL_SCENARIO_GALLERY=1 start 150
  c 'chat 42' 3
  c 'tap 20' 1.5
  local line
  line=$(viewer)
  # Decoded for the screen, not at its own 2560x1920; the older photo beside it is decoded too, for a swipe.
  [[ $line == *'open=1 message='*' shown=1/2 size=2560x1920 loading=0 '*' full=0 scale=1.000 '* ]] \
    || fail "the viewer didn't show the photo for the screen: $line"
  [[ $line != *'texture=2560x1920'* ]] || fail "the photo was decoded at its own size: $line"
  for _ in $(seq 10); do [[ $(viewer) == *' ready=2 '* ]] && break; sleep 0.3; done
  [[ $(viewer) == *' ready=2 '* ]] || fail "the neighbour wasn't decoded ahead: $(viewer)"
  c tree 0.5
  grep -q 'CRITICAL' "$WORK/log.txt" && fail "criticals in the log"
  # A pinch zooms around the middle, up to 6x and no further.
  c 'viewer-pinch 2' 1
  line=$(viewer)
  [[ $line == *'scale=2.000 '*'middle=0.5000,0.5000'* ]] || fail "the pinch: $line"
  # Zoomed in, the photo comes at its own size, without moving.
  [[ $line == *' full=1 '*'texture=2560x1920'* ]] || fail "zoomed in, still the screen's size: $line"
  c 'viewer-pinch 10' 0.3
  [[ $(viewer) == *'scale=6.000 '* ]] || fail "zoomed past 6x: $(viewer)"
  # A drag moves the zoomed photo, never past its edge.
  c 'viewer-pan 100 0' 0.3
  line=$(viewer)
  [[ $line != *'middle=0.5000,0.5000'* ]] || fail "the drag didn't move it: $line"
  c 'viewer-pan 100000 100000' 0.3
  [[ $(viewer) == *'photo=0.0,0.0 '* ]] || fail "dragged past the edge: $(viewer)"
  # A double tap goes back to the whole photo, another zooms in where it was.
  c 'viewer-double 100 100' 0.3
  [[ $(viewer) == *'scale=1.000 '* ]] || fail "a double tap on a zoomed photo: $(viewer)"
  c 'viewer-double 100 100' 0.3
  [[ $(viewer) == *'scale=2.500 '* ]] || fail "a double tap: $(viewer)"
  c 'viewer-double 100 100' 0.3
  # Ctrl+wheel: up zooms in, down out.
  c 'viewer-wheel -1' 0.3
  [[ $(viewer) == *'scale=1.150 '* ]] || fail "Ctrl+wheel: $(viewer)"
  c 'viewer-wheel 5' 0.3
  [[ $(viewer) == *'scale=1.000 '* ]] || fail "Ctrl+wheel out: $(viewer)"
  # Save copies the photo to Pictures.
  c viewer-save 1
  ls "$WORK"/pictures/photo_*.jpg > /dev/null 2>&1 || fail "Save in the viewer put nothing in Pictures"
  # A right swipe goes to the previous photo, skipping the hidden one. Left goes back.
  c 'viewer-swipe 100 10' 1
  [[ $(viewer) == *'open=1 message=17825792 '*'panels=1 gallery=3 video=0 '* ]] || fail "the previous picture: $(viewer)"
  c 'viewer-swipe 100 0' 0.5
  [[ $(viewer) == *'open=1 message=4194304 '*'video=1 '* ]] || fail "the video in the gallery: $(viewer)"
  if [[ -n ${CONTRAIL_SCENARIO_VIDEO_FILE:-} ]]; then
    for _ in $(seq 20); do
      [[ $(viewer) == *'video=1 playable=1 '* ]] && break
      sleep 0.4
    done
    c viewer-play 0.8
    [[ $(viewer) == *'video=1 playable=1 playing=1 '* ]] || fail "playing the video: $(viewer)"
  fi
  c viewer-next 0.5
  c 'viewer-swipe -100 0' 0.5
  [[ $(viewer) == *'open=1 message=20971520 '* ]] || fail "the newest picture: $(viewer)"
  c viewer-tap 0.3
  [[ $(viewer) == *'panels=0 '* ]] || fail "a tap left the controls up"
  c viewer-tap 0.3
  [[ $(viewer) == *'panels=1 '* ]] || fail "a tap didn't bring the controls back"
  # A finger's drag (03 §6): the photo follows and, let go, pages by distance (a quarter of the width) or speed
  # (24 lp at 500 lp/s), and only where there is a photo.
  c 'viewer-drag -120 0 400' 1
  [[ $(viewer) == *'open=1 message=20971520 '* ]] || fail "paged past the newest photo: $(viewer)"
  c 'viewer-drag 60 0 600' 1
  [[ $(viewer) == *'open=1 message=20971520 '* ]] || fail "a short slow drag paged: $(viewer)"
  c 'viewer-drag 40 0 60' 1
  [[ $(viewer) == *'open=1 message=17825792 '*'loading=0 '* ]] || fail "a flick didn't page: $(viewer)"
  c 'viewer-drag -120 0 400' 1
  [[ $(viewer) == *'open=1 message=20971520 '* ]] || fail "a drag didn't page back: $(viewer)"
  # Down or up: 120 lp or 24 lp at 700 lp/s dismiss; less springs back.
  c 'viewer-drag 0 60 600' 1
  [[ $(viewer) == *'open=1 '* ]] || fail "a short drag down closed the viewer"
  # Closed with a flick up, its textures go.
  c 'viewer-drag 0 -40 50' 1.5
  line=$(viewer)
  [[ $line == *'open=0 textures=0'* ]] || fail "the textures stayed after closing: $line"
  # A chat closed under the viewer takes it along.
  c 'tap 20' 1.5
  c back 1.5
  [[ $(viewer) == *'open=0 textures=0'* ]] || fail "the viewer stayed with its chat closed: $(viewer)"
  [[ $(asked 'current-chat:' current-chat) == *'chat=0 '* ]] || fail "the chat stayed open behind the viewer"
  grep -q 'CRITICAL' "$WORK/log.txt" && fail "criticals in the log"
  stop
  echo "   ok"
}
section_media_view_viewer

# Section media-view: the player. The sound goes nowhere (OpenAL's null output).
player() { asked 'player:' player-state; }
# Waits up to $2 seconds for the player's state to match $1.
player_until() {
  local line
  for _ in $(seq $(( ${2:-5} * 5 ))); do
    line=$(player)
    [[ $line == $1 ]] && return 0
    sleep 0.2
  done
  fail "the player never got to $1: $line"
}
position() { player | sed -n 's/.* position=\([0-9.]*\).*/\1/p'; }
# The app's threads, without GLib's shared pool: its idle threads come and go with any async call.
own_threads() { cat /proc/"$P"/task/*/comm | grep -vc '^pool-'; }
section_media_view_player() {
  echo "12. The player"
  export ALSOFT_DRIVERS=null
  start 150
  local threads line before after
  threads=$(own_threads)
  c 'chat 44' 3
  line=$(asked 'chat media:' 'media 2')
  [[ $line == *'document="0:03"'*'icon=media-playback-start-symbolic'* ]] || fail "a voice message before it plays: $line"
  # A voice message not downloaded yet: "Loading…", then it plays.
  c 'player-play 2' 0.3
  player_until '*status=loading message=2 *' 2
  player_until '*status=playing message=2 *thread=1*' 6
  grep -q 'scenario: content opened 2$' "$WORK/log.txt" || fail "the voice message wasn't marked as listened"
  line=$(asked 'chat media:' 'media 2')
  [[ $line == *'document="0:0'?' / 0:03"'*'icon=media-playback-pause-symbolic'* ]] || fail "a voice message playing: $line"
  # A pause keeps the place, a tap plays on from it.
  c player-pause 0.5
  before=$(position)
  sleep 0.6
  after=$(position)
  [[ $(player) == *'status=paused '* && $before == "$after" ]] || fail "the pause: $before then $after, $(player)"
  [[ $(asked 'chat media:' 'media 2') == *'icon=media-playback-start-symbolic'* ]] || fail "the icon of a paused one"
  c 'player-play 2' 0.8
  player_until '*status=playing message=2 *' 2
  # It ends, the next voice message plays, and nothing after it: the song isn't a voice message.
  player_until '*status=playing message=3 *' 6
  player_until '*status=stopped *thread=0*' 5
  [[ $(asked 'chat media:' 'media 2') == *'document="0:03"'*'bar=0 '* ]] || fail "the bar after the end"
  # A song downloaded slower than it plays waits for its data.
  c 'player-play 4' 0.3
  player_until '*status=playing message=4 *' 8
  player_until '*waiting=1*' 10
  line=$(asked 'chat media:' 'media 4')
  [[ $line == *'fill='*'Loading…'* || $line == *'Loading…'*'fill='* ]] || fail "waiting doesn't show: $line"
  # A seek far ahead asks for the download from there.
  c 'player-seek 0.9' 0.3
  player_until '*status=playing message=4 position=11.*' 8
  grep -q 'media file 4000003 asked from [1-9]' "$WORK/log.txt" || fail "the download wasn't moved for the seek"
  # The next song follows; a drag along its bar plays it from there.
  player_until '*status=playing message=5 *' 8
  c 'player-drag 0.5' 0.5
  line=$(player)
  [[ $line == *'status=playing message=5 position=2.'* || $line == *'status=playing message=5 position=3.'* ]] \
    || fail "the drag: $line"
  # The chat closed, the song plays on.
  c back 1
  [[ $(player) == *'status=playing message=5 '* ]] || fail "closing the chat stopped the song: $(player)"
  c 'chat 44' 2
  c player-stop 0.5
  [[ $(player) == *'status=stopped '*'thread=0'* ]] || fail "stopped: $(player)"
  (( $(own_threads) <= threads + 1 )) || fail "threads stayed: $threads before, $(own_threads) now"
  grep -q 'CRITICAL' "$WORK/log.txt" && fail "criticals in the log"
  stop
  unset ALSOFT_DRIVERS
  echo "   ok"
}
section_media_view_player

# Section media-view: recording a voice message. The microphone is the scenario's tone.
voice() { asked 'voice:' voice-state; }
section_media_view_recording() {
  echo "13. Recording a voice message"
  export ALSOFT_DRIVERS=null CONTRAIL_SCENARIO_MICROPHONE=1
  start 150
  local line sent
  c 'chat 44' 3
  [[ $(voice) == *'recording=0 '*'mic=1 bar=0 '* ]] || fail "the microphone with an empty field: $(voice)"
  c 'type Hello' 0.3
  [[ $(voice) == *'mic=0 '* ]] || fail "the microphone with a text: $(voice)"
  c 'type' 0.3
  [[ $(voice) == *'mic=1 '* ]] || fail "the microphone after the text went: $(voice)"
  # Held: the bar, the lock above; let go, it is sent.
  c voice-hold 1.6
  line=$(voice)
  [[ $line == *'recording=1 holding=1 locked=0 '*'bar=1 time=0:01'*' lock=1 active=1 '*'thread=1'* ]] \
    || fail "recording while held: $line"
  c 'voice-drag -60 -10' 0.3
  [[ $(voice) == *'recording=1 '*' hint=0.6'* ]] || fail "slide to cancel doesn't follow the finger: $(voice)"
  c voice-release 1
  line=$(voice)
  [[ $line == *'recording=0 '*'mic=1 bar=0 '*'active=0 '*'thread=0 sent=2s waveform=63'* ]] || fail "sent: $line"
  grep -q 'Scenario: voice message sent: duration=2 waveform=63 size=[1-9]' "$WORK/log.txt" || fail "nothing sent"
  # It is Ogg Opus that plays, as long as it was recorded.
  c 'player-play 7' 0.3
  player_until '*status=playing message=7 *length=1.[5-9]*' 5
  c player-stop 0.3
  # A tap only says to hold the button.
  c voice-hold 0.1
  c voice-release 0.5
  grep -q 'toast: Hold to record, release to send' "$WORK/log.txt" || fail "a touch tap didn't say to hold"
  # Slid left, it is deleted.
  c voice-hold 1.2
  c 'voice-drag -130 0' 0.5
  [[ $(voice) == *'recording=0 '*'bar=0 '*'active=0 '* ]] || fail "slid left: $(voice)"
  sent=$(grep -c 'Scenario: voice message sent' "$WORK/log.txt")
  (( sent == 1 )) || fail "$sent sent after deleting"
  # Slid up, it records on without the finger, with the chat closed too.
  c voice-hold 0.5
  c 'voice-drag 0 -100' 0.3
  [[ $(voice) == *'recording=1 holding=0 locked=1 '*'lock=0 '* ]] || fail "locked: $(voice)"
  c back 1.5
  [[ $(voice) == *'active=1 '* ]] || fail "closing the chat ended the recording: $(voice)"
  c 'chat 44' 2
  line=$(voice)
  [[ $line == *'recording=1 holding=0 locked=1 '*'bar=1 '*'active=1 '* ]] || fail "the chat opened again: $line"
  c voice-send 1
  grep -q 'Scenario: voice message sent: duration=[3-9]' "$WORK/log.txt" || fail "the locked one wasn't sent"
  # Another chat opened ends it.
  c voice-start 1
  c 'chat 0' 2
  [[ $(voice) == *'recording=0 '*'active=0 '* ]] || fail "another chat didn't end it: $(voice)"
  (( $(grep -c 'Scenario: voice message sent' "$WORK/log.txt") == 2 )) || fail "the one ended by another chat was sent"
  # It pauses what plays.
  c 'chat 44' 2
  c 'player-play 3' 0.3
  player_until '*status=playing message=3 *' 4
  c voice-start 0.5
  [[ $(player) == *'status=paused '* ]] || fail "the player plays on while recording: $(player)"
  c voice-delete 0.5
  grep -q 'CRITICAL' "$WORK/log.txt" && fail "criticals in the log"
  stop
  unset ALSOFT_DRIVERS CONTRAIL_SCENARIO_MICROPHONE
  echo "   ok"
}
section_media_view_recording

# Section media-send: files sent from the attach dialog and the clipboard.
attach() { asked 'attach state:' attach-state; }
sent() { grep -c 'Scenario: sent ' "$WORK/log.txt" || true; }
section_media_send_attach() {
  echo "14. Sending files"
  # 77: no display to run on, which under xvfb would mean xvfb broke.
  "$(dirname "$BIN")/paste-test" > /dev/null || fail "paste-test (exit $?)"
  start 150
  local F=$WORK/files line before
  mkdir -p "$F/folder"
  magick -size 3000x2000 xc:skyblue "$F/photo.png"
  magick -size 400x300 xc:orange "$F/small.jpg"
  ffmpeg -loglevel error -f lavfi -i testsrc=size=320x240:rate=10 -t 2 -pix_fmt yuv420p "$F/clip.mp4"
  printf 'notes\n' > "$F/notes.txt"
  : > "$F/empty.txt"
  head -c 2097152 /dev/urandom > "$F/big.bin"
  truncate -s 2100M "$F/huge.bin"  # Sparse: nothing is written.
  c 'chat 2' 3
  # Nothing that can be sent: the window says why, no dialog.
  c "attach-files $F/empty.txt|$F/folder" 1
  grep -q 'toast: File: empty.txt is empty' "$WORK/log.txt" || fail "an empty file wasn't refused"
  grep -q 'toast: File: folder is empty' "$WORK/log.txt" || fail "a folder wasn't refused"
  [[ $(attach) == *'no dialog'* ]] || fail "a dialog for nothing to send: $(attach)"
  c "attach-files $F/huge.bin" 1
  grep -q "toast: huge.bin: The document can't be sent, because it is larger than 2000 MB." "$WORK/log.txt" \
    || fail "a file too large wasn't refused"
  # Some refused: the dialog says why; a photo, a video and a file.
  c "attach-files $F/photo.png|$F/clip.mp4|$F/notes.txt|$F/empty.txt" 3
  line=$(attach)
  [[ $line == *'entries=3 ready=3 documents=0 documentsShown=1 group=1 groupShown=1 send=1 refused="File: empty.txt is empty and can'"'"'t be sent." title="3 files selected"'* ]] \
    || fail "the dialog: $line"
  grep -q 'attach entry: type=1 size=[0-9]* 2560x170[67] .*thumbnail=0 photo=1' "$WORK/log.txt" || fail "the photo wasn't made 2560 wide"
  grep -q 'attach entry: type=2 size=[0-9]* 320x240 duration=2 thumbnail=1' "$WORK/log.txt" || fail "the video's thumbnail"
  c 'attach-remove 2' 0.3
  [[ $(attach) == *'entries=2 '* ]] || fail "removing one: $(attach)"
  # An album of the photo and the video, the caption on the photo.
  before=$(sent)
  c 'attach-caption Hello' 0.3
  c attach-send 1
  [[ $(attach) == *'no dialog'* ]] || fail "the dialog stayed after Send: $(attach)"
  (( $(sent) == before + 2 )) || fail "$(( $(sent) - before )) sent instead of 2"
  grep -q 'Scenario: sent photo .*album=1 caption="Hello"' "$WORK/log.txt" || fail "the photo with the caption in an album"
  grep -q 'Scenario: sent video .*thumbnail=1 album=1 caption=""' "$WORK/log.txt" || fail "the video in the album"
  sleep 2
  [[ $(asked 'chat media:' 'media 0') == *'[photo] ['* ]] || fail "the album isn't one row: $(asked 'chat media:' 'media 0')"
  c 'menu 151' 1.5
  c 'menu-do edit' 0.3
  [[ $(asked 'attach field:' attach-field) == *'"Hello"' ]] || fail "the edit did not open the photo caption"
  c type 0.3
  [[ $(asked 'chat forward:' state) == *'sendable=1 '* ]] || fail "the empty caption cannot be saved"
  c send 1
  [[ $(state editing) == 0 ]] || fail "the caption edit did not finish"
  [[ $(asked 'chat forward:' state) != *'["Hello"]'* ]] || fail "the caption remained on the photo"
  # Only photos: "images", and as documents one album of files.
  c "attach-files $F/small.jpg|$F/photo.png" 3
  [[ $(attach) == *'title="2 images selected"'* ]] || fail "images: $(attach)"
  c 'attach-documents on' 0.3
  [[ $(attach) == *'documents=1 '*'title="2 files selected"'* ]] || fail "as documents: $(attach)"
  c attach-send 1
  grep -q 'Scenario: sent document name=small.jpg .*album=2' "$WORK/log.txt" || fail "as documents in an album"
  grep -q 'Scenario: sent document name=photo.png .*album=2' "$WORK/log.txt" || fail "the second document"
  # Twelve photos: albums of ten and two, in order.
  local list=
  for i in $(seq 12); do cp "$F/small.jpg" "$F/p$i.jpg"; list+="${list:+|}$F/p$i.jpg"; done
  c "attach-files $list" 4
  [[ $(attach) == *'entries=12 ready=12 '* ]] || fail "twelve: $(attach)"
  before=$(sent)
  c attach-send 1.5
  (( $(sent) == before + 12 )) || fail "$(( $(sent) - before )) of twelve sent"
  (( $(grep -c 'Scenario: sent photo .*album=3 ' "$WORK/log.txt") == 10 )) || fail "the first album isn't ten"
  (( $(grep -c 'Scenario: sent photo .*album=4 ' "$WORK/log.txt") == 2 )) || fail "the second album isn't two"
  # A caption too long: said, and the files stay.
  c "attach-files $F/notes.txt" 2
  c "attach-caption $(printf 'x%.0s' $(seq 1100))" 0.3
  c attach-send 1
  grep -q 'toast: You.ve reached the media caption limit. Please make the caption shorter by 76 characters.' "$WORK/log.txt" \
    || fail "the caption's limit"
  [[ $(attach) == *'entries=1 '* ]] || fail "the files went with a caption too long: $(attach)"
  c attach-cancel 1
  # A large file: its upload's progress, and a tap stops it.
  c "attach-files $F/big.bin" 2
  c attach-send 1.5
  line=$(asked 'chat media:' 'media 0')
  [[ $line == *'local=1 '*'document="'*' MB · '*'%"'*'progress='*'icon=process-stop-symbolic'* ]] || fail "the upload's progress: $line"
  c 'tap 0 0' 1
  grep -q 'Scenario: upload of file [0-9]* stopped at [1-9]' "$WORK/log.txt" || fail "the tap didn't stop the upload"
  [[ $(asked 'chat media:' 'media 0') != *'local=1 '* ]] || fail "the message stopped stays"
  # Pasted: a picture goes to the dialog, its text back to the field when it is cancelled; files; text stays text.
  c "attach-copy-image $F/small.jpg" 0.3
  c attach-paste 2
  # (The plural form is the language's: LANG=C has none of its own.)
  [[ $(attach) == *'entries=1 ready=1 '*'title="1 image'* ]] || fail "a pasted picture: $(attach)"
  c attach-cancel 1
  c "attach-copy-files $F/notes.txt|$F/clip.mp4" 0.3
  c attach-paste 3
  [[ $(attach) == *'entries=2 ready=2 '* ]] || fail "pasted files: $(attach)"
  c attach-cancel 1
  c 'attach-copy-text Pasted text' 0.3
  c attach-paste 1
  [[ $(asked 'attach field:' attach-field) == *'"Pasted text"'* ]] || fail "pasted text: $(asked 'attach field:' attach-field)"
  [[ $(attach) == *'no dialog'* ]] || fail "text opened the dialog"
  # Where no media may be sent the dialog doesn't open: the group with topics allows only text.
  c 'chat 40' 2
  c 'topic 2' 2
  c "attach-files $F/small.jpg" 1
  grep -q 'toast: Sorry, no way to send media here :(' "$WORK/log.txt" || fail "media weren't refused where forbidden"
  [[ $(attach) == *'no dialog'* ]] || fail "a dialog where media are forbidden: $(attach)"
  # Slow mode in Places: one message at a time, then the time left until the next.
  c 'chat 43' 3
  c "attach-files $F/small.jpg|$F/notes.txt" 3
  c attach-send 1
  grep -q "toast: Slow mode is enabled. You can't send more than one message at a time." "$WORK/log.txt" \
    || fail "two messages went in slow mode"
  [[ $(attach) == *'entries=2 '* ]] || fail "the dialog didn't stay for slow mode: $(attach)"
  c 'attach-remove 1' 0.3
  before=$(sent)
  c attach-send 1
  (( $(sent) == before + 1 )) || fail "the one photo wasn't sent in slow mode"
  c "attach-files $F/small.jpg" 2
  c attach-send 1
  grep -q 'toast: Slow Mode is active.' "$WORK/log.txt" || fail "slow mode didn't say to wait"
  grep -A1 'toast: Slow Mode is active.' "$WORK/log.txt" | grep -q 'next message in [23][0-9] seconds' \
    || fail "the time left: $(grep -A1 'toast: Slow Mode' "$WORK/log.txt")"
  c attach-cancel 1
  grep -q 'CRITICAL' "$WORK/log.txt" && fail "criticals in the log"
  stop
  echo "   ok"
}
section_media_send_attach
# Section links: invite links and tg://settings, as tdesktop's openLocalUrl() opened them for 0.3.1; a save that
# outlives its chat.
section_links() {
  echo "15. Invite links, saving after the chat is closed"
  start 60
  c 'link https://t.me/+places' 2
  [[ $(asked 'chat topic=' state) == *' id=-700'* ]] || fail "a joined chat's invite didn't open it"
  c 'link https://t.me/+hikers' 1
  local line
  line=$(asked 'invite:' 'dialog')
  grep -q 'invite: title="Hikers" body="7 members' "$WORK/log.txt" || fail "the invite: $(grep 'invite:' "$WORK/log.txt")"
  c 'dialog-answer join' 2
  grep -q 'Scenario: joined by https://t.me/+hikers' "$WORK/log.txt" || fail "Join didn't join"
  [[ $(asked 'chat topic=' state) == *' id=-600'* ]] || fail "the chat joined didn't open"
  c 'link https://t.me/+gone' 1
  grep -q 'toast: This invite link is invalid or has expired.' "$WORK/log.txt" || fail "an expired invite"
  c 'link tg://settings' 1.5
  [[ $(asked 'settings:' settings-state) == *'account="Vlad"'* ]] || fail "tg://settings didn't open the settings"
  # A file saved before it came: the chat is closed, the download goes on and the file is saved, as in 0.3.1.
  c 'chat 42' 3
  c 'menu 14' 1.5
  c 'menu-do save' 0.3
  c back 1
  sleep 4
  grep -q 'toast: Image was saved to your Downloads folder' "$WORK/log.txt" || fail "closing the chat forgot the save"
  [[ -f $WORK/downloads/report.pdf ]] || fail "no report.pdf in Downloads after closing the chat"
  ! grep -E 'CRITICAL|Gtk-WARNING' "$WORK/log.txt" | grep -vE "$NOT_OURS" | head -3 | grep . || fail "GTK complained"
  stop
  echo "   ok"
}
section_links
# Section calls: 1:1 signaling, audio/video controls and return from any chat; what a proxy does to a call.
section_calls() {
  echo "calls. Incoming and outgoing calls"
  start 120
  c settings 0.5
  c 'settings-set background 1' 0.5
  c close 0.5
  [[ $(asked 'bg: ' bg-state) == *'window=0 '* ]] || fail "the incoming call test needs a released window"
  c 'call-incoming' 0.5
  local line
  line=$(asked 'call-state:' call-state)
  [[ $line == *'active=1 incoming=1'* && $line == *'visible=1'* ]] || fail "no incoming call: $line"
  c 'call-accept' 1
  line=$(asked 'call-state:' call-state)
  [[ $line == *'stage=6 active=1 incoming=0'* && $line == *'emojis="😀 🍀 🚀 🐾"'* ]] || fail "not answered: $line"
  c 'call-mute' 0.2
  [[ $(asked 'call-state:' call-state) == *'muted=1'* ]] || fail "microphone not muted"
  c 'call-hide' 0.2
  c account-add 2
  [[ $(asked 'accounts: count=' accounts-state) == *'count=2 active=2 '* ]] || fail "the second account didn't open"
  [[ $(asked 'call-state:' call-state) == *'active=1'*'muted=1'*'visible=0'* ]] || fail "switching accounts interrupted the call"
  c 'account-switch 1' 1
  c bg-open 0.5
  c 'chat 0' 1
  [[ $(asked 'call-state:' call-state) == *'active=1'*'visible=0'* ]] || fail "navigation ended or showed the call"
  c close 0.3
  [[ $(asked 'call-state:' call-state) == *'active=1'* ]] || fail "closing the chat window ended the call"
  [[ $(asked 'bg: ' bg-state) == *'window=0 '* ]] || fail "the active call kept the chat window"
  c 'call-present' 0.2
  [[ $(asked 'call-state:' call-state) == *'visible=1'* ]] || fail "no return to the call"
  c 'call-reconnecting' 0.2
  [[ $(asked 'call-state:' call-state) == *'stage=7 active=1'* ]] || fail "no reconnecting state"
  c 'call-established' 0.2
  c 'call-near 1' 0.2
  [[ $(asked 'call-state:' call-state) == *'shield=1'* ]] || fail "no proximity shield"
  c 'call-near 0' 0.2
  c 'call-hangup' 0.3
  [[ $(asked 'call-state:' call-state) == *'active=0'*'visible=0 '*'shield=0'* ]] || fail "the call did not finish"
  c 'call-incoming-video' 0.3
  c 'call-accept' 1
  line=$(asked 'call-state:' call-state)
  [[ $line == *'remote=160 local=160'* ]] || fail "no video: $line"
  c 'call-switch-camera' 0.2
  [[ $(asked 'call-state:' call-state) == *'camera=scenario-back'* ]] || fail "camera did not switch"
  c 'call-camera' 0.2
  [[ $(asked 'call-state:' call-state) == *'camera= remote=160 local=0'* ]] || fail "camera did not stop"
  c 'call-camera' 0.3
  [[ $(asked 'call-state:' call-state) == *'local=160'* ]] || fail "camera did not start"
  c 'call-camera-failed' 0.2
  [[ $(asked 'call-state:' call-state) == *'active=1'*'camera= remote=160 local=0'* ]] || fail "failed camera did not stop"
  c 'call-camera' 0.3
  [[ $(asked 'call-state:' call-state) == *'local=160'* ]] || fail "camera did not retry after an error"
  c 'call-remote-video-off' 0.3
  [[ $(asked 'call-state:' call-state) == *'remote=0 local=160'* ]] || fail "remote video did not stop"
  c 'call-hangup' 0.2
  c 'call-start 1' 1.2
  [[ $(asked 'call-state:' call-state) == *'stage=6 active=1'* ]] || fail "outgoing call not connected"
  c 'call-busy' 0.2
  [[ $(asked 'call-state:' call-state) == *'stage=10 active=0'* ]] || fail "no busy state"
  c 'call-start 1' 1.2
  c 'call-failed' 0.2
  [[ $(asked 'call-state:' call-state) == *'stage=11 active=0'* ]] || fail "no failure state"
  c 'call-start 1' 1.2
  c 'call-privacy' 0.3
  grep -q 'because of their privacy settings' "$WORK/log.txt" || fail "no explanation of call privacy"
  c 'call-start 1' 1.2
  c 'call-rated' 0.3
  c 'call-rate 5' 0.3
  # No proxy carries a call (ChooseCallRoute): with one on, MTProto or SOCKS5, the window says so before anyone
  # answers and the media goes only through relays; with none, neither.
  media() { grep 'call-media: scenario' "$WORK/log.txt" | tail -1; }
  c 'call-start 1' 1.2
  [[ $(asked 'call-state:' call-state) == *'stage=6 '*'proxy-notice=0 '* ]] || fail "a proxy notice without a proxy"
  [[ $(media) == *'p2p=1' ]] || fail "no P2P without a proxy: $(media)"
  c 'call-hangup' 0.3
  c settings 1
  c proxy 1
  [[ $(asked 'proxy-calls:' proxy-state) == *'note=0' ]] || fail "the calls note without a proxy"
  c 'proxy-add mtproto mt.example 443 dd0123456789abcdef' 1
  [[ $(asked 'proxy: use' proxy-state) == *'use=1 [0 MTProto mt.example:443 enabled'* ]] || fail "the MTProto proxy isn't on"
  [[ $(asked 'proxy-calls:' proxy-state) == *'note=1' ]] || fail "no calls note under the MTProto proxy"
  c tree 0.5
  grep -q "Calls don't go through the proxy. Telegram's servers relay them" "$WORK/log.txt" \
    || fail "no calls note on the proxy page"
  ! grep -q 'Use proxy for calls' "$WORK/log.txt" || fail "a \"Use proxy for calls\" switch is back"
  c 'call-start 1' 0.3
  line=$(asked 'call-state:' call-state)
  [[ $line == *'stage=3 '*'proxy-notice=1 '* ]] || fail "no proxy notice while ringing: $line"
  sleep 1
  [[ $(asked 'call-state:' call-state) == *'stage=6 '*'proxy-notice=1 '* ]] || fail "no proxy notice once connected"
  [[ $(media) == *'p2p=0' ]] || fail "P2P with an MTProto proxy: $(media)"
  c 'call-hangup' 0.3
  c 'proxy-edit 0 socks5 socks.example 1080 user secret' 1
  [[ $(asked 'proxy: use' proxy-state) == *'use=1 [0 SOCKS5 socks.example:1080 enabled'* ]] || fail "the SOCKS5 proxy isn't on"
  [[ $(asked 'proxy-calls:' proxy-state) == *'note=1' ]] || fail "no calls note under the SOCKS5 proxy"
  c 'call-incoming' 0.5
  line=$(asked 'call-state:' call-state)
  [[ $line == *'incoming=1'*'proxy-notice=1 '* ]] || fail "no proxy notice before answering: $line"
  c 'call-accept' 1
  [[ $(media) == *'p2p=0' ]] || fail "P2P with a SOCKS5 proxy: $(media)"
  c 'call-hangup' 0.3
  c 'proxy-use 0' 1
  [[ $(asked 'proxy-calls:' proxy-state) == *'note=0' ]] || fail "the calls note with the proxy off"
  c 'call-start 1' 1.2
  [[ $(asked 'call-state:' call-state) == *'stage=6 '*'proxy-notice=0 '* ]] || fail "a proxy notice with the proxy off"
  [[ $(media) == *'p2p=1' ]] || fail "no P2P with the proxy off: $(media)"
  c 'call-hangup' 0.3
  ! grep -E 'CRITICAL|Gtk-WARNING' "$WORK/log.txt" | grep -vE "$NOT_OURS" | head -3 | grep . || fail "GTK complained during a call"
  stop
}
section_calls

# Section bots: the commands, the keyboards, the inline buttons, Start.
section_bots() {
  echo "16. Bots"
  start 150
  c 'chat 45' 3
  # Helper Bot: the menu with its three commands, the keyboard of its last message open.
  line=$(asked 'bot: bot=' bot-state)
  [[ $line == *'bot=3301 info=1 commands=3 menu=1 menuLabel="" start=0 '*'keyboard=1 open=1 rows=2 oneTime=0 '*'stack=field commands: ["/help — Show help"] ["/weather — Weather today"] ["/news — Latest news"] rows=["Weather" "News"|"Help"]' ]] \
    || fail "the bot's panel: $line"
  # The commands suggested while a "/" is typed.
  [[ $(asked 'bot suggestions:' 'bot-suggest /we') == *'shown=1 ["/weather — Weather today"]' ]] || fail "no suggestion for /we"
  [[ $(asked 'bot suggestions:' 'bot-suggest /') == *'shown=1 ["/help — Show help"] ["/weather'* ]] || fail "not every command for /"
  [[ $(asked 'bot suggestions:' 'bot-suggest hi') == *'shown=0' ]] || fail "suggestions without a /"
  c 'bot-suggest ' 0.3
  # The menu: a command tapped there is sent, and the bot answers.
  [[ $(asked 'bot menu:' bot-menu) == *'open=1 ["/help — Show help"]'* ]] || fail "the menu of commands"
  c 'bot-command 0' 1.5
  grep -q 'Scenario: sent to Helper Bot: "/help"' "$WORK/log.txt" || fail "the command wasn't sent from the menu"
  grep -q 'Helper Bot answers "Command /help received"' "$WORK/log.txt" || fail "the bot didn't answer"
  [[ $(state newest) == 5 ]] || fail "the answer isn't in the chat: $(state newest)"
  # The reply keyboard: a button sends its text; this bot takes the keyboard away then, and brings a one-time one
  # for /news, which closes once used and opens again with the toggle.
  c 'keyboard-tap 0 0' 1.5
  grep -q 'Scenario: sent to Helper Bot: "Weather"' "$WORK/log.txt" || fail "the keyboard's button didn't send"
  [[ $(asked 'bot: bot=' bot-state) == *'keyboard=0 open=0 rows=0 '* ]] || fail "the keyboard stayed: $(grep 'bot: bot=' "$WORK/log.txt" | tail -1)"
  c 'send /news' 1.5
  [[ $(asked 'bot: bot=' bot-state) == *'keyboard=1 open=1 rows=1 oneTime=1 '*'rows=["More" "Done"]' ]] \
    || fail "no one-time keyboard: $(grep 'bot: bot=' "$WORK/log.txt" | tail -1)"
  c 'keyboard-tap 0 1' 1.5
  grep -q 'Scenario: sent to Helper Bot: "Done"' "$WORK/log.txt" || fail "Done wasn't sent"
  [[ $(asked 'bot: bot=' bot-state) == *'keyboard=1 open=0 rows=1 '* ]] || fail "the one-time keyboard stayed open"
  c keyboard-toggle 0.5
  [[ $(asked 'bot: bot=' bot-state) == *'keyboard=1 open=1 rows=1 '* ]] || fail "the toggle didn't open the keyboard"
  # The inline keyboard of the welcome: five taps, the disabled button none.
  line=$(asked 'chat media:' 'media 1')
  [[ $line == *'taps=5 keyboard=["Open" "Hello"|"Copy" "Login"|"Alert" "Disabled"*]'* ]] || fail "the inline keyboard: $line"
  c 'tap 1 0' 0.5
  c 'dialog-answer open' 0.5
  grep -q 'open: https://example.org/bot' "$WORK/log.txt" || fail "the link button didn't open"
  c 'tap 1 1' 1
  grep -q 'Scenario: callback "hello" on 1' "$WORK/log.txt" || fail "no callback for Hello"
  grep -q 'toast: Hello back!' "$WORK/log.txt" || fail "the callback's answer isn't a toast"
  c 'tap 1 2' 0.5
  grep -q 'toast: Text copied to clipboard.' "$WORK/log.txt" || fail "Copy didn't copy"
  c 'tap 1 3' 1
  line=$(asked 'dialog:' dialog)
  [[ $line == *'body="Do you want to open https://example.org/login?'* ]] || fail "the login question: $line"
  [[ $(grep -A2 'dialog: heading' "$WORK/log.txt" | tail -3 | tr '\n' ' ') == *'Log in to example.org as Vlad" check="Allow Helper Bot to send me messages" checked=1'* ]] \
    || fail "the login question's details: $(grep -A2 'dialog: heading' "$WORK/log.txt" | tail -3 | tr '\n' ' ')"
  c 'dialog-answer open' 1
  grep -q 'Scenario: login url for button 7 allow=1' "$WORK/log.txt" || fail "the login url wasn't asked for"
  grep -q 'open: https://example.org/login?token=1' "$WORK/log.txt" || fail "the login link didn't open"
  c 'tap 1 4' 1
  [[ $(asked 'dialog:' dialog) == *'body="An alert from the bot"'* ]] || fail "the callback's alert"
  c 'dialog-answer ok' 0.5
  c back 1
  # A group's bots: Helper Bot's command with its name.
  c 'chat 43' 3
  [[ $(asked 'bot: bot=' bot-state) == *'bot=0 info=0 commands=1 menu=1 '*'commands: ["/help@helperbot — Show help"]'* ]] \
    || fail "the group's bot commands: $(grep 'bot: bot=' "$WORK/log.txt" | tail -1)"
  c back 1
  # Fresh Bot: nothing in the chat, blocked: Restart with the description; started, its keyboard comes.
  c 'chat 46' 3
  [[ $(asked 'bot: bot=' bot-state) == *'bot=3302 info=1 commands=3 menu=0 '*'start=1 startLabel="Restart" description=1 keyboard=0 '*'stack=bot-start'* ]] \
    || fail "Restart isn't shown: $(grep 'bot: bot=' "$WORK/log.txt" | tail -1)"
  c bot-start 1.5
  grep -q 'Scenario: Fresh Bot unblocked' "$WORK/log.txt" || fail "the bot wasn't unblocked"
  grep -q 'Scenario: Fresh Bot started ""' "$WORK/log.txt" || fail "the bot wasn't started"
  [[ $(asked 'bot: bot=' bot-state) == *'menu=1 '*'start=0 startLabel="Start" '*'keyboard=1 open=1 rows=2 '*'stack=field'* ]] \
    || fail "after Start: $(grep 'bot: bot=' "$WORK/log.txt" | tail -1)"
  [[ $(state messages) == 2 ]] || fail "the start and the answer aren't in the chat"
  c back 1
  # Widget Bot: who invited this account, the widget as its caption under a note, an on-chain offer for a gift.
  c 'chat 47' 3
  c tree 0.5
  tree=$(sed -n '/tree$/h; /tree$/!H; ${x;p}' "$WORK/log.txt")
  grep -q 'GtkLabel "Friend 2 invited you to this bot."' <<< "$tree" || fail "no line of the invitation"
  grep -q 'GtkLabel "You were offered 1.5 Grams for Plush Pepe #7."' <<< "$tree" || fail "no line of the offer"
  note=$(grep -n 'GtkLabel "Bot widget: open it in Telegram on another device"' <<< "$tree" | head -1 | cut -d: -f1)
  caption=$(grep -n 'GtkLabel "Weather in Berlin"' <<< "$tree" | head -1 | cut -d: -f1)
  [[ -n $note && -n $caption && $note -lt $caption ]] || fail "the widget: note=$note caption=$caption"
  ! grep -q 'Unsupported Message' <<< "$tree" || fail "a new kind of message is still unsupported"
  # Its newest, pinned, is a rich message: its text whole, with what looks like markup as written; the pinned bar, a
  # reply and the chat list show its first lines.
  grep -q 'See you next week.' <<< "$tree" || fail "the rich message's last paragraph"
  grep -q 'Rain on Friday, <b>sun</b> & wind after.' <<< "$tree" \
    || fail "the rich message: $(grep -m1 'Rain on' <<< "$tree")"
  first='Weekly forecast Rain on Friday, <b>sun</b> & wind after.'
  line=$(asked 'chat pinned:' pinned-state)
  [[ $line == *"text=\"$first"* ]] || fail "the pinned bar: $line"
  c reply 0.5
  line=$(asked 'chat forward:' state)
  [[ $line == *"text=\"$first"* ]] || fail "the reply: $line"
  c back 1
  c 'list-scroll bottom' 1
  c tree 0.5
  tree=$(sed -n '/tree$/h; /tree$/!H; ${x;p}' "$WORK/log.txt")
  grep -qF "\"$first" <<< "$tree" || fail "the chat list: $(grep -m1 'Weekly' <<< "$tree")"
  ! grep -E 'CRITICAL|Gtk-WARNING' "$WORK/log.txt" | grep -vE "$NOT_OURS" | head -3 | grep . || fail "GTK complained about bots"
  stop
}
section_bots

# Section accounts: several accounts in one process, the window on the active one.
section_accounts() {
  echo "17. Accounts"
  start 120
  accounts() { asked 'accounts: count=' accounts-state; }
  [[ $(accounts) == *'count=1 active=1 [1:"Vlad" ready=1 unread=10]' ]] || fail "one account at the start: $(accounts)"
  # Added: its client starts, and the window shows it (the scenario signs it in by itself).
  c account-add 2.5
  [[ $(accounts) == *'count=2 active=2 [1:"Vlad" ready=1 unread=10] [2:"Vlad 2" ready=1 unread=10]' ]] \
    || fail "the second account: $(accounts)"
  c tree 0.4
  grep -q 'GtkLabel "Vlad 2"' "$WORK/log.txt" || fail "the list header doesn't identify the account"
  c account-menu 0.4
  c tree 0.4
  grep -q 'GtkLabel "Vlad · 10 unread"' "$WORK/log.txt" || fail "the menu doesn't show the other account's unread count"
  c back 0.4
  c 'chat 42' 2
  [[ $(asked 'chat topic=' state) == *' id=-600'* ]] || fail "the second account's chats don't open: $(asked 'chat topic=' state)"
  c back 1
  # The settings list both, the shown one marked; a tap on the other shows it, with the first one's own chats.
  c settings 1.5
  line=$(asked 'settings:' settings-state)
  [[ $line == *'account="Vlad 2" phone=15550001001 accounts=[1:"Vlad";2:"Vlad 2"*] add=1' ]] || fail "the accounts in the settings: $line"
  c 'settings-account 1' 2.5
  [[ $(accounts) == *'count=2 active=1 '* ]] || fail "the switch from the settings: $(accounts)"
  c settings 1.5
  [[ $(asked 'settings:' settings-state) == *'account="Vlad" phone=15550001000 accounts=[1:"Vlad"*;2:"Vlad 2"] add=1' ]] \
    || fail "the settings after the switch: $(asked 'settings:' settings-state)"
  # A third account: its login comes, with Cancel under the phone number; given up, the first one is back.
  c 'settings-account add' 2
  [[ $(accounts) == *'count=3 active=3 '*'[3:"" ready=0 unread=0]' ]] || fail "the third account's login: $(accounts)"
  c tree 0.5
  grep -q 'GtkButton "Cancel"' "$WORK/log.txt" || fail "no Cancel under the phone number"
  c 'login cancel' 2
  [[ $(accounts) == *'count=2 active=1 [1:"Vlad" ready=1 unread=10] [2:"Vlad 2" ready=1 unread=10]' ]] \
    || fail "after the sign-in given up: $(accounts)"
  grep -q 'accounts: slot 3 closed, 2 left' "$WORK/log.txt" || fail "the third slot stayed"
  state_file=$(find "$WORK/data" -name contrail-state.ini | head -1)
  [[ -n $state_file ]] || fail "no state file"
  grep -q '^slots=1;2;$' "$state_file" || fail "the slots in the state file: $(grep slots "$state_file")"
  grep -q '^active=1$' "$state_file" || fail "the active slot in the state file: $(grep active "$state_file")"
  grep -q '^name-2=Vlad 2$' "$state_file" || fail "the second account's name isn't cached"
  # A new account signs in through the phone number, as the scenario has it from the third client on.
  c account-add 2
  c 'login phone +15550001003' 2.5
  grep -q 'Scenario: phone number +15550001003' "$WORK/log.txt" || fail "the phone number wasn't sent"
  [[ $(accounts) == *'count=3 active=3 '*'[3:"Vlad 4" ready=1 unread=10]' ]] || fail "the account signed in: $(accounts)"
  # Logging out of the shown account: its slot goes, the one before it comes back.
  c settings 1.5
  c settings-logout 1
  c 'dialog-answer logout' 1.5
  [[ $(accounts) == *'count=2 active=1 [1:"Vlad" ready=1 unread=10] [2:"Vlad 2" ready=1 unread=10]' ]] \
    || fail "after logging out of the third: $(accounts)"
  grep -q 'toast: Logged out. Now: Vlad$' "$WORK/log.txt" || fail "no word of the account shown after the logout"
  grep -q '^slots=1;2;$' "$state_file" || fail "the slots after a logout: $(grep slots "$state_file")"
  c account-logout 1.5
  c 'account-logout' 1.5
  # The last account logged out: a new client in its slot asks to sign in.
  [[ $(accounts) == *'count=1 active=2 [2:"" ready=0 unread=0]' ]] || fail "the last account logged out: $(accounts)"
  c tree 0.5
  grep -q 'GtkLabel "Phone Number"\|GtkLabel "Your Phone Number"' "$WORK/log.txt" || fail "no login after the last logout"
  c 'login phone +15550001004' 2
  for slot in 1 3 4 5; do
    c account-add 1
    c "login phone +1555000101$slot" 1.5
  done
  [[ $(accounts) == *'count=5 active=5 '*'ready=1 unread=10]' ]] || fail "five accounts were not signed in: $(accounts)"
  [[ $(asked 'accounts: add=' account-add) == *'add=0' ]] || fail "a sixth account was allowed"
  grep -q 'toast: No more accounts can be added' "$WORK/log.txt" || fail "the sixth account refused without a word"
  grep -q '^slots=1;2;3;4;5;$' "$state_file" || fail "five account slots were not saved"
  ! grep -E 'CRITICAL|Gtk-WARNING' "$WORK/log.txt" | grep -vE "$NOT_OURS" | head -3 | grep . || fail "GTK complained about accounts"
  stop
}
section_accounts

# A sign-in left for another account: another add is refused with a word, and the switch gives the sign-in up.
section_accounts_left() {
  echo "17d. A sign-in left for another account"
  start 120
  accounts() { asked 'accounts: count=' accounts-state; }
  c account-add 3
  c account-add 2
  [[ $(accounts) == *'count=3 active=3 '*'[3:"" ready=0 unread=0]' ]] || fail "the third account's login: $(accounts)"
  c account-add 1
  grep -q 'toast: Finish signing in first' "$WORK/log.txt" || fail "an add during a sign-in said nothing"
  c 'account-switch 1' 2
  [[ $(accounts) == *'count=2 active=1 [1:"Vlad" ready=1 unread=10] [2:"Vlad 2" ready=1 unread=10]' ]] \
    || fail "the sign-in left for another account stayed in the menu: $(accounts)"
  stop
  echo "   ok"
}
section_accounts_left

# Section login proxy: the proxies on the login, before any account is signed in, and for an account added.
section_login_proxy() {
  echo "17e. Proxies on the login"
  local line
  login() { asked 'login: ' 'login state'; }
  proxies() { asked 'proxy: ' proxy-state; }
  accounts() { asked 'accounts: count=' accounts-state; }
  # A first start: the login, a finger-sized proxy button in its header.
  CONTRAIL_SCENARIO_SIGNED_OUT=1 start 120
  line=$(login)
  [[ $line == *'page=phone '*'connection="" proxy-button='[4-9][0-9]x[4-9][0-9]' '* ]] || fail "the login: $line"
  c 'login type +15550001009' 0.3
  c proxy 1
  [[ $(login) == *'page=proxy phone="+15550001009"'* ]] || fail "the proxies over the login: $(login)"
  [[ $(proxies) == *'proxy: use=0' ]] || fail "proxies on a first start: $(proxies)"
  # Added and used: the login says it connects through it, then that it is connected.
  c 'proxy-add socks5 good.example 1080 user secret' 0.5
  [[ $(login) == *'connection="Connecting through proxy..."'* ]] || fail "connecting through the proxy: $(login)"
  [[ $(proxies) == *'use=1 [0 SOCKS5 good.example:1080 enabled status="connecting…"]' ]] || fail "not used: $(proxies)"
  sleep 2
  [[ $(proxies) == *'[0 SOCKS5 good.example:1080 enabled status="online"]' ]] || fail "not connected: $(proxies)"
  [[ $(login) == *'connection=""'* ]] || fail "still connecting: $(login)"
  # Another one, checked when the first is used again; removed; all turned off and on.
  c 'proxy-add socks5 down.example 1080' 2.5
  c 'proxy-enable 0' 2.5
  line=$(proxies)
  [[ $line == *'[0 SOCKS5 good.example:1080 enabled status="online"] [1 SOCKS5 down.example:1080 status="not available"]' ]] \
    || fail "two proxies on the login: $line"
  c 'proxy-remove 1' 1
  c 'proxy-use 0' 0.3
  [[ $(login) == *'connection="Connecting..."'* ]] || fail "connecting without a proxy: $(login)"
  sleep 1.5
  [[ $(proxies) == *'use=0 [0 SOCKS5 good.example:1080 status="available (ping: 42 ms)"]' ]] || fail "turned off: $(proxies)"
  c 'proxy-use 1' 2.5
  # Back, as a swipe: the phone number as it was typed.
  c back 1
  [[ $(login) == *'page=phone phone="+15550001009"'* ]] || fail "back from the proxies: $(login)"
  # A proxy's link given to the program while signing in is asked about at once, not after the sign-in.
  gdbus call --session --dest io.github.x_vlad_x.Contrail.Devel --object-path /io/github/x_vlad_x/Contrail/Devel \
    --method org.gtk.Application.Open "['tg://socks?server=link.example&port=1081']" '' '{}' > /dev/null
  sleep 1
  [[ $(asked 'dialog:' dialog) == *'heading="Enable proxy" body="link.example:1081 (SOCKS5)"'* ]] \
    || fail "no question for a proxy link on the login: $(asked 'dialog:' dialog)"
  c 'dialog-answer connect' 1
  c proxy 1
  [[ $(proxies) == *'use=1 [0 SOCKS5 good.example:1080 status="'*'"] [1 SOCKS5 link.example:1081 enabled status="'* ]] \
    || fail "the link's proxy on the login: $(proxies)"
  # A server and a user with "<", ">", "&" in them: shown as they are, not read as markup.
  c 'proxy-add socks5 <b>x</b>&<y> 1080 <i>u</i> p&w' 1
  c tree 1
  awk '/^\*\* Message: .*: tree$/ { n = NR } { line[NR] = $0 } END { for (i = n; i <= NR; ++i) print line[i] }' \
    "$WORK/log.txt" | grep -qF 'GtkLabel "<b>x</b>&<y>:1080"' || fail "the proxy's server not shown as it is"
  c 'proxy-remove 2' 1
  c 'proxy-enable 1' 1
  [[ $(proxies) == *'use=1 [0 SOCKS5 good.example:1080 status="'*'"] [1 SOCKS5 link.example:1081 enabled status="'* ]] \
    || fail "after the proxy with markup in it: $(proxies)"
  c back 1
  # Signed in: the settings show the same proxies.
  c 'login phone +15550001009' 2.5
  [[ $(accounts) == *'count=1 active=1 [1:"Vlad" ready=1 '* ]] || fail "not signed in: $(accounts)"
  c settings 1.5
  c proxy 1.5
  [[ $(proxies) == *'use=1 [0 SOCKS5 good.example:1080 status="'*'"] [1 SOCKS5 link.example:1081 enabled status="online"]' ]] \
    || fail "the login's proxies in the settings: $(proxies)"
  c back 0.5
  c back 0.5
  # An account added: its login starts with the proxies of this one, then has its own.
  c account-add 2.5
  [[ $(accounts) == *'count=2 active=2 '*'[2:"" ready=0 unread=0]' ]] || fail "the second account's login: $(accounts)"
  c proxy 1
  [[ $(proxies) == *'use=1 [0 SOCKS5 good.example:1080 status="'*'"] [1 SOCKS5 link.example:1081 enabled status="'* ]] \
    || fail "the proxies weren't copied to the account added: $(proxies)"
  c 'proxy-add http added.example 8080' 1
  c 'proxy-remove 0' 1
  [[ $(proxies) == *'use=1 [0 SOCKS5 link.example:1081 status="'*'"] [1 HTTP added.example:8080 enabled status="'* ]] \
    || fail "the account added's own proxies: $(proxies)"
  # Given up with its proxies open: the first account is back, with its own list.
  c 'login cancel' 2
  [[ $(accounts) == *'count=1 active=1 [1:"Vlad" ready=1 '* ]] || fail "after the sign-in given up: $(accounts)"
  [[ $(proxies) == *'proxy: closed'* ]] || fail "the login's proxies stayed: $(proxies)"
  c settings 1.5
  c proxy 1.5
  line=$(proxies)
  [[ $line == *'[0 SOCKS5 good.example:1080 status="'*'"] [1 SOCKS5 link.example:1081 enabled status="'* && $line != *added.example* ]] \
    || fail "the first account's proxies after the sign-in given up: $line"
  ! grep -E 'CRITICAL|Gtk-WARNING' "$WORK/log.txt" | grep -vE "$NOT_OURS" | head -3 | grep . || fail "GTK complained about the login's proxies"
  stop
  # Each page of a sign-in has the proxy button, and Back from the proxies returns to that page.
  CONTRAIL_SCENARIO_SIGNED_OUT=steps start 120
  c 'login phone +15550001009' 1.5
  for page in code password name; do
    line=$(login)
    [[ $line == *"page=$page "*' proxy-button='[4-9][0-9]x[4-9][0-9]' '* ]] || fail "the $page page: $line"
    c proxy 1
    [[ $(login) == *'page=proxy '* ]] || fail "the proxies over the $page page: $(login)"
    c back 1
    [[ $(login) == *"page=$page "* ]] || fail "back from the proxies to the $page page: $(login)"
    case $page in
      code) c 'login code 12345' 1.5 ;;
      password) c 'login password secret' 1.5 ;;
      name) c 'login name Test User' 2.5 ;;
    esac
  done
  [[ $(accounts) == *'count=1 active=1 '*' ready=1 '* ]] || fail "not signed in after each page: $(accounts)"
  ! grep -E 'CRITICAL|Gtk-WARNING' "$WORK/log.txt" | grep -vE "$NOT_OURS" | head -3 | grep . || fail "GTK complained on the sign-in's pages"
  stop
  echo "   ok"
}
section_login_proxy

# The same chat IDs can exist in two stores. A response started on A must never navigate in B.
section_account_actions() {
  echo "17a. Account-scoped link and contact actions"
  start 120
  c account-add 1
  c 'account-switch 1' 1
  c 'delay-links 850' 0
  c 'link https://t.me/+places' 0
  c 'account-switch 2' 1.2
  [[ $(asked 'current-chat:' current-chat) == *'chat=0 '* ]] || fail "an invite opened in the other account"
  grep -q 'toast: Canceled: the account changed' "$WORK/log.txt" || fail "no reason for the canceled link"
  c 'account-switch 1' 0.6
  c 'link https://t.me/+hikers' 1
  c 'account-switch 2' 0
  c 'account-switch 1' 1
  [[ $(asked 'dialog:' dialog) == *'dialog: none' ]] || fail "an invite appeared after a rapid round trip"
  c 'delay-links 0' 0
  c 'link https://t.me/+hikers' 0.5
  [[ $(asked 'dialog:' dialog) == *'heading="Hikers"'* ]] || fail "the invite confirmation never appeared"
  c 'account-switch 2' 0.5
  c 'dialog-answer join' 0
  ! grep -q 'Scenario: joined by' "$WORK/log.txt" || fail "a closed confirmation joined the invite"
  c 'account-switch 1' 0.5
  c contacts 0.5
  c 'delay-links 850' 0
  c 'contacts-open 0' 0
  c 'account-switch 2' 1.1
  [[ $(asked 'current-chat:' current-chat) == *'chat=0 '* ]] || fail "a contact opened in the other account"
  [[ $(grep -c 'toast: Canceled: the account changed' "$WORK/log.txt") -ge 3 ]] ||
    fail "no reason for the canceled contact or round trip"
  stop
  echo "   ok"
}
section_account_actions

section_account_recording() {
  echo "17b. Account switches during a voice recording"
  export ALSOFT_DRIVERS=null CONTRAIL_SCENARIO_MICROPHONE=1
  start 120
  c account-add 1
  c 'account-switch 1' 1
  c 'chat 0' 1
  c voice-start 0.6
  [[ $(asked 'voice:' voice-state) == *'active=1 '* ]] || fail "the scenario recording did not start"
  c 'account-switch 2' 0.5
  [[ $(asked 'dialog:' dialog) == *'heading="Discard voice message?"'* ]] || fail "no warning on switch"
  c 'account-notification 2 5' 0.2
  c 'dialog-answer cancel' 0.4
  [[ $(asked 'accounts: count=' accounts-state) == *'active=1 '* ]] || fail "cancel switched the account"
  [[ $(asked 'voice:' voice-state) == *'active=1 '* ]] || fail "cancel lost the recording"
  c settings 0.5
  c 'settings-account 2' 0.5
  [[ $(asked 'dialog:' dialog) == *'heading="Discard voice message?"'* ]] || fail "no warning from Settings"
  c 'dialog-answer cancel' 0.4
  c 'account-notification 2 5' 0.5
  [[ $(asked 'dialog:' dialog) == *'heading="Discard voice message?"'* ]] || fail "no warning from notification"
  c 'dialog-answer discard' 1
  [[ $(asked 'accounts: count=' accounts-state) == *'active=2 '* ]] || fail "discard did not switch accounts"
  [[ $(asked 'current-chat:' current-chat) == *'chat=5 '* ]] || fail "the notification chat did not open on B"
  [[ $(asked 'voice:' voice-state) == *'active=0 '* ]] || fail "the other account shows a recording"
  ! grep -q 'Scenario: voice message sent' "$WORK/log.txt" || fail "discard sent the recording"
  stop
  unset ALSOFT_DRIVERS CONTRAIL_SCENARIO_MICROPHONE
  echo "   ok"
}
section_account_recording

# Errors of what the user did that nothing else answers (#39): a toast in the language pack's words, once for the same
# error in a row, with the account's name when another one is shown; a send that fails isn't left as being sent.
section_request_errors() {
  echo "17g. Failed sends and requests told as toasts"
  start 120
  told() { grep -cF "toast: $1" "$WORK/log.txt" || true; }
  local flood='Too many tries. Please try again later.'
  c 'chat 0' 3
  local messages
  messages=$(state messages)
  # Refused at once: no message is left behind, the toast says why, and the same again in a row says it once.
  c 'send /reject FLOOD_WAIT_30' 1
  (( $(told "$flood (30 seconds)") == 1 )) || fail "no toast for a refused send: $(grep 'toast:' "$WORK/log.txt" | tail -1)"
  (( $(state messages) == messages )) || fail "a refused send left a message"
  c 'send /reject FLOOD_WAIT_30' 1
  (( $(told "$flood (30 seconds)") == 1 )) || fail "the same error twice in a row, two toasts"
  c 'send /reject CHAT_WRITE_FORBIDDEN' 1
  (( $(told 'CHAT_WRITE_FORBIDDEN') == 1 )) || fail "no toast with TDLib's message"
  # Failed later: shown as failed, not as being sent, and told.
  c 'send /flood flooded message' 2.5
  local line
  line=$(asked 'chat media:' 'media 0')
  [[ $line == *'local=1 failed=1 '*'status=dialog-error-symbolic'* ]] || fail "the flooded send: $line"
  (( $(told "$flood (3 minutes)") == 1 )) || fail "no toast for the flood: $(grep 'toast:' "$WORK/log.txt" | tail -1)"
  c 'send /fail broken message' 1
  [[ $(asked 'chat media:' 'media 0') == *'local=1 failed=1 '* ]] || fail "the failed send"
  (( $(told 'Scenario: not sent') == 1 )) || fail "no toast for the failed send"
  # Another account shown when the error comes: the toast says whose it is, and the message waits there as failed.
  c account-add 2.5
  c 'account-switch 1' 1.5
  c 'chat 0' 3
  c 'send /flood sent before the switch' 0.2
  c 'account-switch 2' 2.5
  (( $(told "Vlad: $flood (3 minutes)") == 1 )) || fail "no account in the toast: $(grep 'toast:' "$WORK/log.txt" | tail -1)"
  c 'account-switch 1' 1.5
  c 'chat 0' 3
  line=$(asked 'chat media:' 'media 0')
  [[ $line == *'local=1 failed=1 '*'status=dialog-error-symbolic'* ]] || fail "after the switch: $line"
  stop
  echo "   ok"
}
section_request_errors

# OpenAL stuck in its first setup, as OpenAL Soft's PipeWire probe in the Flatpak on FuriOS (#29): the sound threads
# hang in tests/openal-hang.c, and an OpenAL call on the main thread aborts the program.
section_audio_stuck() {
  echo "17f. Sound stuck in OpenAL's first setup"
  local shim used missing
  shim=$(dirname "$BIN")/libopenal-hang.so
  [[ -f $shim ]] || fail "no $shim"
  used=$(nm -D --undefined-only "$BIN" | awk '{print $NF}' | sed 's/@.*//' | grep -E '^alc?[A-Z]' | sort -u || true)
  [[ $used == *alcOpenDevice* ]] || fail "the program doesn't take OpenAL from a shared library"
  missing=$(comm -23 <(echo "$used") <(nm -D --defined-only "$shim" | awk '{print $NF}' | sort -u))
  [[ -z $missing ]] || fail "tests/openal-hang.c lacks: $missing"
  PRELOAD=$shim start 150
  # A debug command, answered within a second: a thread stuck in OpenAL is waited for 250 ms at most.
  answered() {
    local began=${EPOCHREALTIME/[.,]/} took
    gdbus call --timeout 3 --session --dest io.github.x_vlad_x.Contrail.Devel \
      --object-path /io/github/x_vlad_x/Contrail/Devel --method org.gtk.Actions.Activate debug "[<'$1'>]" '{}' \
      > /dev/null || fail "the interface froze at '$1' after '$2': $(grep -m1 'openal-hang:' "$WORK/log.txt")"
    took=$(( (${EPOCHREALTIME/[.,]/} - began) / 1000 ))
    (( took < 1000 )) || fail "the interface was held $took ms by '$1' after '$2'"
  }
  # A step, and what it left for later doesn't hold the interface either.
  step() {
    answered "$1" "$1"
    sleep "${2:-0.5}"
    answered accounts-state "$1"
  }
  step 'chat 44' 3
  step 'player-play 2' 2
  [[ $(player) == *'status=loading message=2 '* ]] || fail "a voice message whose sound never starts: $(player)"
  # Accounts switched while the player hangs, also right as it starts.
  step account-add 2.5
  step 'account-switch 1' 1
  step 'chat 44' 2
  step 'player-play 2' 0.1
  step 'account-switch 2' 1
  step 'account-switch 1' 1
  # A recording whose microphone never opens: sent, then given up.
  step 'chat 44' 2
  step voice-hold 1
  [[ $(asked 'voice:' voice-state) == *'recording=1 '*'thread=1'* ]] || fail "no recording: $(asked 'voice:' voice-state)"
  step voice-release 0.5
  step voice-hold 1
  step 'voice-drag -130 0' 0.5
  # Call tones (in a build with calls) and a switch while they hang.
  step 'call-tone incoming' 0.5
  step 'account-switch 2' 1
  step 'call-tone stop' 0.3
  kill -0 "$P" 2>/dev/null || fail "it exited: $(tail -3 "$WORK/log.txt")"
  grep -q "A sound thread didn't stop" "$WORK/log.txt" || fail "no sound thread was stuck: the stand-in wasn't used"
  ! grep -E 'CRITICAL|Gtk-WARNING' "$WORK/log.txt" | grep -vE "$NOT_OURS" | head -3 | grep . || fail "GTK complained"
  stop
  echo "   ok"
}
section_audio_stuck

section_account_restore() {
  echo "17c. Restore the account's open chat and drafts"
  start 400
  c account-add 1
  c 'account-switch 1' 1
  c 'chat 1' 1
  c forward 0.4
  c 'forward-pick 1' 1
  [[ $(asked 'chat forward:' state) == *'waiting=1 names=1 bar=1 '* ]] || fail "the forward draft was not created"
  c 'scroll -1000' 0.6
  c 'type account A draft' 0.1
  local before after
  before=$(asked 'bg:' bg-state)
  convert -size 40x40 xc:red "$WORK/account-image.png"
  c "attach-files $WORK/account-image.png" 0.5
  c 'attach-caption account A caption' 0.2
  c 'attach-documents on' 0.2
  c 'account-switch 2' 0.6
  [[ $(asked 'current-chat:' current-chat) == *'chat=0 '* ]] || fail "B inherited A's chat"
  c 'chat 1' 0.7
  c 'type account B draft' 0.1
  c 'account-switch 1' 1.2
  [[ $(asked 'current-chat:' current-chat) == *'chat=1 '* ]] || fail "A's chat did not reopen"
  after=$(asked 'bg:' bg-state)
  [[ ${before#* place=} == "${after#* place=}" ]] || fail "A's anchor moved ($before → $after)"
  [[ $(asked 'chat forward:' state) == *'waiting=1 names=1 bar=1 '* ]] || fail "A's forward draft vanished"
  [[ $(asked 'attach state:' attach-state) == *'entries=1 ready=1 documents=1'* ]] || fail "A's attachment draft vanished"
  [[ $(asked 'attach caption:' attach-state) == *'account A caption'* ]] || fail "A's caption vanished"
  c attach-cancel 0.4
  [[ $(asked 'attach field:' attach-field) == *'account A draft'* ]] || fail "A's composer draft vanished"
  c 'account-switch 2' 1.2
  [[ $(asked 'current-chat:' current-chat) == *'chat=2 '* ]] || fail "B's chat did not reopen"
  [[ $(asked 'attach field:' attach-field) == *'account B draft'* ]] || fail "B's composer draft vanished"
  stop
  echo "   ok"
}
section_account_restore

section_touch() {
  echo "18. Touch actions"
  start 150
  local sheet
  c 'list-touch-menu 0' 0.5
  sheet=$(asked 'touch menu:' touch-menu-state)
  [[ $sheet == *'open=1'*'[Archive]'* ]] || fail "chat actions in a bottom sheet: $sheet"
  c touch-menu-close 0.4
  c 'list-swipe 0 -18 80' 0.5
  c 'list-touch-menu 0' 0.5
  [[ $(asked 'touch menu:' touch-menu-state) == *'[Archive]'* ]] || fail "vertical scrolling archived the chat"
  c touch-menu-close 0.4
  c 'list-swipe 0 120 12' 0.5
  c 'list-touch-menu 0' 0.5
  [[ $(asked 'touch menu:' touch-menu-state) == *'[Mark as read]'* ]] || fail "swiping right didn't mark the chat unread"
  c touch-menu-close 0.4
  c 'list-swipe 0 -120 12' 0.7
  grep -q 'toast: Chat archived' "$WORK/log.txt" || fail "swiping left didn't archive"
  c 'chat 1' 2
  c 'message-swipe 0 12 110' 0.4
  [[ $(state replyTo) == 0 ]] || fail "a vertical gesture started a reply"
  c 'message-swipe 0 32 9' 0.4
  [[ $(state replyTo) == 0 ]] || fail "a short gesture started a reply"
  c 'message-swipe 0 -110 15' 0.4
  [[ $(state replyTo) == 150 ]] || fail "the left swipe didn't reply"
  c 'message-swipe 149 110 15' 0.4
  [[ $(state replyTo) == 150 ]] || fail "the back direction changed the reply"
  c 'message-touch-menu 0' 0.8
  sheet=$(asked 'touch menu:' touch-menu-state)
  [[ $sheet == *'open=1 [Reply]'* ]] || fail "message actions in a bottom sheet: $sheet"
  c 'touch-menu-pick 0' 0.6
  [[ $(asked 'touch menu:' touch-menu-state) == *'open=0'* ]] || fail "the sheet stayed after Reply"
  [[ $(state replyTo) == 150 ]] || fail "Reply from the sheet didn't open the composer"
  ! grep -E 'CRITICAL|Gtk-WARNING' "$WORK/log.txt" | grep -vE "$NOT_OURS" | head -3 | grep . || fail "GTK complained about touch actions"
  stop
}
section_touch

# Section avatars: the chat list's pictures. Decoded on the main thread within 2 ms of every 16, the rest on a thread.
section_avatars() {
  echo "19. Chat pictures"
  CONTRAIL_SCENARIO_AVATARS=1 start 150
  local line
  line=$(asked 'list shown=' list-state)
  [[ $line == *' pictures=40'* ]] || fail "the chats' pictures: $line"
  for step in 300 600 900 1200 1500 1800 2100 2400; do c "list-scroll $step" 0.016; done
  c 'list-scroll top' 0.6
  line=$(asked 'list shown=' list-state)
  [[ $line == *' pictures=40'* ]] || fail "pictures lost while scrolling: $line"
  grep -q 'CRITICAL' "$WORK/log.txt" && fail "criticals in the log"
  stop
  echo "   ok"
}
section_avatars

# Section keyboard: real key and pointer events through XTest (tools/xtest-input.py).
section_keyboard() {
  echo "20. The keyboard and announcements"
  if ! python3 -c 'import Xlib' 2> /dev/null; then
    echo "   skipped: needs python-xlib"
    return
  fi
  local tools f i line
  tools=$(dirname "$(realpath "$0")")
  xt() { python3 "$tools/xtest-input.py" "$@"; }
  listed() { asked 'list shown=' list-state | sed -n 's/.* focus=\([^ ]*\) menu=\([01]\).*/\1 menu=\2/p'; }
  chatted() { asked 'chat state:' state | grep -o 'replyTo=[0-9-]* \|focus=[A-Za-z]*' | tr '\n' ' '; }
  start 120
  for i in $(seq 8); do xt key Tab; sleep 0.15; f=$(listed); [[ $f == row:* ]] && break; done
  [[ $f == 'row:1 menu=0' ]] || fail "Tab didn't reach the chat list: $f"
  xt key Down; sleep 0.2
  xt key F10 Shift_L; sleep 0.8
  [[ $(listed) == *' menu=1' ]] || fail "Shift+F10 didn't open the chat's menu: $(listed)"
  xt key Escape; sleep 0.5
  [[ $(listed) == 'row:2 menu=0' ]] || fail "Escape didn't go back to the row: $(listed)"
  xt key Up; sleep 0.2
  xt key Return; sleep 2
  [[ $(asked 'current-chat:' current-chat) == *'chat=1 '* ]] || fail "Return didn't open the chat"
  # A tap on a message never gives it the focus: the on-screen keyboard stays while typing.
  xt tap 150 420; sleep 0.5
  [[ $(chatted) != *focus=message* ]] || fail "a tap gave a message the focus"
  for i in $(seq 12); do xt key Tab; sleep 0.15; [[ $(chatted) == *focus=message* ]] && break; done
  [[ $(chatted) == *focus=message* ]] || fail "Tab didn't reach the messages: $(chatted)"
  xt key Up; sleep 0.3
  xt key Menu; sleep 1
  line=$(asked 'touch menu:' touch-menu-state)
  [[ $line == *'open=1 [Reply]'* ]] || fail "the Menu key: $line"
  # Past the seven reactions on top of the sheet, Reply.
  for i in $(seq 7); do xt key Tab; sleep 0.12; done
  xt key Return; sleep 0.8
  [[ $(chatted) == 'replyTo=21  focus=input ' ]] || fail "Reply with the keyboard: $(chatted)"
  xt key Escape; sleep 0.5
  [[ $(chatted) == 'replyTo=0 '* ]] || fail "Escape kept the reply: $(chatted)"
  # Messages coming to the open chat: one is read out, several as their number.
  c 'chat 4' 3
  c 'send /notify' 2.5
  grep -q 'chat announced: Friend 5: Are you coming tonight? 1$' "$WORK/log.txt" || fail "a new message wasn't announced"
  c 'send /notify2' 2.5
  grep -q 'chat announced: 2 new messages$' "$WORK/log.txt" || fail "two new messages weren't announced as two"
  ! grep -E 'CRITICAL|Gtk-WARNING' "$WORK/log.txt" | grep -vE "$NOT_OURS" | head -3 | grep . || fail "GTK complained"
  stop
  echo "   ok"
}
section_keyboard

# Section strings: a language other than English whose pack TDLib never answers for (TM-094).
section_strings() {
  echo "21. A language pack that never comes"
  local t0 line
  export CONTRAIL_UI_LANG=ru_RU.UTF-8 CONTRAIL_SCENARIO_PACK_SILENT=1
  start 120
  unset CONTRAIL_UI_LANG CONTRAIL_SCENARIO_PACK_SILENT
  c account-add 6
  [[ $(asked 'accounts: count=' accounts-state) == *'count=2 active=2 '* ]] || fail "the second account didn't open"
  t0=$(date +%s%3N)
  c 'account-switch 1' 0
  for _ in $(seq 30); do
    line=$(asked 'list shown=' list-state)
    [[ $line == *'list shown='[1-9]* ]] && break
    sleep 0.05
  done
  (( $(date +%s%3N) - t0 < 1500 )) || fail "the switch waited for the language pack: $(( $(date +%s%3N) - t0 )) ms"
  stop
  echo "   ok: the list in $(( $(date +%s%3N) - t0 )) ms"
}
section_strings

# Section markup: names, titles and texts holding "<", ">", "&" and "<b>" (issue #24). Labels and rows that read
# Pango markup showed nothing for them and warned; they show them as they are now, and the bold parts the app
# adds itself stay.
section_markup() {
  echo "22. Names and texts with < > & shown as they are"
  local risky='> ^ • ^ < & <b>x</b>' line
  export CONTRAIL_SCENARIO_MARKUP=1
  start 120
  unset CONTRAIL_SCENARIO_MARKUP
  # A screen's labels as the user sees them, from the tree of widgets; with a second argument (empty), a label that
  # starts so.
  shown() {
    c tree 1
    awk '/^\*\* Message: .*: tree$/ { n = NR } { line[NR] = $0 } END { for (i = n; i <= NR; ++i) print line[i] }' \
      "$WORK/log.txt" | grep -qF "GtkLabel \"$1${2-\"}" || fail "not shown as it is: $1"
  }
  shown "Friend 1 $risky"
  shown "You: Message 120 $risky"
  c 'chat 0' 2
  c profile 1.5
  shown "Friend $risky 1"
  c back 0.5
  c 'chat 0' 2
  c pinned-list 1.5
  # The date after it follows the time zone and the locale.
  shown "Friend $risky 1 · " ''
  shown "Message 100 $risky"
  c back 0.5
  c back 0.5
  c contacts 1.5
  shown "Anna $risky Places"
  c back 0.5
  c settings 1.5
  shown "Vlad $risky"
  c back 0.5
  c 'chat 40' 2
  shown "Contrail Club $risky"
  c back 0.5
  # A bot's answer comes as a toast.
  c 'chat 45' 3
  c 'tap 1 1' 1
  grep -q "toast: Hello back! $risky" "$WORK/log.txt" || fail "the bot's answer: $(grep 'toast:' "$WORK/log.txt" | tail -1)"
  c back 0.5
  ! grep 'from markup' "$WORK/log.txt" | head -3 | grep . || fail "text read as markup"
  ! grep -E '&(amp|lt|gt);' "$WORK/log.txt" | head -3 | grep . || fail "text escaped twice"
  stop
  echo "   ok"
}
section_markup

# Section links-ask: a link asks before it opens when the user hasn't seen where it leads (#36).
section_links_ask() {
  echo "23. Links that ask before they open"
  start 150
  opened() { grep -c "open: $1\$" "$WORK/log.txt" || true; }
  c 'chat 42' 3
  # A text link saying something else: its whole address in the question. Cancel opens nothing, Open opens it,
  # Copy Link copies it.
  c 'tap-text 2 a link' 0.5
  [[ $(asked 'dialog:' dialog) == *'heading="Open this link?"'* ]] || fail "no question for a text link"
  [[ $(grep 'dialog text:' "$WORK/log.txt" | tail -1) == *'"https://example.org/page"' ]] \
    || fail "the question's address: $(grep 'dialog text:' "$WORK/log.txt" | tail -1)"
  c 'dialog-answer cancel' 0.5
  (( $(opened https://example.org/page) == 0 )) || fail "Cancel opened the link"
  c 'tap-text 2 a link' 0.5
  c 'dialog-answer open' 0.5
  (( $(opened https://example.org/page) == 1 )) || fail "Open didn't open the link"
  c 'tap-text 2 a link' 0.5
  c 'dialog-answer copy' 0.5
  grep -q 'toast: Link copied to clipboard.' "$WORK/log.txt" || fail "Copy Link didn't copy"
  (( $(opened https://example.org/page) == 1 )) || fail "Copy Link opened the link"
  # A link that shows its address opens at once, as Telegram's own do (section 8).
  c 'tap-text 10 https://example.org/article' 0.5
  [[ $(asked 'dialog:' dialog) == *'dialog: none' ]] || fail "a link showing its address asked"
  (( $(opened https://example.org/article) == 1 )) || fail "the link showing its address didn't open"
  # A look-alike address as DNS reads it (a Cyrillic "а"), a long one whole.
  c $'link https://\xd0\xb0pple.com/login' 0.5
  [[ $(asked 'dialog text:' dialog) == *'"https://xn--pple-43d.com/login"' ]] \
    || fail "the look-alike address: $(grep 'dialog text:' "$WORK/log.txt" | tail -1)"
  c 'dialog-answer cancel' 0.3
  local long
  long=https://example.org/$(printf 'segment%02d/' $(seq 40))end
  c "link $long" 0.5
  [[ $(asked 'dialog text:' dialog) == *"\"$long\"" ]] || fail "the long address isn't whole"
  c 'dialog-answer cancel' 0.3
  c back 1
  # A bot's link button asks too.
  c 'chat 45' 3
  c 'tap 1 0' 0.5
  [[ $(asked 'dialog text:' dialog) == *'"https://example.org/bot"' ]] || fail "the bot's link button didn't ask"
  c 'dialog-answer cancel' 0.3
  (( $(opened https://example.org/bot) == 0 )) || fail "Cancel opened the bot's link"
  c back 1
  # A bot command in a message goes into the field; nothing is sent.
  c 'chat 2' 3
  c 'tap-text 150 /help' 1
  [[ $(asked 'attach field:' attach-field) == *'"/help"' ]] || fail "the command isn't in the field"
  [[ $(asked 'chat topic=' state) != *'newestText="/help"'* ]] || fail "the command was sent"
  ! grep -qi 'sent to .*"/help"' "$WORK/log.txt" || fail "the command was sent"
  stop
  echo "   ok"
}
section_links_ask

# The update notice under the chat list (gtk-ui/update_bar.cpp) with versions made up by update-sim: the real
# watch (Flatpak's portal, apt) is tried on the phone.
section_updates() {
  echo "24. A new version: the notice, closed, a failed and a refused update, held for files, updated and restarted"
  start 120
  upd() { asked 'update: notice=' update-state; }
  starts() { grep -c 'update: running ' "$WORK/log.txt" || true; }
  local line pid=$P
  [[ $(upd) == *'notice=none shown=0 '* ]] || fail "a notice without a new version: $(upd)"
  # Out there, not installed: told at once, with Update.
  c 'update-sim available 9.0.0' 0.5
  line=$(upd)
  [[ $line == *'notice=available shown=1 installing=0 '*'text="A new version of Contrail TDLib is available" button="Update"'* ]] \
    || fail "available: $line"
  # Closed: gone, and not back for the same version, but for a newer one.
  c update-dismiss 0.5
  [[ $(upd) == *'notice=available shown=0 '* ]] || fail "not closed: $(upd)"
  c 'update-sim available 9.0.0' 0.5
  [[ $(upd) == *'shown=0 '* ]] || fail "back for the version closed: $(upd)"
  c 'update-sim available 9.0.1' 0.5
  [[ $(upd) == *'notice=available shown=1 '* ]] || fail "not back for a newer version: $(upd)"
  # Installed while this one runs: Restart.
  c 'update-sim installed 9.0.1' 0.5
  line=$(upd)
  [[ $line == *'notice=installed shown=1 '*'text="New version is ready" button="Restart"'* ]] || fail "installed: $line"
  # An update that fails: its progress, then told, and Update tries again; nothing restarted.
  c 'update-sim available 9.0.2' 0.3
  c 'update-sim fail' 0.1
  # A button activated so is shown pressed for a moment before it clicks.
  c update-tap 0.1
  for _ in $(seq 30); do
    line=$(upd)
    [[ $line == *'progress=50 '* ]] && break
    sleep 0.1
  done
  [[ $line == *'installing=1 progress=50 '*'text="Downloading update 50%..." button=""'* ]] || fail "the progress: $line"
  for _ in $(seq 30); do
    line=$(upd)
    [[ $line == *'installing=0 '* ]] && break
    sleep 0.1
  done
  [[ $line == *'notice=available shown=1 installing=0 progress=-1 failed=1 denied=0 text="Couldn'"'"'t update" button="Update"'* ]] \
    || fail "the failure: $line"
  (( $(starts) == 1 )) || fail "a failed update restarted"
  # Refused, as when the user said no to Flatpak's question (it asks no more): the bar says where to allow it, and
  # Update stays to try again once allowed.
  c 'update-sim deny' 0.1
  c update-tap 0.1
  for _ in $(seq 30); do
    line=$(upd)
    [[ $line == *'denied=1 '* ]] && break
    sleep 0.1
  done
  [[ $line == *'installing=0 progress=-1 failed=1 denied=1 text="Updates aren'"'"'t allowed: allow them in the privacy settings" button="Update"'* ]] \
    || fail "the refusal: $line"
  (( $(starts) == 1 )) || fail "a refused update restarted"
  # A file being prepared to send lives only in memory: an update installed meanwhile doesn't restart by itself, the
  # notice waits with Restart.
  printf 'notes\n' > "$WORK/update-notes.txt"
  c 'chat 2' 2
  c "attach-files $WORK/update-notes.txt" 2
  c 'update-sim available 9.0.4' 0.3
  c update-tap 0.1
  for _ in $(seq 50); do grep -q 'update: the restart waits for a tap (attachments)' "$WORK/log.txt" && break; sleep 0.1; done
  grep -q 'update: the restart waits for a tap (attachments)' "$WORK/log.txt" \
    || fail "no wait for the files being prepared: $(grep 'update:' "$WORK/log.txt" | tail -3)"
  (( $(starts) == 1 )) || fail "restarted over files being prepared"
  [[ $(upd) == *'notice=installed shown=1 '*'button="Restart"'* ]] || fail "no Restart after the wait: $(upd)"
  c attach-cancel 1
  c 'update-sim available 9.0.5' 0.5
  # Update again: installed, then the program starts again in place of this one (the same process, execv) and
  # comes up with its window and no notice.
  c update-tap 0.1
  for _ in $(seq 100); do (( $(starts) == 2 )) && break; sleep 0.1; done
  (( $(starts) == 2 )) || fail "no restart after the update: $(grep 'update:' "$WORK/log.txt" | tail -3)"
  grep -q 'update: restarting into the new version' "$WORK/log.txt" || fail "the restart isn't the update's"
  kill -0 "$pid" 2>/dev/null || fail "the process is gone"
  for _ in $(seq 100); do
    gdbus introspect --session --dest io.github.x_vlad_x.Contrail.Devel --object-path /io/github/x_vlad_x/Contrail/Devel \
      > /dev/null 2>&1 && break
    sleep 0.2
  done
  sleep 2
  [[ $(asked 'bg: ' bg-state) == *'window=1 visible=1 '* ]] || fail "no window after the restart: $(asked 'bg: ' bg-state)"
  [[ $(upd) == *'notice=none shown=0 '* ]] || fail "a notice after the restart: $(upd)"
  # The version closed stays closed in the new process; Restart from an installed one starts it too.
  c 'update-sim available 9.0.0' 0.5
  [[ $(upd) == *'shown=0 '* ]] || fail "the closed notice came back after the restart: $(upd)"
  c 'update-sim installed 9.0.3' 0.5
  c update-tap 0.1
  for _ in $(seq 100); do (( $(starts) == 3 )) && break; sleep 0.1; done
  (( $(starts) == 3 )) || fail "Restart didn't restart"
  ! grep -E 'CRITICAL|Gtk-WARNING' "$WORK/log.txt" | grep -vE "$NOT_OURS" | head -3 | grep . || fail "GTK complained"
  stop
  echo "   ok"
}
section_updates

section_database_error() {
  echo "25. Database key error"
  start db-error
  local shown
  c tree 0.5
  shown=$(awk '/^\*\* Message: .*: tree$/ { n = NR } { line[NR] = $0 } END { for (i = n; i <= NR; ++i) print line[i] }' \
    "$WORK/log.txt")
  [[ $shown == *"Couldn't unlock the database"* ]] || fail "database error title missing: $shown"
  [[ $shown == *"Your data wasn't deleted"* ]] || fail "database error description missing: $shown"
  [[ $shown == *"Try again"* ]] || fail "retry button missing: $shown"
  [[ $(asked 'login:' 'login state') == *'login: none' ]] || fail "login shown on database error"
  [[ $(asked 'accounts:' accounts-state) == *'count=1 '*'ready=0'* ]] || fail "account recreated: $(asked 'accounts:' accounts-state)"
  c db-retry 0.5
  c tree 0.5
  shown=$(awk '/^\*\* Message: .*: tree$/ { n = NR } { line[NR] = $0 } END { for (i = n; i <= NR; ++i) print line[i] }' \
    "$WORK/log.txt")
  [[ $shown == *"Couldn't unlock the database"* ]] || fail "database error gone after retry: $shown"
  ! grep -E 'CRITICAL|Gtk-WARNING' "$WORK/log.txt" | grep -vE "$NOT_OURS" | head -3 | grep . || fail "GTK complained"
  stop
  echo "   ok"
}
section_database_error

section_privacy_and_devices() {
  echo "26. Privacy settings and active sessions"
  start 120
  local line
  c settings 1.5
  c privacy 1
  line=$(asked 'privacy:' privacy-state)
  [[ $line == *'phone=contacts '*'last_seen=contacts+2 '*'p2p_calls=contacts '*'find_visible=0'* ]] \
    || fail "initial privacy state: $line"
  c 'privacy-set phone nobody' 0.5
  line=$(asked 'privacy:' privacy-state)
  [[ $line == *'phone=nobody find_phone=everyone '*'find_visible=1'* ]] \
    || fail "find_phone should appear when phone=nobody: $line"
  c 'privacy-set find_phone contacts' 0.5
  c 'privacy-set p2p_calls nobody' 0.5
  c 'privacy-set last_seen everyone' 0.5
  line=$(asked 'privacy:' privacy-state)
  [[ $line == *'find_phone=contacts '*'last_seen=everyone+2 '*'p2p_calls=nobody '* ]] \
    || fail "updated privacy state: $line"
  c back 0.5
  c privacy 1
  line=$(asked 'privacy:' privacy-state)
  [[ $line == *'phone=nobody find_phone=contacts '*'last_seen=everyone+2 '*'p2p_calls=nobody '*'find_visible=1'* ]] \
    || fail "privacy state did not persist across reopen: $line"
  c back 0.5

  c devices 1
  line=$(asked 'devices:' devices-state)
  [[ $line == *'loaded=1 ttl=180 current="FLX1s" incomplete=[0:"Chrome 130"(pending)] others=[0:"Pixel 9 <test>&1"(unconfirmed);1:"Firefox 132"]'* ]] \
    || fail "initial devices state: $line"
  c tree 0.5
  grep -qF 'Pixel 9 <test>&1' "$WORK/log.txt" || fail "markup device name not shown literally"
  c 'devices-detail 0' 0.5
  c tree 0.5
  grep -q 'Yes, it’s me' "$WORK/log.txt" || fail "confirm button missing in unconfirmed session detail"
  c 'devices-confirm 0' 0.8
  line=$(asked 'devices:' devices-state)
  [[ $line == *'others=[0:"Pixel 9 <test>&1";1:"Firefox 132"]'* ]] \
    || fail "session was not confirmed: $line"
  c 'devices-terminate 1' 0.5
  [[ $(asked 'dialog:' dialog) == *'heading="Terminate Session"'* ]] \
    || fail "no terminate confirmation dialog: $(asked 'dialog:' dialog)"
  c 'dialog-answer terminate' 0.8
  line=$(asked 'devices:' devices-state)
  [[ $line == *'others=[0:"Pixel 9 <test>&1"]'* ]] \
    || fail "single session not terminated: $line"
  c 'devices-ttl 90' 0.5
  line=$(asked 'devices:' devices-state)
  [[ $line == *'ttl=90 '* ]] || fail "inactive ttl not updated: $line"
  c devices-terminate-all 0.5
  [[ $(asked 'dialog:' dialog) == *'heading="Terminate all other sessions"'* ]] \
    || fail "no terminate-all confirmation dialog: $(asked 'dialog:' dialog)"
  c 'dialog-answer terminate' 0.8
  line=$(asked 'devices:' devices-state)
  [[ $line == *'incomplete=[] others=[]'* ]] \
    || fail "other sessions not terminated: $line"
  ! grep -E 'CRITICAL|Gtk-WARNING' "$WORK/log.txt" | grep -vE "$NOT_OURS" | head -3 | grep . || fail "GTK complained"
  stop
  echo "   ok"
}
section_privacy_and_devices
echo "PASS"
