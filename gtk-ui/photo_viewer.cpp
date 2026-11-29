#include "photo_viewer.hpp"

#include "app.hpp"
#include "chat_view.hpp"
#include "main_window.hpp"
#include "picture_decode.hpp"
#include "td/dates.hpp"
#include "td/strings.hpp"
#include "zoom_view.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <map>
#include <memory>
#include <utility>
#include <vector>

namespace Contrail {
namespace {

namespace api = Td::api;

constexpr auto kDownloadPriority = 32;
constexpr auto kSearchHalf = 8;
constexpr auto kGalleryLimit = 48;
constexpr auto kViewerKey = "contrail-viewer";
std::atomic<int> TexturesAlive = 0;

struct MediaFile {
  Td::FileId id = 0;
  int width = 0;
  int height = 0;
  std::string path;
};

MediaFile FileOf(const api::file &file, int width, int height) {
  return {file.id_, width, height,
          file.local_ && file.local_->is_downloading_completed_ ? file.local_->path_ : std::string()};
}

struct Media {
  std::vector<MediaFile> pictures;  // Smallest first.
  MediaFile video;
  std::string mini;
  std::string filename;
  std::string caption;
  int date = 0;
  bool canSave = false;

  [[nodiscard]] const MediaFile &original() const { return video.id ? video : pictures.back(); }
  [[nodiscard]] bool hasFile() const { return video.id || !pictures.empty(); }
};

Media PhotoOf(const api::message &message, const api::photo &photo) {
  auto result = Media{.date = message.date_, .canSave = message.can_be_saved_ && !message.self_destruct_type_};
  for (const auto &size : photo.sizes_) {
    if (size && size->photo_) result.pictures.push_back(FileOf(*size->photo_, size->width_, size->height_));
  }
  std::stable_sort(result.pictures.begin(), result.pictures.end(), [](const MediaFile &a, const MediaFile &b) {
    return std::int64_t(a.width) * a.height < std::int64_t(b.width) * b.height;
  });
  if (photo.minithumbnail_) result.mini = photo.minithumbnail_->data_;
  if (message.content_ && message.content_->get_id() == api::messagePhoto::ID) {
    const auto &content = static_cast<const api::messagePhoto &>(*message.content_);
    if (content.caption_) result.caption = content.caption_->text_;
  }
  return result;
}

Media MediaOf(const api::message &message) {
  if (!message.content_ || message.self_destruct_type_ || message.sending_state_ || message.scheduling_state_) return {};
  if (message.content_->get_id() == api::messagePhoto::ID) {
    const auto &photo = static_cast<const api::messagePhoto &>(*message.content_);
    // A swipe must never reveal media the sender hid behind a spoiler.
    if (photo.photo_ && !photo.has_spoiler_ && !photo.is_secret_) return PhotoOf(message, *photo.photo_);
  } else if (message.content_->get_id() == api::messageVideo::ID) {
    const auto &content = static_cast<const api::messageVideo &>(*message.content_);
    if (content.has_spoiler_ || content.is_secret_ || !content.video_ || !content.video_->video_) return {};
    const auto &video = *content.video_;
    auto result = Media{.video = FileOf(*video.video_, video.width_, video.height_), .filename = video.file_name_,
                        .date = message.date_, .canSave = message.can_be_saved_};
    if (video.minithumbnail_) result.mini = video.minithumbnail_->data_;
    if (content.caption_) result.caption = content.caption_->text_;
    return result;
  }
  return {};
}

struct Viewer {
  explicit Viewer(ChatView &chat) : chat(chat) {}
  ~Viewer();
  ChatView &chat;
  GtkWidget *page = nullptr;
  GtkWidget *zoom = nullptr;
  GtkWidget *top = nullptr;
  GtkWidget *bottom = nullptr;
  GtkWidget *previous = nullptr;
  GtkWidget *next = nullptr;
  GtkWidget *save = nullptr;
  GtkWidget *jump = nullptr;
  GtkWidget *external = nullptr;
  GtkWidget *date = nullptr;
  GtkWidget *caption = nullptr;
  GtkWidget *spinner = nullptr;
  GtkWidget *error = nullptr;
  GtkWidget *controls = nullptr;
  GtkMediaStream *stream = nullptr;
  GdkSurface *videoSurface = nullptr;
  GCancellable *decode = nullptr;
  Td::Lifetime lifetime;
  std::map<std::int64_t, Media> items;
  std::int64_t message = 0;
  std::int64_t older = 0;
  std::int64_t newer = 0;
  unsigned generation = 0;
  int shown = -1;
  int decoding = -1;
  int pending = 0;
  bool canGoOlder = false;
  bool canGoNewer = false;
  bool searching = false;
  bool gallery = false;
  bool panels = true;
  bool closed = false;
  std::vector<bool> failed;

