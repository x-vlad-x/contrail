#include "accounts.hpp"
#include "app.hpp"
#include "call_media.hpp"
#include "debug.hpp"
#include "local_state.hpp"
#include "main_window.hpp"
#include "notifications.hpp"
#include "td/session.hpp"
#include "td/strings.hpp"
#include "test_hooks.hpp"
#include "updates.hpp"

#include <glib-unix.h>
#include <unistd.h>

#include <cerrno>
#include <cstring>
#include <optional>
#include <string>
#include <utility>

namespace Contrail {
namespace {

// Set by the process for the one it starts in its place (RestartWithoutWindow): it comes up without the window.
constexpr char kRestartedChat[] = "CONTRAIL_RESTARTED_CHAT";
constexpr char kRestartedNotifications[] = "CONTRAIL_RESTARTED_NOTIFICATIONS";

struct Program {
  AdwApplication *application = nullptr;
  std::unique_ptr<MainWindow> window;
  std::unique_ptr<Accounts> accounts;
  bool quitting = false;
  // What starts once the application has quit: this program again without the window, or the version installed
  // over it, with the window.
  enum class Restart { None, WithoutWindow, Update } restart = Restart::None;
  std::optional<std::string> restartedChat;  // This process was started so: the window's chat, possibly empty.
};

Program &Instance() {
  static Program program;
  return program;
}

void StartAccounts() {
  auto &program = Instance();
  // The language Contrail 0.3 used, if this one came after it; otherwise the system's.
  const auto chosen = ChosenLanguage();
  const auto language = chosen.empty() ? SystemLanguage() : chosen;
  SetLanguage(language);
  // Every account's TDLib client starts now; the window shows the one that was active.
  program.accounts = std::make_unique<Accounts>(*program.window, language);
  GetApp().accounts = program.accounts.get();
}

void Activate(GApplication *) {
  auto &program = Instance();
  if (!program.window) {
    LoadApplicationStyle();
    WatchSurfaces();
    Td::SetUpLog(Td::DataDirectory());
    UpdateWatch::Instance().start();
    program.window = std::make_unique<MainWindow>(GTK_APPLICATION(program.application));
    GetApp().window = program.window.get();
#ifdef CONTRAIL_TEST_HOOKS
    if (DebugMode()) RegisterDebugActions(G_APPLICATION(program.application), *program.window);
#endif
    StartAccounts();
    if (const auto chat = std::exchange(program.restartedChat, std::nullopt)) {
      // Before GTK has put anything on the screen: the GPU's driver isn't set up at all.
      program.window->startWithoutWindow(*chat);
      return;
    }
  }
  program.window->present();
}

// tg:// and t.me links from the desktop entry (Exec=contrail -- %u) and other apps, as 0.3.1 took them.
void Open(GApplication *application, GFile **files, int count, const char *) {
  Activate(application);
  for (auto i = 0; i != count; ++i) {
    auto *uri = g_file_get_uri(files[i]);
    if (uri) Instance().window->openLinkWhenReady(uri);
    g_free(uri);
  }
}

void Shutdown(GApplication *) {
  auto &program = Instance();
  program.quitting = true;
  // Closes every TDLib client properly: a database must not be left in the middle of a write.
  if (program.window) program.window->detach();
  GetApp().accounts = nullptr;
  program.accounts.reset();
  Td::ClearCachedDatabaseKey();
  GetApp().window = nullptr;
  program.window.reset();
  Calls::WaitForStoppedMedia();
}

// FuriOS sets GSK_RENDERER=gl for its whole session. On the FLX1s+ GTK's Vulkan renderer runs on the same Mali
// driver (libhybris) and is faster: the worst frame when a chat opens is about half, scrolling has fewer long
// frames, and it takes ~15 MB less memory. So on libhybris Contrail asks for Vulkan unless the user chose otherwise
// with CONTRAIL_GSK_RENDERER (for example "gl"). If Vulkan can't start, GTK falls back to its other renderers.
void ChooseRenderer() {
  if (const auto chosen = g_getenv("CONTRAIL_GSK_RENDERER")) {
    g_setenv("GSK_RENDERER", chosen, TRUE);
    return;
  }
  const auto session = g_getenv("GSK_RENDERER");
  if (!session || (g_strcmp0(session, "gl") != 0 && g_strcmp0(session, "ngl") != 0)) return;
  const auto vendors = g_getenv("__EGL_VENDOR_LIBRARY_FILENAMES");
  // A Flatpak doesn't get that variable; the phone's driver comes into it as the GL extension "hybris".
  const auto hybris = (vendors && strstr(vendors, "libhybris")) ||
                      g_file_test("/usr/lib/aarch64-linux-gnu/GL/hybris", G_FILE_TEST_IS_DIR);
  if (!hybris) return;
  g_setenv("GSK_RENDERER", "vulkan", TRUE);
  g_message("renderer: Vulkan instead of the session's %s (libhybris)", session);
}

// The phone's V4L2 video decoders take videos they can't decode: an H.264 one 722 pixels wide failed with
// "unsupported pixel format" and the viewer said it couldn't open it. FFmpeg's decoders (gst-libav) play them all, so
// GStreamer gets them first, unless the user set GST_PLUGIN_FEATURE_RANK.
void ChooseVideoDecoders() {
  if (g_getenv("GST_PLUGIN_FEATURE_RANK")) return;
  g_setenv("GST_PLUGIN_FEATURE_RANK",
           "v4l2h263dec:NONE,v4l2h264dec:NONE,v4l2h265dec:NONE,v4l2mpeg2dec:NONE,v4l2mpeg4dec:NONE,"
           "v4l2vp8dec:NONE,v4l2vp9dec:NONE,v4l2av1dec:NONE", TRUE);
}

gboolean Quit(gpointer) {
  // A signal to stop wins over a restart already asked for.
  Instance().restart = Program::Restart::None;
  g_application_quit(G_APPLICATION(Instance().application));
  return G_SOURCE_REMOVE;
}

}  // namespace

void RestartWithoutWindow(const std::string &chat, const std::string &notifications) {
  auto &program = Instance();
  if (program.quitting || program.restart != Program::Restart::None) return;
  // The same program, wherever it is: inside a Flatpak or a package.
  if (access("/proc/self/exe", X_OK) != 0) {
    g_message("background: no restart, the program can't be started again: %s", g_strerror(errno));
    return;
  }
  g_setenv(kRestartedChat, chat.c_str(), TRUE);
  g_setenv(kRestartedNotifications, notifications.c_str(), TRUE);
  program.restart = Program::Restart::WithoutWindow;
  g_message("background: starting again without the window");
  g_application_quit(G_APPLICATION(program.application));
}

void RestartIntoUpdate() {
  auto &program = Instance();
  if (program.quitting || program.restart != Program::Restart::None) {
    g_message("update: no restart, the application is quitting already");
    return;
  }
  program.restart = Program::Restart::Update;
  g_application_quit(G_APPLICATION(program.application));
}

}  // namespace Contrail

