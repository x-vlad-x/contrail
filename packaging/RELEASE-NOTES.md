<p align="center"><img src="https://raw.githubusercontent.com/x-vlad-x/contrail/main/packaging/io.github.x_vlad_x.Contrail.svg" width="96" alt=""></p>

# Contrail 0.7.0

**Contrail**, a native GNOME (GTK4 + libadwaita) Telegram client for Linux phones, built on
[TDLib](https://github.com/tdlib/td), Telegram's library for clients. 0.7.0 encrypts TDLib's local database
with a key in the system keyring, tells you while running when a new version is out and restarts into it, uses
Telegram's language pack and plural forms for every string, fixes chat layout overflow and quote edges, and
builds cleanly without a Telegram Desktop checkout.
Contrail is made for FuriOS on the FuriPhone FLX1s and comes for ARM64 only, as a Flatpak and a DEB. Contrail is
an unofficial client that uses the Telegram API; it is not affiliated with or endorsed by Telegram.

<p align="center">
  <img src="https://raw.githubusercontent.com/x-vlad-x/contrail/main/screenshots/chat.png" width="180" alt="A conversation with reactions and a pinned message">
  <img src="https://raw.githubusercontent.com/x-vlad-x/contrail/main/screenshots/group.png" width="180" alt="A group with a place and live locations">
  <img src="https://raw.githubusercontent.com/x-vlad-x/contrail/main/screenshots/live-map.png" width="180" alt="A group's live locations on one map">
  <img src="https://raw.githubusercontent.com/x-vlad-x/contrail/main/screenshots/forward.png" width="180" alt="Forwarding a message">
</p>
<p align="center"><sub>Screenshots of a made-up account.</sub></p>

## Downloads

**With updates**: Contrail's own signed Flatpak repository, [flatpak.xvlad.com](https://flatpak.xvlad.com), for
ARM64. Open [Contrail.flatpakref](https://flatpak.xvlad.com/io.github.x_vlad_x.Contrail.flatpakref) in
GNOME Software or another app store, or add it in a terminal:

```sh
flatpak remote-add --user --if-not-exists flathub https://dl.flathub.org/repo/flathub.flatpakrepo
flatpak remote-add --user --if-not-exists xvlad https://flatpak.xvlad.com/xvlad.flatpakrepo
flatpak install --user xvlad io.github.x_vlad_x.Contrail
```

Updates then come through the app store or `flatpak update`. If you installed a downloaded `.flatpak` before,
`flatpak install --user --reinstall xvlad io.github.x_vlad_x.Contrail` moves it to the repository.

**The files** below need no repository:

| Your system | File (ARM64) |
| --- | --- |
| FuriOS, Mobian, PureOS and other Debian-based systems | `contrail_0.7.0-1_arm64.deb` |
| Any Phosh system with Flatpak | `Contrail-0.7.0-aarch64.flatpak` |

```sh
sudo apt install ./contrail_0.7.0-1_arm64.deb              # DEB
flatpak install --user ./Contrail-0.7.0-aarch64.flatpak    # Flatpak
```

No building and no Telegram API keys are needed. `README.md` below is the installation guide: what each package
needs, where your account is kept, and the move from the earlier SSH install (`contrail-migrate-launcher`).

## Updating from 0.3

- **Sign in once.** TDLib keeps its own session and database, and the session of Telegram Desktop's core can't be
  carried over. Contrail explains this on its sign-in page. As with any new sign-in, Telegram asks you to confirm
  it on another device where you are signed in.
- **Your settings come along**: the language, notifications, the sound, the message preview and running in the
  background are read from 0.3's settings on the first start.
- Your cloud chats are loaded again. Files downloaded by 0.3, uploads that never finished and live locations
  shared from 0.3 stay with 0.3: stop a live location before updating, and share it again afterwards.
- 0.3's data (`contrail-data/tdata`) is left where it is, so you can go back to 0.3.1. Once 0.4 works for you,
  you can delete that folder to free the space.
- **x86_64 computers stay on 0.3.1**, as do the RPM and the AppImage: since 0.4.0 Contrail comes for ARM64 only.
  0.3.1's files stay on [its release page](https://github.com/x-vlad-x/contrail/releases/tag/v0.3.1).

## What's new in 0.7.0

- **Encrypted local database.** TDLib's local databases (`td.binlog` and `db.sqlite`) are now encrypted with a
  key kept in the system keyring (through the Secret portal in the Flatpak, or the Freedesktop Secret Service in
  the DEB). Existing unencrypted databases from 0.6 are encrypted in place once signed in. If no keyring service
  is available on the system, Contrail falls back to an unencrypted database; if an encrypted database cannot
  be unlocked (locked keyring, missing keyring, or wrong key), Contrail shows an error with Retry and leaves the
  account's data untouched instead of deleting or recreating it. Downloaded media in `files/` and UI settings in
  `state.ini` are not encrypted.
- **Update notice and restart into a new version.** A running Contrail keeps working in the background, so
  updates installed elsewhere used to wait until the process was killed. A bar under the chat list now announces
  new versions and offers to restart into them once installed:
  - In the Flatpak, Flatpak's portal checks Contrail's repository every 30 minutes (through the system's network
    settings, not Contrail's proxy) and *Update* installs and restarts from inside the app.
  - In the DEB, Contrail reads what `apt` already knows, opens GNOME Software on *Update*, and detects when a
    new package is installed over the running one so *Restart* switches straight into it.
  - Background restarts without a window also launch the newly installed version instead of failing after an
    upgrade.
- **Every string in your language, with proper plurals.** Removed all remaining hardcoded English, Russian and
  Ukrainian fallback calls so every interface string comes from Telegram's language pack or Contrail's localized
  tables with CLDR plural rules.
- **Chat layout and safety fixes.** Extreme message entity offsets, lengths and amounts no longer overflow;
  reply quotes with an empty link address show as plain text; albums containing tall screenshots keep every
  picture visible without GTK layout warnings.
- **Synthesized call tones and self-contained pinned builds.** Call tones are synthesized directly as 48 kHz
  stereo PCM instead of embedding Telegram Desktop MP3s; builds pin and verify TDLib, standalone `tgcalls`,
  WebRTC (`tg_owt`), `rnnoise`, FFmpeg, container images and string provenance in `build-env/build-inputs.lock.json`
  without requiring a local Telegram Desktop checkout or Qt, and tagged releases are built and published
  automatically by GitHub Actions.

Updating from 0.6 needs nothing: Contrail 0.7.0 keeps your accounts, chats and settings, and encrypts the
existing TDLib database in place once signed in when a system keyring is available.

## Earlier, in 0.6.0

- **Proxies before signing in.** Where Telegram is blocked, Contrail could not even send the phone number, and
  proxies were only in the settings, after signing in. Every sign-in page now has a proxy button: SOCKS5, HTTP and
  MTProto proxies are added, checked and used there as in the settings, and the page says "Connecting through
  proxy..." until it connects. A proxy link opened while signing in is asked about at once. An account being added
  starts with the proxies of the account it is added from.
- **Calls keep your IP address from the other side when a proxy is on.** Calls can't go through a proxy (they
  don't in Telegram Desktop either), and with one on, a call could still connect peer-to-peer, which showed your
  address to the other person. With a proxy on, a call now goes through Telegram's servers only. The call window
  says "Through Telegram's servers, not the proxy", and the proxy settings explain it. Sound and video may be
  worse that way.
- **Links that hide their address ask first.** A link whose text isn't its address, a bot's link or web app
  button, a login button (unless Telegram says the question isn't needed), a link preview of another address and a
  sponsored message's button now show "Open this link?" with the whole address, which can be copied. An address
  that imitates another one (letters from other alphabets, a name before the host) or has an unusual scheme also
  asks, even when it is shown, and is shown as it really is. Other links that show their address open at once, as
  before, and Telegram's own links always do. A bot command tapped in a message now goes into the message field
  instead of being sent.
- **Errors are shown.** A message that couldn't be sent, a delete, a pin, joining a chat and other things you ask
  for used to fail without a word. Now a short message at the bottom of the window says why, including how long to
  wait after too many tries; a failed message keeps its mark and Retry.
- **Rich messages** no longer show as "Unsupported Message": their text, lists, tables and formatting are shown,
  with their pictures and videos named and their buttons as text. Bot invitations and offers for a gift have their
  own lines, and a bot's widget shows its caption with a note to open it in Telegram on another device.
- **TDLib 1.8.72**, from 1.8.69.
- **Names and texts with "<", ">" and "&"** show as they are: such a name, title, text or bot answer could show
  as nothing, or with `&lt;` in place of `<`.
- **Sound in the Flatpak on FuriOS.** The sound library waited for PipeWire, which never answers a sandboxed app
  on FuriOS, so voice messages, music, call tones and recording could stay silent. Contrail now uses PulseAudio
  first. Sending a voice message while the microphone is still opening waits a quarter of a second, not two.
- **Quitting can't hang.** Quitting, removing an account or ending a call waits for the sound routing, the call
  and TDLib for a limited time only: a TDLib that never closed used to leave Contrail running without a window.
- **Less about you in the logs.** Places, coordinates and place searches no longer go to the system log. TDLib's
  own log keeps errors only, in two files of 1 MB at most (it kept warnings, which can hold links and phone
  numbers, in files of up to 16 MB); a larger log left by an older version is removed at the start. For a bug
  report, `CONTRAIL_TD_VERBOSITY=2` raises its level.
- **Safer packages.** The release packages no longer contain the debug actions and the made-up account used by
  the tests (before, only an environment variable kept them off), and the program is built with the security
  hardening Debian uses for its own packages; the package build checks both. The DEB's files are checked to be
  readable by everyone and owned by root.
- **The app's description** in software centres says it holds up to five accounts.
- Every change is now built and tested automatically, also with the address and undefined-behaviour sanitizers,
  and the test on the phone keeps the Flatpak off its screen.

Updating from 0.5 needs nothing: Contrail 0.6.0 goes on with 0.5's TDLib database, so the accounts, chats and
settings stay.

## Earlier, in 0.5.1

- **Safer saved files.** A document saved to Downloads keeps only a plain, visible file name: folders, a leading
  dot, control characters and invisible or text-direction characters in the name the sender gave are dropped, and
  a name that is too long is shortened.
- **Call notifications.** The Accept, Decline and End Call buttons of a call's notification are taken only from
  the system's notification service.
- **FFmpeg 7.1.6.** The packages' own FFmpeg is built from Debian's 7.1.6 (DSA-6684-1), with its security fixes
  for the formats Contrail opens.
- **No freeze when a sound device hangs.** Playing voice messages and music, call tones and recording no longer
  wait without end for a sound device that doesn't open: the interface goes on, and a voice message that takes
  longer to finish is still sent.
- **Licenses.** The packages carry the notice of SQLCipher, TDLib's copy of SQLite.

## Earlier, in 0.5.0

- **Several accounts**: up to five Telegram accounts, switched from the menu, which shows the current one and the
  unread counts of the others. Each account comes back to its chat and drafts; a call goes on across a switch and
  names its account; a voice recording isn't lost without a question; links and contacts open in the account
  they came from.
- **Bots**: their commands are suggested as you type "/", and their reply and inline keyboards work in the chat.
- **A fullscreen viewer for photos and videos**: the photos follow the finger, swipe by speed and have their
  neighbours ready; pinch and double tap zoom, a swipe up or down closes. The chat's photos and videos are one
  gallery, with an album opened behind a spoiler shown in full. Long captions keep to three lines until a tap.
  Videos play in the viewer as soon as they open, with play / pause in the middle and how much has downloaded
  while they come; videos that the phone's hardware decoder refused now play.
- **Touch gestures**: swipe a message to reply, swipe a chat in the list to archive or manage it, menus at the
  bottom of the screen, a shorter long press, and back swipes left to the window's navigation.
- **Smoother on the phone**: chats open, scroll and close without stalls, the history is built and torn down in
  short slices, the list decodes pictures off the main thread, and on FuriOS GTK draws with Vulkan. A first tap on
  a chat counts even while its photos load.
- **Easier to reach**: larger touch targets, clearer selected states, readable times and typing status with any
  accent color, named controls for screen readers and messages reached by keyboard.

## Earlier, in 0.4.1

- **Files open on the phone again.** In the Flatpak of 0.4.0 a tap on a video, a GIF, a sticker or a file
  downloaded it, and then nothing came: GTK 4.20 and later hand a `file://` address to the desktop portal as it
  is, and the portal refuses such addresses from a sandbox without a word. Files now go to the portal as files,
  with their descriptor, and open in the system's player or viewer. When nothing can open a file, Contrail says
  so.
- **Buttons to the unread mentions and reactions**, as in the Telegram apps: over the messages, above the arrow
  to the end of the chat, "@" with the number of messages that mention you and a heart with the number of new
  reactions to your messages. A tap goes to the oldest of them; seen on the screen, it is marked read and the
  count goes down. A long press (or a right click) marks them all read. The arrow to the end of the chat shows
  the number of unread messages.
- A mention read on the screen no longer leaves the "@" badge on the chat in the list.

## Earlier, in 0.4.0

- **Built on TDLib**: the connection to Telegram, the message database and the files are TDLib's; the interface is
  the same GTK4 and libadwaita one, now without Qt and without Telegram Desktop's core. Contrail keeps only the
  messages near the screen, and TDLib keeps the history on disk.
- **Less memory, a faster start.** Measured on the FLX1s, both as Flatpaks, in one session of the phone:

  | | 0.3.1 | 0.4.0 |
  | --- | --- | --- |
  | Cold start, until the CPU settles | 5.1–8.7 s, 3.6–4.3 s of CPU | 2.9–3.3 s, 2.3–2.4 s of CPU |
  | Window closed, memory (PSS) | 232 MiB | 70 MiB |
  | Window closed, the app's own memory | 89 MiB | 20 MiB |
  | Window closed, threads | 33 | 10 |
  | Flatpak, download | 74 MiB | 13 MiB |
  | DEB, download | 99 MiB | 37 MiB |

  In a day in the background the app's own memory grew by 10 MiB.
- **The graphics driver is let go in the background**: GTK keeps the GPU's driver, with its threads and memory, as
  long as a process lives once it has shown a window. A minute after the window closes, when no call, recording,
  playback or file transfer is running, Contrail starts itself again without a window. Notifications on the screen
  keep working, and opening Contrail comes back to the same chat and place.
- **Proxies** in the settings: SOCKS5, HTTP and MTProto proxies added, edited, checked and switched, and
  `tg://socks` and `tg://proxy` links, which ask first.
- **ARM64 only**, as a Flatpak and a DEB: see Updating above.

## Earlier, in 0.3.1

- **No more freezes while scrolling groups and channels with reactions**: Contrail asked for the reactions of the
  messages on the screen while Telegram Desktop's core was still going through its own list of them, which made
  the core go round that list for 20 seconds and more. On a phone the shell then closed the app, which looked like
  a crash. The reactions are now asked for once the core is done.
- **Seeking in voice messages and music**: the bar under a voice message or a song is a slider. A tap plays it
  from there, a drag moves the position; a drag that starts vertically still scrolls the chat. While a file
  streams, the bar shows how much of it has come, and the label says when playback waits for the next part.
- **Clear download progress**: a video or a GIF being downloaded shows a ring with its progress in place of the
  play button (a tap still cancels it) and how much came, in percent too; a file shows a progress bar under its
  name. A download started with a tap no longer stops showing its progress after the first update.
- **A fast scroll far back loads that place at once**: a fling or a drag of the scroll bar that stops far above
  the loaded messages loads the messages about that far back alone, instead of every page on the way there.
- **Calls without clicks on the FuriLabs FLX1s**: the other side's voice had soft clicks several times a second.
  The phone's sound server takes 40–60 ms of sound at once, and the call kept only 50 ms ready, so the sound
  stopped and started again. The call now keeps as much as the sound server takes plus a margin, 160 ms at most
  (about 100 ms on the FLX1s).
- **About 105 MB less memory**, measured on the FLX1s with an account in the background: Telegram Desktop's core
  no longer keeps what the GTK interface never shows, the source images of every emoji (77 MB), the default chat
  background drawn at the size of the screen (17 MB) and the spell checking dictionaries (10 MB, now neither
  loaded nor downloaded).
- On a wide window, the text of a message no longer runs out of its bubble over the next messages: with a voice
  message or a map in it, and with GTK 4.24 (the Flatpak's GNOME 51 runtime) with any message.

## Earlier, in 0.3.0

- **A Flatpak repository**: [flatpak.xvlad.com](https://flatpak.xvlad.com) serves every release for x86_64 and
  ARM64, signed, with the GNOME runtime from Flathub. Added once (see Downloads above), Contrail updates like any
  other app, through GNOME Software, Discover or `flatpak update`; downloaded `.flatpak` files never updated by
  themselves.
- **Reactions** as in the phone apps: under the messages with their counts, or with the avatars of the few who
  reacted, and custom ones as their pictures. A tap on one adds yours or takes it back, a long press shows who
  reacted. The first reactions are on top of a message's menu, all of them a tap further, and a double tap sends
  your quick reaction. New reactions to your messages show a heart in the chat list.
- **Locations**: a map of the place in the chat; a tap opens an interactive map (OpenStreetMap, drawn by
  libshumate as in GNOME Maps) with "Open in Maps". You can send your current location, any place on the map, or a
  place nearby or found by name.
- **Live locations**: share yours for 15 minutes, an hour, 8 hours or until you stop it. It goes on in the
  background and after a restart; the GPS is used only to take a fix now and then (more often while you move),
  nothing keeps it on. A bar under a chat's header says who shares a live location there and opens **one map with
  everyone**: their pins moving as they are updated, how far each one is from you, and sharing or stopping yours.
- **Pinned messages**: a bar with the pinned message above the chat; a tap shows it and goes on to the one pinned
  before, a list shows all of them. Pinning and unpinning from a message's menu.
- **Forwarding**: choose a chat (and the topic in a group with topics); the messages then wait above its message
  field, to go with a comment or alone, with or without the senders' names.
- **Replies** to a message that isn't loaded yet show "Loading..." and then the message, instead of "Deleted
  message".
- **Memory in long chats**: a chat keeps the rows of the messages near the screen only, where scrolling through
  2000 messages used to keep about 900 MB of them. When the system runs short of memory, Contrail lets go of the
  chats that aren't open, and of the whole interface if it's in the background; the phones have nothing that
  would tell it, so it watches `/proc` itself.
- **A new icon**, also in the notification area of desktops.

## Earlier, in 0.2.1

- **No more freezes on link previews**: a chat with a link preview that has a picture could freeze Contrail for
  good as soon as it was opened, on a phone-sized screen. GTK went round in circles laying out the message,
  because the preview's picture gets taller as the bubble gets wider. The bubble is now laid out without that
  question.
- **Telegram Desktop 7.3.3** core instead of 7.3.1.

## Earlier, in 0.2.0

- **Albums**: photos and videos sent together appear as one message in Telegram's own grid, files and music sent
  together one under the other, every caption kept. Each photo or video of an album opens, has its menu (reply,
  save, delete) and shows its own upload or download progress; a reply or a link to it lights up that one.
  Albums that arrive page by page, lose a message or get their ids from the server keep their place.
- **Files and pictures are shown before they are sent**, from the file chooser or pasted with Ctrl+V,
  Shift+Insert or Paste in the field's menu: a screenshot, an image copied in a browser, files copied in a file
  manager (also through Flatpak's portal). Previews, removing single files, a caption (the text already typed),
  "Send as documents" and "Group items"; pictures go as photos, photos and videos as albums of up to ten, larger
  sets as several albums in order. Folders and unreadable files are refused with the reason, remote links are
  pasted as text, plain text stays text. Cancelling keeps the text and the reply.
- **The photo viewer zooms properly**: pinching keeps the point between the fingers under them (also while they
  move), a zoomed photo can be dragged up to its edges, a double tap zooms to 2.5x around the tap and back, up
  to 6x; Ctrl+wheel with a mouse. Turning the phone keeps the place, the full photo replacing its thumbnail
  doesn't move it.
- **Less memory and fewer wakeups in the background**: with the window closed Contrail releases its interface
  (the chats, the lists, the viewers, their textures) and keeps only where it was. On the FLX1s, after a chat
  with photos was open, it now takes 340 MiB instead of 1148 MiB (PSS) in the background, and wakes up about
  70% less often; photos also take far less memory while the chat is open. Opening the window again comes back
  to the same chat, draft and scroll position, or to the chat a notification or a link points to. Notifications,
  calls, downloads and a voice message being recorded go on meanwhile. See [the measurements](https://github.com/x-vlad-x/contrail/blob/main/docs/measurements-0.2.0.md).
- **Online status**: the account shows as online while Contrail's window is in front, offline once it is
  closed, as in the official apps.
- **Smaller packages**: FFmpeg is built from Debian's source with only what Contrail uses, which leaves out some
  90 MB of codec libraries: the DEB is 97–106 MB instead of 140–153 MB, the Flatpak 72–79 MB.
- Calls no longer leave two of the phone's video devices open after each call.

## Earlier, in 0.1.1

- **Groups with topics**: a group with topics opens its list of topics, with unread badges, previews and pinned
  topics; a topic opens as a chat of its own, where you can read, reply, send text, files and voice messages,
  and keep a draft. Notifications and links to a message in a topic open that topic.

## Earlier, in 0.1.0

- **Packages for every common system**: DEB, RPM, AppImage and Flatpak, each for x86_64 and ARM64. The DEB, RPM
  and AppImage carry the libraries Contrail needs, so one file installs on Debian 13, Ubuntu 24.04, Fedora,
  openSUSE, FuriOS and other systems with glibc 2.39 or newer; the Flatpak runs on the GNOME runtime.
- **Running in the background** (Settings): closing the window keeps messages, notifications and calls coming;
  an icon in the notification area on desktops, the app's launcher on a phone brings the window back.
- **Notifications through the shell**, also while the window is closed, with the phone's own message sound.
- **Incoming calls like the phone's own**: the phone's ringtone (feedbackd), Accept and Decline from the
  notification, and on a locked phone the call fills the lock screen with Mute, the loudspeaker and End Call,
  without unlocking.
- **Where a call is heard**: headphones or Bluetooth when connected, otherwise the earpiece, switchable to the
  loudspeaker or another device; each output keeps its own call volume. The screen goes dark at the ear and
  doesn't lock during a call.
- **Read marks**: opening a chat marks the messages seen as read.

## Everything it does

- Sign-in (code, cloud password), the chat list with pinned chats, archive, search and long-press actions.
- Groups with topics: the list of topics, and each topic as a chat of its own.
- Chats with history loaded while scrolling, replies, forwards, formatted text, photos and albums, stickers,
  files, videos, voice messages (hold to record), link previews, polls, editing and deleting; sending files and
  pasted pictures with a caption; a photo viewer with pinch zoom.
- Reactions, pinned messages, forwarding; locations and live locations, with a map of everyone sharing one.
- One-to-one audio and video calls; notifications; `tg://` and `t.me` links; proxies, also before signing in;
  every Telegram language; encrypted TDLib local database; in-app update notice and restart.
- Sponsored messages in channels, as the Telegram API terms require of clients that show channels.
- An adaptive layout: one column on a phone, the chat list and the chat side by side on a wider window.

## Known limitations

- Rare media formats (MPEG-2, AVI, WMA and others outside the common ones) are sent and opened as files, without
  a preview.
- Ogg Opus audio files chosen together with other music are sent each on its own: Telegram doesn't take them in
  an album of music.
- In the background Contrail wakes up the phone about once a second, more often than 0.3.1: TDLib's threads
  handle each update from Telegram's servers. It uses 0.04 s of CPU in two minutes. Battery use in the background
  wasn't measured on battery yet.
- The Flatpak keeps its own account and chats, apart from the DEB. A downloaded `.flatpak` file doesn't update by
  itself: the repository does.
- On a locked phone the Flatpak takes calls through Phosh's notification (Accept, Decline, End Call): the
  full-screen call controls need Wayland layer shell, which FuriOS gives only to programs outside a sandbox.
- The maps need the network: they come from OpenStreetMap's servers and aren't kept for offline use beyond
  libshumate's cache.
- Emoji in messages need a color emoji font on the system (the DEB recommends Noto Color Emoji).
- Calls don't go through a proxy: with one on, they go through Telegram's servers, never peer-to-peer.
- In the Flatpak, the background update check goes through Flatpak's portal using the system's network settings,
  not Contrail's in-app proxy.
- Downloaded media in `files/` and UI settings in `state.ini` are not encrypted by TDLib's database encryption.
- A bot's widget isn't shown, only its caption: Contrail has no web engine, which would take tens of MiB.

## Not there yet

Group calls, screen sharing, stories, voting in polls, selecting several messages, sticker and emoji panels,
recording video messages and folders. Secret chats aren't planned.

## Tested

<!-- Keep this true for the published files: re-run tools/smoke-test.sh on them and update the lists. -->
- Every screen and action on the scripted account in a virtual display (`tools/td-ui-test.sh`, with the unit
  tests, as the pull requests' checks run them): the chat list, reading and writing, topics, forwarding, pinned
  messages, reactions, the buttons to unread mentions, places and live locations, the photo viewer, voice messages
  and music, recording, sending files and pasting, links and their question, settings, notifications, the
  background, proxies (also on the sign-in pages), calls, a sound library that hangs, names with "<" and "&",
  the in-app update notice bar, and keyring database encryption error handling.
- The C++ unit tests ran in the CI container under both ASan/UBSan (`tools/ci-local.sh asan`: 22/22 `ctest` plus
  `tools/test-gtk.sh`) and a hardened non-sanitized build (`ctest`: 23/23 including `hardening`, `test-hooks`,
  `call-tones-test`, `td-strings-test`, `td-client-test`, and `update-check-test`), alongside Python checks for
  release metadata, `appstreamcli --pedantic`, log privacy, string completeness, and pinned build inputs.
- Not checked on the phone yet for 0.7.0 (pending `tools/smoke-test.sh` before tagging `v0.7.0`): on-device
  FuriPhone FLX1s smoke tests of the 0.7.0 DEB and Flatpak, upgrading from 0.6.0 on the phone, start/memory
  measurements, a real account, a sign-in through a proxy where Telegram is blocked, a call with a proxy on,
  stickers and GIFs opening, switching cameras in a call and the screen going dark at the ear, Bluetooth and
  wired headsets, moving between Wi-Fi and mobile data, a real live location, Mobian and PureOS.

## Sources and licenses

GNU General Public License, version 3, with the OpenSSL exception, the same as Telegram Desktop. TDLib is under
the Boost Software License 1.0, and the packages contain other libraries under their own licenses; see
`LICENSES.md`. `Contrail-0.7.0-sources.tar.gz` holds Contrail's sources; the
`Contrail-0.7.0-corresponding-sources.tar.part*` files (see `SOURCES.md`) hold everything else the packages are
built from. Checksums: `SHA256SUMS`.

Telegram is a trademark of Telegram FZ-LLC.
