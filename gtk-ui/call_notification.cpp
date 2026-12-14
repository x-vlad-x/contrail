#include "call_notification.hpp"

#include "app.hpp"
#include "test_hooks.hpp"

#include "td/strings.hpp"

namespace Contrail {
namespace {

constexpr auto kService = "org.freedesktop.Notifications";
constexpr auto kPath = "/org/freedesktop/Notifications";
constexpr auto kInterface = "org.freedesktop.Notifications";

// The action names start with "call-": the desktop entry allows those on the lock screen.
constexpr auto kAccept = "call-accept";
constexpr auto kDecline = "call-decline";
constexpr auto kHangup = "call-hangup";

GVariant *ImageData(GdkTexture *image) {
  auto *downloader = gdk_texture_downloader_new(image);
  gdk_texture_downloader_set_format(downloader, GDK_MEMORY_R8G8B8A8);
  gsize stride = 0;
  auto *bytes = gdk_texture_downloader_download_bytes(downloader, &stride);
  auto *data = g_variant_new_from_bytes(G_VARIANT_TYPE("ay"), bytes, TRUE);
  g_bytes_unref(bytes);
  auto *result = g_variant_new("(iiibii@ay)", gdk_texture_get_width(image), gdk_texture_get_height(image),
      int(stride), TRUE, 8, 4, data);
  gdk_texture_downloader_free(downloader);
  return result;
}

} // namespace

CallNotification::CallNotification(Callbacks callbacks)
    : _callbacks(std::move(callbacks)) {
  _bus = g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, nullptr);
  if (!_bus) return;
  // Only from the notification server: any other client of the session bus can send these signals too, and the
  // ids are easy to guess. GDBus matches the name to the connection that owns it.
  _actionSignal = g_dbus_connection_signal_subscribe(_bus, kService, kInterface, "ActionInvoked", kPath, nullptr,
      G_DBUS_SIGNAL_FLAGS_NONE, +[](GDBusConnection *, const char *, const char *, const char *, const char *,
                                     GVariant *parameters, gpointer data) {
        if (!g_variant_is_of_type(parameters, G_VARIANT_TYPE("(us)"))) return;
        guint32 id = 0;
        const char *action = nullptr;
        g_variant_get(parameters, "(u&s)", &id, &action);
        static_cast<CallNotification *>(data)->invoked(id, action);
      }, this, nullptr);
  _closedSignal = g_dbus_connection_signal_subscribe(_bus, kService, kInterface, "NotificationClosed", kPath, nullptr,
      G_DBUS_SIGNAL_FLAGS_NONE, +[](GDBusConnection *, const char *, const char *, const char *, const char *,
                                     GVariant *parameters, gpointer data) {
        if (!g_variant_is_of_type(parameters, G_VARIANT_TYPE("(uu)"))) return;
        guint32 id = 0, reason = 0;
        g_variant_get(parameters, "(uu)", &id, &reason);
        static_cast<CallNotification *>(data)->closed(id);
      }, this, nullptr);
}

CallNotification::~CallNotification() {
  close();
  _alive.reset();
  if (_bus) {
    g_dbus_connection_signal_unsubscribe(_bus, _actionSignal);
    g_dbus_connection_signal_unsubscribe(_bus, _closedSignal);
    g_object_unref(_bus);
  }
}

void CallNotification::showIncoming(const std::string &name, const std::string &status, GdkTexture *userpic) {
  if (_dismissed) return;
  _state = State::Incoming;
  if (_userpic != userpic) _shown.clear();
  g_set_object(&_userpic, userpic);
  send(name, status);
}

void CallNotification::showOngoing(const std::string &name, const std::string &status) {
  if (_dismissed || _state == State::None) return;
  _state = State::Ongoing;
  send(name, status);
}

void CallNotification::close() {
  _state = State::None;
  _dismissed = false;
  _shown.clear();
  g_clear_object(&_userpic);
  // A notification still being shown is closed once its id is known.
  if (_inFlight) return;
  if (_bus && _id) {
    g_dbus_connection_call(_bus, kService, kPath, kInterface, "CloseNotification", g_variant_new("(u)", _id),
        nullptr, G_DBUS_CALL_FLAGS_NONE, -1, nullptr, nullptr, nullptr);
  }
  _id = 0;
}