int main(int argc, char **argv) {
  using namespace Contrail;
  auto &program = Instance();
  ChooseRenderer();
  ChooseVideoDecoders();
  // Started again in the background: what the last process left. Nothing it starts should take these along.
  if (const auto chat = g_getenv(kRestartedChat)) {
    program.restartedChat = chat;
    g_unsetenv(kRestartedChat);
  }
  if (const auto notifications = g_getenv(kRestartedNotifications)) {
    Notifier::TakeOver(notifications);
    g_unsetenv(kRestartedNotifications);
  }
  g_set_prgname(kAppId);
  g_set_application_name(kAppName);
  program.application = adw_application_new(kAppId, G_APPLICATION_HANDLES_OPEN);
  g_signal_connect(program.application, "activate", G_CALLBACK(Activate), nullptr);
  g_signal_connect(program.application, "open", G_CALLBACK(Open), nullptr);
  g_signal_connect(program.application, "shutdown", G_CALLBACK(Shutdown), nullptr);
  // Ctrl+C and SIGTERM close TDLib cleanly too.
  g_unix_signal_add(SIGTERM, Quit, nullptr);
  g_unix_signal_add(SIGINT, Quit, nullptr);
  const auto result = g_application_run(G_APPLICATION(program.application), argc, argv);
  g_object_unref(program.application);
  // TDLib has closed its database and the D-Bus name is free.
  if (program.restart == Program::Restart::Update) {
    if (StartUpdatedProgram()) return result;
    // Rather this version again (in the Flatpak its files stay while it runs), with its window, than nothing.
    g_warning("update: the new version didn't start, this one starts again");
    if (!StartProgramAgain(false)) g_critical("update: nothing could be started again");
  } else if (program.restart == Program::Restart::WithoutWindow) {
    // By its own path: started through /proc/self/exe its threads would all be named "exe". Once a package upgrade
    // replaced it, the version installed: this one's libraries are gone with it.
    if (!StartProgramAgain(false)) g_critical("background: nothing could be started again");
  }
  return result;
}