  [[nodiscard]] const Media &media() const { return items.at(message); }
  [[nodiscard]] Td::Store &store() const { return chat.store(); }
};

Viewer *Shown = nullptr;

Viewer::~Viewer() {
  if (Shown == this) Shown = nullptr;
  if (decode) g_cancellable_cancel(decode);
  g_clear_object(&decode);
  if (stream) {
    g_signal_handlers_disconnect_by_data(stream, this);
    if (videoSurface) gtk_media_stream_unrealize(stream, videoSurface);
  }
  g_clear_object(&stream);
  g_clear_object(&videoSurface);
}

GdkTexture *Counted(GdkTexture *texture) {
  if (!texture) return nullptr;
  ++TexturesAlive;
  g_object_weak_ref(G_OBJECT(texture), +[](gpointer, GObject *) { --TexturesAlive; }, nullptr);
  return texture;
}

std::string CompletePath(const Viewer &viewer, const MediaFile &file) {
  if (const auto known = viewer.store().file(file.id)) return known->complete ? known->path : std::string();
  return file.path;
}

void ResetMedia(Viewer &viewer) {
  ++viewer.generation;
  if (viewer.decode) g_cancellable_cancel(viewer.decode);
  g_clear_object(&viewer.decode);
  if (viewer.stream) {
    g_signal_handlers_disconnect_by_data(viewer.stream, &viewer);
    if (viewer.videoSurface) gtk_media_stream_unrealize(viewer.stream, viewer.videoSurface);
  }
  g_clear_object(&viewer.videoSurface);
  gtk_media_controls_set_media_stream(GTK_MEDIA_CONTROLS(viewer.controls), nullptr);
  gtk_widget_set_visible(viewer.controls, FALSE);
  ZoomViewSetPhoto(viewer.zoom, nullptr, 1, 1);
  g_clear_object(&viewer.stream);
}

void Close(Viewer &viewer) {
  if (viewer.closed) return;
  viewer.closed = true;
  Shown = nullptr;
  viewer.lifetime.reset();
  ZoomViewSetNavigation(viewer.zoom, {}, {});
  ResetMedia(viewer);
  viewer.chat.window().hideMediaPage(viewer.page);
}

void UpdatePanels(Viewer &viewer) {
  gtk_widget_set_visible(viewer.top, viewer.panels);
  gtk_widget_set_visible(viewer.bottom, viewer.panels && (!viewer.media().caption.empty() || viewer.stream));
  const auto at = viewer.items.find(viewer.message);
  gtk_widget_set_visible(viewer.previous, viewer.panels && (at != viewer.items.begin() || viewer.canGoOlder));
  gtk_widget_set_visible(viewer.next, viewer.panels && (std::next(at) != viewer.items.end() || viewer.canGoNewer));
}

void Loading(Viewer &viewer, bool loading) {
  gtk_widget_set_visible(viewer.spinner, loading);
  gtk_spinner_set_spinning(GTK_SPINNER(viewer.spinner), loading);
}

void ShowBest(Viewer &viewer);

struct DecodePhoto {
  unsigned generation;
  std::string path;
};

void Decoded(GObject *source, GAsyncResult *result, gpointer) {
  auto *task = G_TASK(result);
  auto *texture = static_cast<GdkTexture *>(g_task_propagate_pointer(task, nullptr));
  auto *page = gtk_widget_get_parent(GTK_WIDGET(source));
  auto *viewer = page ? static_cast<Viewer *>(g_object_get_data(G_OBJECT(page), kViewerKey)) : nullptr;
  const auto *job = static_cast<const DecodePhoto *>(g_task_get_task_data(task));
  if (viewer && !viewer->closed && viewer->generation == job->generation) {
    const auto index = std::exchange(viewer->decoding, -1);
    if (texture) {
      viewer->shown = index;
      ZoomViewSetTexture(viewer->zoom, texture);
    } else {
      viewer->failed[index] = true;
    }
    ShowBest(*viewer);
  }
  g_clear_object(&texture);
}

void ShowVideo(Viewer &viewer) {
  const auto &video = viewer.media().video;
  if (viewer.stream) return;
  const auto path = CompletePath(viewer, video);
  if (path.empty()) return;
  gtk_widget_set_visible(viewer.external, viewer.media().canSave);
  auto *stream = gtk_media_file_new_for_filename(path.c_str());
  viewer.stream = stream;
  if (auto *native = gtk_widget_get_native(viewer.zoom)) {
    if (auto *surface = gtk_native_get_surface(native)) {
      viewer.videoSurface = GDK_SURFACE(g_object_ref(surface));
      gtk_media_stream_realize(stream, surface);
    }
  }
  ZoomViewSetVideo(viewer.zoom, stream, video.width, video.height);
  gtk_media_controls_set_media_stream(GTK_MEDIA_CONTROLS(viewer.controls), stream);
  gtk_widget_set_visible(viewer.controls, TRUE);
  Loading(viewer, FALSE);
  g_signal_connect(stream, "notify::error", G_CALLBACK(+[](GtkMediaStream *s, GParamSpec *, Viewer *viewer) {
    gtk_widget_set_visible(viewer->error, gtk_media_stream_get_error(s) != nullptr);
  }), &viewer);
  gtk_widget_set_visible(viewer.error, gtk_media_stream_get_error(stream) != nullptr);
  UpdatePanels(viewer);
}

// Keep only the current picture decoded. Better sizes replace the preview without changing its zoom.
void ShowBest(Viewer &viewer) {
  if (viewer.media().video.id) {
    ShowVideo(viewer);
    return;
  }
  if (viewer.decoding >= 0) return;
  const auto &pictures = viewer.media().pictures;
  for (auto index = int(pictures.size()) - 1; index > viewer.shown; --index) {
    if (viewer.failed[index]) continue;
    auto path = CompletePath(viewer, pictures[index]);
    if (path.empty()) continue;
    viewer.decoding = index;
    auto *task = g_task_new(viewer.zoom, viewer.decode, Decoded, nullptr);
    g_task_set_task_data(task, new DecodePhoto{viewer.generation, std::move(path)},
                         +[](gpointer data) { delete static_cast<DecodePhoto *>(data); });
    g_task_run_in_thread(task, +[](GTask *task, gpointer, gpointer data, GCancellable *cancellable) {
      const auto &job = *static_cast<DecodePhoto *>(data);
      auto *pixbuf = DecodePictureFile(job.path.c_str(), 0, 0, DecodeOptions{.cancellable = cancellable});
      g_task_return_pointer(task, pixbuf ? Counted(TextureFromPixbuf(pixbuf)) : nullptr, g_object_unref);
    });
    g_object_unref(task);
    return;
  }
  const auto waiting = CompletePath(viewer, pictures.back()).empty();
  Loading(viewer, waiting);
  gtk_widget_set_visible(viewer.error, !waiting && viewer.shown < 0);
}

void Display(Viewer &viewer, std::int64_t message) {
  ResetMedia(viewer);
  viewer.message = message;
  viewer.shown = viewer.decoding = -1;
  const auto &media = viewer.media();
  const auto &file = media.original();
  viewer.failed.assign(media.pictures.size(), false);
  viewer.decode = g_cancellable_new();
  gtk_label_set_text(GTK_LABEL(viewer.date), Td::FormatListDate(media.date).c_str());
  gtk_label_set_text(GTK_LABEL(viewer.caption), media.caption.c_str());
  gtk_widget_set_visible(viewer.caption, !media.caption.empty());
  gtk_widget_set_sensitive(viewer.save, media.canSave);
  gtk_widget_set_visible(viewer.jump, viewer.gallery);
  gtk_widget_set_visible(viewer.external, FALSE);
  gtk_widget_set_visible(viewer.error, FALSE);
  Loading(viewer, TRUE);
  ZoomViewSetPhoto(viewer.zoom, nullptr, file.width, file.height);
  if (!media.mini.empty()) {
    auto *bytes = g_bytes_new(media.mini.data(), media.mini.size());
    if (auto *texture = Counted(gdk_texture_new_from_bytes(bytes, nullptr))) {
      ZoomViewSetTexture(viewer.zoom, texture);
      g_object_unref(texture);
    }
    g_bytes_unref(bytes);
  }
  UpdatePanels(viewer);
  ShowBest(viewer);
  if (CompletePath(viewer, file).empty()) {
    viewer.store().download(file.id, kDownloadPriority,
        [&viewer, token = viewer.lifetime.token(), generation = viewer.generation](api::error &) {
          if (token.expired() || viewer.generation != generation) return;
          Loading(viewer, FALSE);
          gtk_widget_set_visible(viewer.error, TRUE);
        });
  }
}

void Search(Viewer &viewer, int direction);

void Move(Viewer &viewer, int direction) {
  const auto at = viewer.items.find(viewer.message);
  const auto target = direction < 0
      ? (at == viewer.items.begin() ? viewer.items.end() : std::prev(at))
      : std::next(at);
  if (target != viewer.items.end()) {
    viewer.pending = 0;
    Display(viewer, target->first);
    return;
  }
  if (direction < 0 ? !viewer.canGoOlder : !viewer.canGoNewer) return;
  viewer.pending = direction;
  if (!viewer.searching) Search(viewer, direction);
}

void TrimGallery(Viewer &viewer) {
  while (viewer.items.size() > kGalleryLimit) {
    if (viewer.message - viewer.items.begin()->first > viewer.items.rbegin()->first - viewer.message) {
      viewer.items.erase(viewer.items.begin());
      viewer.older = viewer.items.begin()->first;
      viewer.canGoOlder = true;
    } else {
      viewer.items.erase(std::prev(viewer.items.end()));
      viewer.newer = viewer.items.rbegin()->first;
      viewer.canGoNewer = true;
    }
  }
}

// Initial search surrounds the tapped message, including its album and its topic. Further pages ask only
// when the user reaches either edge. Keep ids as cursors even if their media is hidden by a spoiler.
void Search(Viewer &viewer, int direction) {
  viewer.searching = true;
  const auto from = direction == 0 ? viewer.message : direction < 0 ? viewer.older : viewer.newer;
  auto topic = viewer.chat.topic()
      ? api::make_object<api::messageTopicForum>(viewer.chat.topic()) : nullptr;
  viewer.store().client().request<api::foundChatMessages>(
      api::make_object<api::searchChatMessages>(viewer.chat.chat(), std::move(topic), std::string(), nullptr,
          from, direction < 0 ? 0 : -kSearchHalf, 2 * kSearchHalf + 1,
          api::make_object<api::searchMessagesFilterPhotoAndVideo>()),
      viewer.lifetime, [&viewer, from, direction](api::foundChatMessages &result) {
        auto oldest = from;
        auto newest = from;
        for (const auto &message : result.messages_) {
          if (!message) continue;
          oldest = std::min(oldest, message->id_);
          newest = std::max(newest, message->id_);
          if (viewer.items.contains(message->id_)) continue;
          auto media = MediaOf(*message);
          if (media.hasFile()) viewer.items.emplace(message->id_, std::move(media));
        }
        if (direction <= 0) {
          const auto continuation = result.next_from_message_id_;
          viewer.older = continuation && continuation < oldest ? continuation : oldest;
          viewer.canGoOlder = continuation != 0 && (direction == 0 || viewer.older < from);
        }
        if (direction >= 0) {
          viewer.newer = newest;
          viewer.canGoNewer = newest > from;
        }
        viewer.searching = false;
        if (const auto pending = std::exchange(viewer.pending, 0)) {
          const auto at = viewer.items.find(viewer.message);
          if (pending < 0 ? at != viewer.items.begin() : std::next(at) != viewer.items.end()) Move(viewer, pending);
        }
        TrimGallery(viewer);
        UpdatePanels(viewer);
      }, [&viewer](api::error &) {
        viewer.searching = false;
        viewer.pending = 0;
        UpdatePanels(viewer);
      });
}

void TogglePanels(Viewer &viewer) {
  viewer.panels = !viewer.panels;
  UpdatePanels(viewer);
}

void Swipe(Viewer &viewer, double dx, double dy) {
  if (std::abs(dx) > std::abs(dy) * 1.25 && std::abs(dx) > 55.) {
    Move(viewer, dx < 0. ? 1 : -1);
  } else if (dy > 65. && dy > std::abs(dx) * 1.25) {
    Close(viewer);
  }
}

void MakePage(Viewer &viewer) {
  viewer.page = gtk_overlay_new();
  gtk_widget_add_css_class(viewer.page, "photo-viewer");
  gtk_widget_set_focusable(viewer.page, TRUE);
  viewer.zoom = ZoomViewNew();
  gtk_overlay_set_child(GTK_OVERLAY(viewer.page), viewer.zoom);
  const auto overlay = [&](GtkWidget *widget, GtkAlign h, GtkAlign v) {
    gtk_widget_set_halign(widget, h);
    gtk_widget_set_valign(widget, v);
    gtk_overlay_add_overlay(GTK_OVERLAY(viewer.page), widget);
  };

  viewer.top = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
  gtk_widget_add_css_class(viewer.top, "viewer-panel");
  auto *back = MakeIconButton("go-previous-symbolic", Tr("lng_go_back").c_str(), "flat");
  gtk_box_append(GTK_BOX(viewer.top), back);
  OnClicked(back, [&viewer] { Close(viewer); });
  viewer.date = gtk_label_new(nullptr);
  gtk_widget_set_hexpand(viewer.date, TRUE);
  gtk_label_set_ellipsize(GTK_LABEL(viewer.date), PANGO_ELLIPSIZE_END);
  gtk_box_append(GTK_BOX(viewer.top), viewer.date);
  viewer.jump = MakeIconButton("contrail-chats-symbolic", Tr("lng_context_to_msg").c_str(), "flat");
  gtk_box_append(GTK_BOX(viewer.top), viewer.jump);
  OnClicked(viewer.jump, [&viewer] {
    auto &chat = viewer.chat;
    const auto id = viewer.message;
    Close(viewer);
    chat.showAt(id);
  });
  viewer.external = MakeIconButton("document-open-symbolic",
      Translated("Open in another app", "Открыть в другом приложении", "Відкрити в іншій програмі").c_str(), "flat");
  gtk_box_append(GTK_BOX(viewer.top), viewer.external);
  OnClicked(viewer.external, [&viewer] {
    const auto path = CompletePath(viewer, viewer.media().video);
    if (!path.empty()) OpenPath(path);
  });
  viewer.save = MakeIconButton("document-save-symbolic", Tr("lng_mediaview_save_as").c_str(), "flat");
  gtk_box_append(GTK_BOX(viewer.top), viewer.save);
  OnClicked(viewer.save, [&viewer] {
    const auto &media = viewer.media();
    if (media.canSave) {
      const auto &file = media.original();
      viewer.chat.saveMedia(file.id, file.path, media.filename, !media.video.id);
    }
  });
  overlay(viewer.top, GTK_ALIGN_FILL, GTK_ALIGN_START);

  viewer.bottom = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
  gtk_widget_add_css_class(viewer.bottom, "viewer-panel");
  viewer.caption = gtk_label_new(nullptr);
  gtk_label_set_wrap(GTK_LABEL(viewer.caption), TRUE);
  gtk_label_set_lines(GTK_LABEL(viewer.caption), 3);
  gtk_label_set_ellipsize(GTK_LABEL(viewer.caption), PANGO_ELLIPSIZE_END);
  gtk_box_append(GTK_BOX(viewer.bottom), viewer.caption);
  viewer.controls = gtk_media_controls_new(nullptr);
  gtk_box_append(GTK_BOX(viewer.bottom), viewer.controls);
  overlay(viewer.bottom, GTK_ALIGN_FILL, GTK_ALIGN_END);

  const auto arrow = [&](const char *icon, const char *title, int direction, GtkAlign side) {
    auto *button = MakeIconButton(icon, title, "circular");
    gtk_widget_add_css_class(button, "viewer-arrow");
    overlay(button, side, GTK_ALIGN_CENTER);
    OnClicked(button, [&viewer, direction] { Move(viewer, direction); });
    return button;
  };
  viewer.previous = arrow("go-previous-symbolic", Translated("Previous", "Предыдущее", "Попереднє").c_str(), -1, GTK_ALIGN_START);
  viewer.next = arrow("go-next-symbolic", Translated("Next", "Следующее", "Наступне").c_str(), 1, GTK_ALIGN_END);

  viewer.spinner = gtk_spinner_new();
  gtk_widget_set_size_request(viewer.spinner, 32, 32);
  gtk_widget_set_can_target(viewer.spinner, FALSE);
  overlay(viewer.spinner, GTK_ALIGN_CENTER, GTK_ALIGN_CENTER);
  viewer.error = gtk_label_new(Translated("Couldn't open media", "Не удалось открыть медиа", "Не вдалося відкрити медіа").c_str());
  gtk_widget_add_css_class(viewer.error, "viewer-panel");
  overlay(viewer.error, GTK_ALIGN_CENTER, GTK_ALIGN_CENTER);

  auto *keys = gtk_event_controller_key_new();
  gtk_event_controller_set_propagation_phase(keys, GTK_PHASE_CAPTURE);
  Connect<gboolean(GtkEventControllerKey *, guint, guint, GdkModifierType)>(
      keys, "key-pressed", [&viewer](GtkEventControllerKey *, guint key, guint, GdkModifierType) -> gboolean {
        if (key == GDK_KEY_Escape) Close(viewer);
        else if (key == GDK_KEY_Left) Move(viewer, -1);
        else if (key == GDK_KEY_Right) Move(viewer, 1);
        else if (key == GDK_KEY_space && viewer.stream && gtk_widget_has_focus(viewer.page)) {
          if (gtk_media_stream_get_playing(viewer.stream)) gtk_media_stream_pause(viewer.stream);
          else gtk_media_stream_play(viewer.stream);
        }
        else return FALSE;
        return TRUE;
      });
  gtk_widget_add_controller(viewer.page, keys);
  ZoomViewSetNavigation(viewer.zoom, [&viewer] { TogglePanels(viewer); },
                         [&viewer](double dx, double dy) { Swipe(viewer, dx, dy); });
}

}  // namespace

void ShowPhotoViewer(ChatView &chat, const api::message &message, const api::photo &photo, bool sponsored) {
  auto media = PhotoOf(message, photo);
  if (!media.hasFile() || !chat.window().widget()) return;
  if (Shown) Close(*Shown);
  auto data = std::make_unique<Viewer>(chat);
  auto &viewer = *data;
  viewer.items.emplace(message.id_, std::move(media));
  viewer.message = viewer.older = viewer.newer = message.id_;
  viewer.gallery = !sponsored && !message.self_destruct_type_ && !message.sending_state_ && message.id_ > 0
      && message.content_ && message.content_->get_id() == api::messagePhoto::ID;
  viewer.canGoNewer = viewer.canGoOlder = viewer.gallery;
  MakePage(viewer);
  auto *raw = AttachData(viewer.page, kViewerKey, std::move(data));
  Shown = raw;
  chat.window().showMediaPage(raw->page);
  chat.store().onFile([raw](const Td::File &file) {
    if (!file.complete) return;
    const auto &media = raw->media();
    if (file.id == media.video.id || std::ranges::any_of(media.pictures, [&](const MediaFile &image) {
          return image.id == file.id;
        })) ShowBest(*raw);
  }, raw->lifetime);
  Display(*raw, message.id_);
  if (raw->gallery) Search(*raw, 0);
}

void ClosePhotoViewer(ChatView &chat) {
  if (Shown && &Shown->chat == &chat) Close(*Shown);
}

void PhotoViewerDebug(MainWindow &, const std::string &action) {
  if (action == "state") {
    if (!Shown) {
      g_message("viewer: open=0 textures=%d", TexturesAlive.load());
      return;
    }
    const auto &viewer = *Shown;
    const auto &media = viewer.media();
    const auto shown = viewer.shown >= 0 ? media.pictures[viewer.shown] : MediaFile();
    g_message("viewer: open=1 message=%lld shown=%d/%zu size=%dx%d loading=%d textures=%d "
              "panels=%d gallery=%zu video=%d playable=%d playing=%d %s",
              (long long)viewer.message, viewer.shown, media.pictures.size(), shown.width, shown.height,
              gtk_widget_get_visible(viewer.spinner), TexturesAlive.load(), int(viewer.panels), viewer.items.size(),
              int(media.video.id != 0), int(viewer.stream && gtk_media_stream_is_prepared(viewer.stream)),
              int(viewer.stream && gtk_media_stream_get_playing(viewer.stream)),
              ZoomViewState(viewer.zoom).c_str());
  } else if (Shown) {
    if (action == "save") g_signal_emit_by_name(Shown->save, "clicked");
    else if (action == "close") Close(*Shown);
    else if (action == "next") Move(*Shown, 1);
    else if (action == "previous") Move(*Shown, -1);
    else if (action == "tap") TogglePanels(*Shown);
    else if (action == "play" && Shown->stream) gtk_media_stream_play(Shown->stream);
    else if (action.starts_with("swipe ")) {
      const auto *start = action.c_str() + 6;
      char *after = nullptr;
      const auto dx = g_ascii_strtod(start, &after);
      if (after != start) Swipe(*Shown, dx, g_ascii_strtod(after, nullptr));
    } else {
      ZoomViewDebug(Shown->zoom, action);
    }
  }
}

}  // namespace Contrail