void CallNotification::send(const std::string &name, const std::string &status) {
  if (!_bus) return;
  const auto incoming = _state == State::Incoming;
  const auto shown = std::to_string(int(_state)) + '\n' + name + '\n' + status;
  if (shown == _shown) return;
  _shown = shown;
  _name = name;
  _status = status;
  if (_inFlight) {
    // Replaces the notification once the shell has told its id.
    _resend = true;
    return;
  }
  _inFlight = true;
  _resend = false;

  auto *actions = g_variant_builder_new(G_VARIANT_TYPE_STRING_ARRAY);
  // A tap on the notification itself brings up the call window (after unlocking).
  g_variant_builder_add(actions, "s", "default");
  g_variant_builder_add(actions, "s", "");
  const auto action = [&](const char *id, const std::string &label) {
    g_variant_builder_add(actions, "s", id);
    g_variant_builder_add(actions, "s", label.c_str());
  };
  if (incoming) {
    action(kDecline, Tr("lng_call_decline"));
    action(kAccept, Tr("lng_call_accept"));
  } else {
    action(kHangup, Tr("lng_call_end_call"));
  }
  auto *hints = g_variant_builder_new(G_VARIANT_TYPE_VARDICT);
  g_variant_builder_add(hints, "{sv}", "desktop-entry", g_variant_new_string(kAppId));
  g_variant_builder_add(hints, "{sv}", "category", g_variant_new_string(incoming ? "call.incoming" : "call"));
  // Critical: wakes the screen and stays until the call is answered or over.
  g_variant_builder_add(hints, "{sv}", "urgency", g_variant_new_byte(incoming ? 2 : 1));
  // The buttons answer the call, the notification is replaced or closed here.
  g_variant_builder_add(hints, "{sv}", "resident", g_variant_new_boolean(TRUE));
  // The call rings by itself (Ringer): no sound or vibration of the notification's own.
  // (Not suppress-sound: Phosh takes it for vibration.)
  g_variant_builder_add(hints, "{sv}", "x-phosh-fb-profile", g_variant_new_string("none"));
  if (_userpic != nullptr) {
    g_variant_builder_add(hints, "{sv}", "image-data", ImageData(_userpic));
  }

  using Pending = std::pair<CallNotification *, std::weak_ptr<char>>;
  // Notify can already have reached the shell when a call ends. Keep its reply instead of cancelling it:
  // otherwise a notification can remain on the lock screen with no owner left to close it.
  g_dbus_connection_call(_bus, kService, kPath, kInterface, "Notify",
      g_variant_new("(susssasa{sv}i)", "Contrail", _id, kAppId, name.c_str(), status.c_str(), actions, hints, 0),
      G_VARIANT_TYPE("(u)"), G_DBUS_CALL_FLAGS_NONE, -1, nullptr,
      +[](GObject *source, GAsyncResult *result, gpointer data) {
        const auto pending = std::unique_ptr<Pending>(static_cast<Pending *>(data));
        auto *reply = g_dbus_connection_call_finish(G_DBUS_CONNECTION(source), result, nullptr);
        guint32 id = 0;
        if (reply) { g_variant_get(reply, "(u)", &id); g_variant_unref(reply); }
        if (!pending->second.expired()) pending->first->sent(id);
        else if (id) g_dbus_connection_call(G_DBUS_CONNECTION(source), kService, kPath, kInterface,
            "CloseNotification", g_variant_new("(u)", id), nullptr, G_DBUS_CALL_FLAGS_NONE, -1, nullptr, nullptr, nullptr);
      }, new Pending(this, _alive));
  g_variant_builder_unref(actions);
  g_variant_builder_unref(hints);
}

void CallNotification::sent(guint32 id) {
  _inFlight = false;
  if (_state == State::None) {
    // Closed meanwhile.
    _id = id;
    close();
    return;
  }
  _id = id;
  if (_resend) {
    _shown.clear();
    send(_name, _status);
  }
}

void CallNotification::invoked(guint32 id, const char *action) {
  if (!id || id != _id || !action) return;
  if (DebugMode()) g_message("Call notification: %s", action);
  const auto is = [&](const char *name) { return g_strcmp0(action, name) == 0; };
  // Not within the signal: answering or hanging up replaces or closes this notification.
  if (is(kAccept) && _callbacks.accept) _callbacks.accept();
  else if (is(kDecline) && _callbacks.decline) _callbacks.decline();
  else if (is(kHangup) && _callbacks.hangup) _callbacks.hangup();
  else if (is("default") && _callbacks.open) _callbacks.open();
}

void CallNotification::closed(guint32 id) {
  if (!id || id != _id) return;
  // Swiped away: the call goes on in the app, without coming back here.
  _id = 0;
  _dismissed = true;
}

} // namespace Contrail
