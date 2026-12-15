// An account's 1:1 call. TDLib negotiates it; Media carries sound and pictures.
#pragma once

#include "call_media.hpp"
#include "td/client.hpp"

#include <chrono>
#include <deque>

namespace Contrail {

// How a call's media connects. tgcalls can't carry it through any proxy the account may use: tg_owt has no SOCKS5
// client (only HTTPS CONNECT, which tgcalls never asks for), protocols 7.0.0 and newer give the proxy to no socket,
// and MTProto and HTTP proxies were never meant for media. Telegram Desktop gives none to tgcalls either. With a
// proxy on, the call goes only through Telegram's relays: they see this device's address, the other side doesn't.
struct CallRoute {
  bool allowP2p = true;
  bool proxyBypassed = false;  // A proxy is on, and the media doesn't go through it.
};
// `serverAllowsP2p`: callStateReady.allow_p2p, both sides' privacy settings; this only ever narrows it.
[[nodiscard]] CallRoute ChooseCallRoute(const Td::api::addedProxies &proxies, bool serverAllowsP2p, bool relayOnly);

class CallBackend final {
 public:
  enum class Stage { None, Requesting, Incoming, Ringing, Exchanging, Connecting, Established,
                     Reconnecting, HangingUp, Ended, Busy, Failed };
  struct Snapshot {
    int id = 0;
    std::int64_t user = 0;
    Stage stage = Stage::None;
    bool outgoing = false;
    bool video = false;
    bool muted = false;
    bool remoteMuted = false;
    bool remoteVideo = false;
    bool needRating = false;
    bool proxyBypassed = false;  // CallRoute's, known from the call's start.
    int bars = 0;
    std::string camera;
    std::string emojis;
    std::string error;
  };
  using Factory = std::function<std::unique_ptr<Calls::Media>(Calls::Parameters, Calls::Callbacks)>;
  explicit CallBackend(Td::Client &client, Factory factory = Calls::StartMedia);
  ~CallBackend();
  CallBackend(const CallBackend &) = delete;
  CallBackend &operator=(const CallBackend &) = delete;

  void start(std::int64_t user, bool video = false);
  void accept();
  void hangup(bool disconnected = false);
  void setMuted(bool muted);
  void setCamera(std::string id);
  void setOutputDevice(const std::string &id);
  void rate(int rating, const std::string &comment);
  void dismissRating();
  void setChanged(std::function<void()> callback) { _changed = std::move(callback); }
  void setCanStart(std::function<bool()> callback) { _canStart = std::move(callback); }
  void setFrames(std::function<void(Calls::Frame, bool local)> callback) { _frame = std::move(callback); }
  [[nodiscard]] const Snapshot &snapshot() const { return _call; }
  [[nodiscard]] bool active() const;
  [[nodiscard]] int duration() const;
  [[nodiscard]] std::string soundStats() const;

 private:
  void updated(Td::api::Update &update);
  void call(const Td::api::call &call);
  void ready(const Td::api::callStateReady &ready);
  void checkProxy();
  void startMedia(Calls::Parameters parameters);
  void stop();
  void fail(const std::string &message);
  void changed();
  [[nodiscard]] Td::api::object_ptr<Td::api::callProtocol> protocol() const;

  Td::Client &_client;
  Factory _factory;
  Td::Lifetime _lifetime;
  Td::Lifetime _callLifetime;
  Td::Lifetime _mediaLifetime;
  Snapshot _call;
  std::unique_ptr<Calls::Media> _media;
  std::deque<std::string> _earlySignaling;
  std::size_t _earlySignalingBytes = 0;
  std::function<void()> _changed;
  std::function<bool()> _canStart;
  std::function<void(Calls::Frame, bool)> _frame;
  std::chrono::steady_clock::time_point _establishedAt;
  int _duration = 0;
  bool _established = false;
  bool _creating = false;
  bool _startingMedia = false;
  bool _cancelCreate = false;
  std::string _outputDevice;
  std::string _debugInfo;
  double _connectTimeout = 30.;
  double _packetTimeout = 10.;
};

}  // namespace Contrail
