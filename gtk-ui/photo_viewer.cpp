#include "photo_viewer.hpp"

#include "app.hpp"
#include "chat_view.hpp"
#include "main_window.hpp"
#include "picture_decode.hpp"
#include "td/dates.hpp"
#include "td/strings.hpp"
#include "zoom_geometry.hpp"
#include "zoom_view.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <map>
#include <memory>
#include <set>
#include <utility>
#include <vector>

namespace Contrail {
namespace {

namespace api = Td::api;

constexpr auto kDownloadPriority = 32;
// The photos beside the shown one come after anything the chat asks for.
constexpr auto kPrefetchPriority = 4;
constexpr auto kSearchHalf = 8;
constexpr auto kGalleryLimit = 48;
// The next page is asked for this many photos before its edge, so that a swipe never waits for it: a swipe
// that did wait left the photo in place, and the page arriving moved on by itself, under the next swipe.
constexpr auto kPageAhead = 3;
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

Media VideoOf(const api::message &message, const api::messageVideo &content) {
  if (!content.video_ || !content.video_->video_) return {};
  const auto &video = *content.video_;
  auto result = Media{.video = FileOf(*video.video_, video.width_, video.height_), .filename = video.file_name_,
                      .date = message.date_, .canSave = message.can_be_saved_ && !message.self_destruct_type_};
  if (video.minithumbnail_) result.mini = video.minithumbnail_->data_;
  if (content.caption_) result.caption = content.caption_->text_;
  return result;
}

// `album`: the album of the media opened, whose others show even behind a spoiler (that post is open already).
Media MediaOf(const api::message &message, std::int64_t album = 0) {
  const auto shown = album && message.media_album_id_ == album;
  if (!message.content_ || message.self_destruct_type_ || message.sending_state_ || message.scheduling_state_) return {};
  if (message.content_->get_id() == api::messagePhoto::ID) {
    const auto &photo = static_cast<const api::messagePhoto &>(*message.content_);
    // A swipe never reveals media the sender hid behind a spoiler, but in the post opened already.
    if (photo.photo_ && (shown || !photo.has_spoiler_) && !photo.is_secret_) return PhotoOf(message, *photo.photo_);
  } else if (message.content_->get_id() == api::messageVideo::ID) {
    const auto &content = static_cast<const api::messageVideo &>(*message.content_);
    if ((!shown && content.has_spoiler_) || content.is_secret_) return {};
    return VideoOf(message, content);
  }
  return {};
}

struct Viewer {
  explicit Viewer(ChatView &chat) : chat(chat) {}
  ~Viewer();
  ChatView &chat;
  GtkWidget *page = nullptr;
  GtkWidget *backdrop = nullptr;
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
  GtkWidget *captionScroll = nullptr;
  bool captionOpen = false;  // The whole caption, scrolled within half the screen, rather than three lines.
  GtkWidget *spinner = nullptr;
  GtkWidget *progress = nullptr;  // How much of a video has come, under the spinner.
  GtkWidget *error = nullptr;
  GtkWidget *controls = nullptr;
  GtkWidget *play = nullptr;  // Play / pause in the middle of a video, shown with the panels or while paused.
  GtkMediaStream *stream = nullptr;
  GdkSurface *videoSurface = nullptr;
  GCancellable *decode = nullptr;
  // The pictures of the shown photo and of its neighbours, decoded for the screen before a swipe gets to them:
  // `index` into the photo's pictures, or -1 for its blurred preview. Only those three are kept.
  struct Ready {
    GdkTexture *texture = nullptr;
    int index = -1;
  };
  std::map<std::int64_t, Ready> ready;
  GCancellable *prefetch = nullptr;
  std::int64_t prefetching = 0;
  unsigned prefetchTicket = 0;
  std::set<Td::FileId> requested;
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
  std::int64_t album = 0;  // The opened message's album: its media show in the gallery even behind a spoiler.
  bool panels = true;
  bool closed = false;
  bool full = false;  // The shown picture is decoded at its own size, not just the screen's.
  bool zoomed = false;
  std::vector<bool> failed;

  [[nodiscard]] const Media &media() const { return items.at(message); }
  [[nodiscard]] Td::Store &store() const { return chat.store(); }
};

Viewer *Shown = nullptr;

void DropReady(Viewer &viewer, std::map<std::int64_t, Viewer::Ready>::iterator at) {
  g_clear_object(&at->second.texture);
  viewer.ready.erase(at);
}

void StopPrefetch(Viewer &viewer) {
  ++viewer.prefetchTicket;
  viewer.prefetching = 0;
  if (viewer.prefetch) g_cancellable_cancel(viewer.prefetch);
  g_clear_object(&viewer.prefetch);
}

Viewer::~Viewer() {
  if (Shown == this) Shown = nullptr;
  if (decode) g_cancellable_cancel(decode);
  g_clear_object(&decode);
  StopPrefetch(*this);
  while (!ready.empty()) DropReady(*this, ready.begin());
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

// The pixels a picture takes fitted on the screen: a 2560 px photo is decoded at about 1240 px on the phone
// (a fifth of the memory), its own size only once it is zoomed. 0, 0: its own size.
std::pair<int, int> FitPixels(const Viewer &viewer, const MediaFile &file) {
  if (file.width <= 0 || file.height <= 0) return {0, 0};
  auto *window = viewer.chat.window().widget();
  auto width = gtk_widget_get_width(viewer.zoom);
  auto height = gtk_widget_get_height(viewer.zoom);
  if ((width <= 0 || height <= 0) && window) {
    width = gtk_widget_get_width(window);
    height = gtk_widget_get_height(window);
  }
  if (width <= 0 || height <= 0) return {0, 0};
  const auto scale = gtk_widget_get_scale_factor(window ? window : viewer.zoom);
  const auto fit = Zoom::FitRect({double(file.width), double(file.height)}, {double(width), double(height)});
  return {int(std::ceil(fit.width * scale)), int(std::ceil(fit.height * scale))};
}

// The photo next to the shown one, 0 for none (yet).
std::int64_t Neighbour(const Viewer &viewer, int direction) {
  const auto at = viewer.items.find(viewer.message);
  if (at == viewer.items.end()) return 0;
  if (direction < 0) return at == viewer.items.begin() ? 0 : std::prev(at)->first;
  const auto next = std::next(at);
  return next == viewer.items.end() ? 0 : next->first;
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
  gtk_widget_set_visible(viewer.play, FALSE);
  ZoomViewSetPhoto(viewer.zoom, nullptr, 1, 1);
  g_clear_object(&viewer.stream);
  StopPrefetch(viewer);
}

void Close(Viewer &viewer) {
  if (viewer.closed) return;
  viewer.closed = true;
  Shown = nullptr;
  viewer.lifetime.reset();
  ZoomViewSetNavigation(viewer.zoom, {});
  ResetMedia(viewer);
  ZoomViewSetSurrounding(viewer.zoom, nullptr, nullptr);
  while (!viewer.ready.empty()) DropReady(viewer, viewer.ready.begin());
  viewer.chat.window().hideMediaPage(viewer.page);
}

void UpdatePlay(Viewer &viewer) {
  const auto playing = viewer.stream && gtk_media_stream_get_playing(viewer.stream);
  const auto ended = viewer.stream && gtk_media_stream_get_ended(viewer.stream);
  gtk_widget_set_visible(viewer.play, viewer.stream && gtk_media_stream_is_prepared(viewer.stream)
                                          && (viewer.panels || !playing));
  gtk_button_set_icon_name(GTK_BUTTON(viewer.play), playing ? "media-playback-pause-symbolic"
                                                    : ended ? "media-playlist-repeat-symbolic"
                                                            : "media-playback-start-symbolic");
  gtk_widget_set_tooltip_text(viewer.play, playing ? Translated("Pause", "Пауза", "Пауза").c_str()
                                                   : Translated("Play", "Воспроизвести", "Відтворити").c_str());
}

void UpdatePanels(Viewer &viewer) {
  UpdatePlay(viewer);
  gtk_widget_set_visible(viewer.top, viewer.panels);
  gtk_widget_set_visible(viewer.bottom, viewer.panels && (!viewer.media().caption.empty() || viewer.stream));
  const auto at = viewer.items.find(viewer.message);
  gtk_widget_set_visible(viewer.previous, viewer.panels && (at != viewer.items.begin() || viewer.canGoOlder));
  gtk_widget_set_visible(viewer.next, viewer.panels && (std::next(at) != viewer.items.end() || viewer.canGoNewer));
}

void Loading(Viewer &viewer, bool loading) {
  gtk_widget_set_visible(viewer.spinner, loading);
  gtk_spinner_set_spinning(GTK_SPINNER(viewer.spinner), loading);
  if (!loading) gtk_widget_set_visible(viewer.progress, FALSE);
}

// "45 % · 12.3 MB / 27.1 MB" while the shown video downloads.
void ShowProgress(Viewer &viewer, const Td::File &file) {
  const auto total = file.size;
  if (file.complete || total <= 0 || !gtk_widget_get_visible(viewer.spinner)) {
    gtk_widget_set_visible(viewer.progress, FALSE);
    return;
  }
  const auto done = std::clamp<std::int64_t>(file.downloaded, 0, total);
  auto *have = g_format_size(guint64(done));
  auto *all = g_format_size(guint64(total));
  auto *text = g_strdup_printf("%d %% · %s / %s", int(done * 100 / total), have, all);
  gtk_label_set_text(GTK_LABEL(viewer.progress), text);
  gtk_widget_set_visible(viewer.progress, TRUE);
  g_free(text);
  g_free(all);
  g_free(have);
}

void ShowBest(Viewer &viewer);

struct DecodePhoto {
  unsigned generation;
  std::string path;
  int width = 0;
  int height = 0;
  std::int64_t message = 0;
  int index = -1;
};

void Prefetch(Viewer &viewer);
void Surround(Viewer &viewer);
void Search(Viewer &viewer, int direction);

void Decoded(GObject *source, GAsyncResult *result, gpointer) {
  auto *task = G_TASK(result);
  auto *texture = static_cast<GdkTexture *>(g_task_propagate_pointer(task, nullptr));
  auto *page = gtk_widget_get_parent(GTK_WIDGET(source));
  auto *viewer = page ? static_cast<Viewer *>(g_object_get_data(G_OBJECT(page), kViewerKey)) : nullptr;
  const auto *job = static_cast<const DecodePhoto *>(g_task_get_task_data(task));
  if (viewer && !viewer->closed && viewer->generation == job->generation) {
    const auto index = std::exchange(viewer->decoding, -1);
    const auto ready = viewer->ready.find(viewer->message);
    const auto unzoomed = !job->width && !viewer->zoomed && ready != viewer->ready.end() && ready->second.index == index;
    if (texture && unzoomed) {
      // Zoomed out before the full size came: the screen's copy stays.
    } else if (texture) {
      viewer->shown = index;
      viewer->full = !job->width || gdk_texture_get_width(texture) >= viewer->media().pictures[index].width;
      ZoomViewSetTexture(viewer->zoom, texture);
      // Kept for a swipe back to it.
      if (job->width) {
        auto &ready = viewer->ready[viewer->message];
        g_set_object(&ready.texture, texture);
        ready.index = index;
      }
    } else {
      viewer->failed[index] = true;
    }
    ShowBest(*viewer);
  }
  g_clear_object(&texture);
}

void StartDecode(Viewer &viewer, int index, std::string path, bool full) {
  const auto [width, height] = full ? std::pair{0, 0} : FitPixels(viewer, viewer.media().pictures[index]);
  viewer.decoding = index;
  auto *task = g_task_new(viewer.zoom, viewer.decode, Decoded, nullptr);
  g_task_set_task_data(task, new DecodePhoto{viewer.generation, std::move(path), width, height},
                       +[](gpointer data) { delete static_cast<DecodePhoto *>(data); });
  g_task_run_in_thread(task, +[](GTask *task, gpointer, gpointer data, GCancellable *cancellable) {
    const auto &job = *static_cast<DecodePhoto *>(data);
    auto *pixbuf = DecodePictureFile(job.path.c_str(), job.width, job.height, DecodeOptions{.cancellable = cancellable});
    g_task_return_pointer(task, pixbuf ? Counted(TextureFromPixbuf(pixbuf)) : nullptr, g_object_unref);
  });
  g_object_unref(task);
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
  for (const auto property : {"notify::playing", "notify::prepared", "notify::ended"}) {
    g_signal_connect_swapped(stream, property, G_CALLBACK(+[](Viewer *viewer) { UpdatePlay(*viewer); }), &viewer);
  }
  // It plays as soon as it opens, as in the phone apps.
  gtk_media_stream_play(stream);
  gtk_widget_set_visible(viewer.error, gtk_media_stream_get_error(stream) != nullptr);
  UpdatePanels(viewer);
}

// Keep only the current picture decoded. Better sizes replace the preview without changing its zoom.
// The picture is decoded for the screen; zoomed in, at its own size. Then the neighbours get theirs.
void ShowBest(Viewer &viewer) {
  if (viewer.media().video.id) {
    ShowVideo(viewer);
    Prefetch(viewer);
    return;
  }
  if (viewer.decoding >= 0) return;
  const auto &pictures = viewer.media().pictures;
  for (auto index = int(pictures.size()) - 1; index > viewer.shown; --index) {
    if (viewer.failed[index]) continue;
    auto path = CompletePath(viewer, pictures[index]);
    if (path.empty()) continue;
    StartDecode(viewer, index, std::move(path), viewer.zoomed);
    return;
  }
  if (viewer.zoomed && !viewer.full && viewer.shown >= 0 && !viewer.failed[viewer.shown]) {
    if (auto path = CompletePath(viewer, pictures[viewer.shown]); !path.empty()) {
      StartDecode(viewer, viewer.shown, std::move(path), true);
      return;
    }
  }
  const auto waiting = CompletePath(viewer, pictures.back()).empty();
  Loading(viewer, waiting);
  gtk_widget_set_visible(viewer.error, !waiting && viewer.shown < 0);
  if (!waiting) Prefetch(viewer);
}

GdkTexture *Preview(const Media &media) {
  if (media.mini.empty()) return nullptr;
  auto *bytes = g_bytes_new(media.mini.data(), media.mini.size());
  auto *texture = Counted(gdk_texture_new_from_bytes(bytes, nullptr));
  g_bytes_unref(bytes);
  return texture;
}

// Keeps only the shown photo's and its neighbours' pictures, a blurred preview at least for each neighbour,
// and hands the neighbours to the zoom view for a swipe. At an edge of what is known, the next page is asked
// for already, so that the swipe finds a photo there.
void Surround(Viewer &viewer) {
  if (viewer.closed) return;
  const auto older = Neighbour(viewer, -1);
  const auto newer = Neighbour(viewer, 1);
  for (auto at = viewer.ready.begin(); at != viewer.ready.end();) {
    const auto keep = at->first == viewer.message || (older && at->first == older) || (newer && at->first == newer);
    if (keep) {
      ++at;
    } else {
      DropReady(viewer, at++);
    }
  }
  for (const auto id : {older, newer}) {
    if (!id || viewer.ready.contains(id)) continue;
    if (auto *preview = Preview(viewer.items.at(id))) viewer.ready[id] = {preview, -1};
  }
  const auto texture = [&](std::int64_t id) {
    const auto at = id ? viewer.ready.find(id) : viewer.ready.end();
    return at == viewer.ready.end() ? nullptr : at->second.texture;
  };
  ZoomViewSetSurrounding(viewer.zoom, texture(older), texture(newer));
  if (viewer.searching) return;
  if (viewer.pending) {
    Search(viewer, viewer.pending);
    return;
  }
  const auto at = viewer.items.find(viewer.message);
  if (at == viewer.items.end()) return;
  const auto ahead = std::distance(at, viewer.items.end()) - 1;
  const auto behind = std::distance(viewer.items.begin(), at);
  if (ahead < kPageAhead && viewer.canGoNewer) Search(viewer, 1);
  else if (behind < kPageAhead && viewer.canGoOlder) Search(viewer, -1);
}

void Prefetched(GObject *source, GAsyncResult *result, gpointer) {
  auto *task = G_TASK(result);
  auto *texture = static_cast<GdkTexture *>(g_task_propagate_pointer(task, nullptr));
  auto *page = gtk_widget_get_parent(GTK_WIDGET(source));
  auto *viewer = page ? static_cast<Viewer *>(g_object_get_data(G_OBJECT(page), kViewerKey)) : nullptr;
  const auto *job = static_cast<const DecodePhoto *>(g_task_get_task_data(task));
  if (viewer && !viewer->closed && viewer->prefetchTicket == job->generation) {
    viewer->prefetching = 0;
    if (texture && (job->message == Neighbour(*viewer, -1) || job->message == Neighbour(*viewer, 1))) {
      auto &ready = viewer->ready[job->message];
      g_set_object(&ready.texture, texture);
      ready.index = job->index;
      Surround(*viewer);
    }
    Prefetch(*viewer);
  }
  g_clear_object(&texture);
}

// One neighbour at a time, the newer first, on GLib's pool rather than the chat's decoding lanes. A neighbour
// not downloaded yet is asked for after anything the chat wants.
void Prefetch(Viewer &viewer) {
  if (viewer.closed || viewer.prefetching) return;
  for (const auto direction : {1, -1}) {
    const auto id = Neighbour(viewer, direction);
    if (!id) continue;
    const auto &media = viewer.items.at(id);
    if (media.video.id || media.pictures.empty()) continue;
    const auto ready = viewer.ready.find(id);
    const auto have = ready == viewer.ready.end() ? -1 : ready->second.index;
    auto best = -1;
    auto path = std::string();
    for (auto index = int(media.pictures.size()) - 1; index > have; --index) {
      path = CompletePath(viewer, media.pictures[index]);
      if (!path.empty()) {
        best = index;
        break;
      }
    }
    const auto &largest = media.pictures.back();
    if (best < int(media.pictures.size()) - 1 && have < int(media.pictures.size()) - 1
        && viewer.requested.insert(largest.id).second) {
      viewer.store().download(largest.id, kPrefetchPriority, [](api::error &) {});
    }
    if (best < 0) continue;
    if (!viewer.prefetch) viewer.prefetch = g_cancellable_new();
    viewer.prefetching = id;
    const auto [width, height] = FitPixels(viewer, media.pictures[best]);
    auto *task = g_task_new(viewer.zoom, viewer.prefetch, Prefetched, nullptr);
    g_task_set_task_data(task, new DecodePhoto{viewer.prefetchTicket, std::move(path), width, height, id, best},
                         +[](gpointer data) { delete static_cast<DecodePhoto *>(data); });
    g_task_run_in_thread(task, +[](GTask *task, gpointer, gpointer data, GCancellable *cancellable) {
      const auto &job = *static_cast<DecodePhoto *>(data);
      auto *pixbuf = DecodePictureFile(job.path.c_str(), job.width, job.height, DecodeOptions{.cancellable = cancellable});
      g_task_return_pointer(task, pixbuf ? Counted(TextureFromPixbuf(pixbuf)) : nullptr, g_object_unref);
    });
    g_object_unref(task);
    return;
  }
}

// Pango limits the lines of each paragraph, not of the text: a caption of many paragraphs kept all of them and
// covered the photo. Closed, its paragraphs become lines of one (U+2028) so three lines are three lines in all.
std::string CollapsedCaption(std::string text) {
  std::erase(text, '\r');
  for (auto at = text.find('\n'); at != std::string::npos; at = text.find('\n', at + 3)) {
    text.replace(at, 1, "\u2028");
  }
  return text;
}

void ShowCaption(Viewer &viewer) {
  const auto &caption = viewer.media().caption;
  const auto open = viewer.captionOpen;
  auto *label = GTK_LABEL(viewer.caption);
  gtk_label_set_text(label, open ? caption.c_str() : CollapsedCaption(caption).c_str());
  gtk_label_set_lines(label, open ? -1 : 3);
  gtk_label_set_ellipsize(label, open ? PANGO_ELLIPSIZE_NONE : PANGO_ELLIPSIZE_END);
  const auto height = gtk_widget_get_height(viewer.page);
  gtk_scrolled_window_set_max_content_height(GTK_SCROLLED_WINDOW(viewer.captionScroll),
                                             open ? std::max(height / 2, 120) : -1);
  gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(viewer.captionScroll), GTK_POLICY_NEVER,
                                 open ? GTK_POLICY_AUTOMATIC : GTK_POLICY_NEVER);
  if (!open) gtk_adjustment_set_value(gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(viewer.captionScroll)), 0.);
}

void Display(Viewer &viewer, std::int64_t message) {
  ResetMedia(viewer);
  viewer.message = message;
  viewer.shown = viewer.decoding = -1;
  viewer.full = false;
  const auto &media = viewer.media();
  const auto &file = media.original();
  viewer.failed.assign(media.pictures.size(), false);
  viewer.decode = g_cancellable_new();
  gtk_label_set_text(GTK_LABEL(viewer.date), Td::FormatListDate(media.date).c_str());
  viewer.captionOpen = false;
  ShowCaption(viewer);
  gtk_widget_set_visible(viewer.captionScroll, !media.caption.empty());
  gtk_widget_set_sensitive(viewer.save, media.canSave);
  gtk_widget_set_visible(viewer.jump, viewer.gallery);
  gtk_widget_set_visible(viewer.external, FALSE);
  gtk_widget_set_visible(viewer.error, FALSE);
  Loading(viewer, TRUE);
  // The previous media's numbers go; a video already coming shows how far it is at once.
  gtk_widget_set_visible(viewer.progress, FALSE);
  if (media.video.id) {
    if (const auto known = viewer.store().file(media.video.id)) ShowProgress(viewer, *known);
  }
  ZoomViewSetPhoto(viewer.zoom, nullptr, file.width, file.height);
  if (const auto ready = viewer.ready.find(message); ready != viewer.ready.end() && ready->second.texture) {
    ZoomViewSetTexture(viewer.zoom, ready->second.texture);
    viewer.shown = ready->second.index;
  } else if (auto *texture = Preview(media)) {
    ZoomViewSetTexture(viewer.zoom, texture);
    g_object_unref(texture);
  }
  UpdatePanels(viewer);
  Surround(viewer);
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
  if (direction < 0 ? !viewer.canGoOlder : !viewer.canGoNewer) {
    viewer.pending = 0;  // The latest swipe wins over one still waiting the other way.
    return;
  }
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
          auto media = MediaOf(*message, viewer.album);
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
        // A swipe that waited for this page: on to its photo, or, if this page went the other way, still waiting.
        if (const auto pending = viewer.pending) {
          const auto at = viewer.items.find(viewer.message);
          if (pending < 0 ? at != viewer.items.begin() : std::next(at) != viewer.items.end()) Move(viewer, pending);
          else if (direction == pending || (pending < 0 ? !viewer.canGoOlder : !viewer.canGoNewer)) viewer.pending = 0;
        }
        TrimGallery(viewer);
        UpdatePanels(viewer);
        Surround(viewer);
        Prefetch(viewer);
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

// The debug command's swipe, decided at once: a finger's swipe goes through the zoom view (`viewer-drag`).
void Swipe(Viewer &viewer, double dx, double dy) {
  if (std::abs(dx) > std::abs(dy) * 1.25 && std::abs(dx) > 55.) {
    Move(viewer, dx < 0. ? 1 : -1);
  } else if (std::abs(dy) > 65. && std::abs(dy) > std::abs(dx) * 1.25) {
    Close(viewer);
  }
}

// While a dismiss drag goes on: the backdrop and the panels fade, the photo stays as it is.
void Fade(Viewer &viewer, double background, double panels) {
  gtk_widget_set_opacity(viewer.backdrop, background);
  for (auto *panel : {viewer.top, viewer.bottom, viewer.previous, viewer.next, viewer.play}) {
    gtk_widget_set_opacity(panel, panels);
  }
}

void MakePage(Viewer &viewer) {
  viewer.page = gtk_overlay_new();
  gtk_widget_add_css_class(viewer.page, "photo-viewer");
  gtk_widget_set_focusable(viewer.page, TRUE);
  // The dark background is a layer of its own, so that a dismiss fades it without the photo.
  viewer.backdrop = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
  gtk_widget_add_css_class(viewer.backdrop, "viewer-backdrop");
  gtk_widget_set_can_target(viewer.backdrop, FALSE);
  gtk_overlay_set_child(GTK_OVERLAY(viewer.page), viewer.backdrop);
  const auto overlay = [&](GtkWidget *widget, GtkAlign h, GtkAlign v) {
    gtk_widget_set_halign(widget, h);
    gtk_widget_set_valign(widget, v);
    gtk_overlay_add_overlay(GTK_OVERLAY(viewer.page), widget);
  };
  viewer.zoom = ZoomViewNew();
  overlay(viewer.zoom, GTK_ALIGN_FILL, GTK_ALIGN_FILL);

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
  gtk_label_set_wrap_mode(GTK_LABEL(viewer.caption), PANGO_WRAP_WORD_CHAR);
  gtk_label_set_xalign(GTK_LABEL(viewer.caption), 0.);
  // A tap opens the whole caption, scrolled within half the screen; another closes it to three lines.
  viewer.captionScroll = gtk_scrolled_window_new();
  gtk_scrolled_window_set_propagate_natural_height(GTK_SCROLLED_WINDOW(viewer.captionScroll), TRUE);
  gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(viewer.captionScroll), viewer.caption);
  auto *captionTap = gtk_gesture_click_new();
  Connect<void(GtkGestureClick *, int, double, double)>(captionTap, "released",
      [&viewer](GtkGestureClick *, int, double, double) {
        viewer.captionOpen = !viewer.captionOpen;
        ShowCaption(viewer);
      });
  gtk_widget_add_controller(viewer.caption, GTK_EVENT_CONTROLLER(captionTap));
  gtk_box_append(GTK_BOX(viewer.bottom), viewer.captionScroll);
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

  viewer.play = MakeIconButton("media-playback-start-symbolic", Translated("Play", "Воспроизвести", "Відтворити").c_str(), "circular");
  gtk_widget_add_css_class(viewer.play, "viewer-play");
  gtk_widget_set_visible(viewer.play, FALSE);
  overlay(viewer.play, GTK_ALIGN_CENTER, GTK_ALIGN_CENTER);
  OnClicked(viewer.play, [&viewer] {
    auto *stream = viewer.stream;
    if (!stream) return;
    if (gtk_media_stream_get_playing(stream)) {
      gtk_media_stream_pause(stream);
    } else {
      if (gtk_media_stream_get_ended(stream)) gtk_media_stream_seek(stream, 0);
      gtk_media_stream_play(stream);
    }
  });

  viewer.spinner = gtk_spinner_new();
  gtk_widget_set_size_request(viewer.spinner, 32, 32);
  gtk_widget_set_can_target(viewer.spinner, FALSE);
  overlay(viewer.spinner, GTK_ALIGN_CENTER, GTK_ALIGN_CENTER);
  viewer.progress = gtk_label_new(nullptr);
  gtk_widget_add_css_class(viewer.progress, "viewer-panel");
  gtk_widget_add_css_class(viewer.progress, "numeric");
  gtk_widget_set_can_target(viewer.progress, FALSE);
  gtk_widget_set_visible(viewer.progress, FALSE);
  gtk_widget_set_margin_top(viewer.progress, 64);
  overlay(viewer.progress, GTK_ALIGN_CENTER, GTK_ALIGN_CENTER);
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
      [&viewer](int direction) {
        return Neighbour(viewer, direction) != 0 || (direction < 0 ? viewer.canGoOlder : viewer.canGoNewer);
      },
      [&viewer](int direction) { Move(viewer, direction); },
      [&viewer] { Close(viewer); },
      [&viewer](double background, double panels) { Fade(viewer, background, panels); },
      [&viewer](bool zoomed) {
        viewer.zoomed = zoomed;
        if (zoomed) {
          ShowBest(viewer);
        } else if (viewer.full) {
          // Back to the whole photo: the screen's copy again, without the 20 MB of its own size.
          const auto ready = viewer.ready.find(viewer.message);
          if (ready != viewer.ready.end() && ready->second.index == viewer.shown && ready->second.texture) {
            ZoomViewSetTexture(viewer.zoom, ready->second.texture);
            viewer.full = false;
          }
        }
      });
}

void Open(ChatView &chat, const api::message &message, Media media, bool sponsored) {
  if (!media.hasFile() || !chat.window().widget()) return;
  if (Shown) Close(*Shown);
  auto data = std::make_unique<Viewer>(chat);
  auto &viewer = *data;
  viewer.items.emplace(message.id_, std::move(media));
  viewer.message = viewer.older = viewer.newer = message.id_;
  viewer.album = message.media_album_id_;
  viewer.gallery = !sponsored && !message.self_destruct_type_ && !message.sending_state_ && message.id_ > 0
      && message.content_
      && (message.content_->get_id() == api::messagePhoto::ID || message.content_->get_id() == api::messageVideo::ID);
  viewer.canGoNewer = viewer.canGoOlder = viewer.gallery;
  MakePage(viewer);
  auto *raw = AttachData(viewer.page, kViewerKey, std::move(data));
  Shown = raw;
  chat.window().showMediaPage(raw->page);
  chat.store().onFile([raw](const Td::File &file) {
    const auto &media = raw->media();
    if (file.id == media.video.id) ShowProgress(*raw, file);
    if (!file.complete) return;
    if (file.id == media.video.id || std::ranges::any_of(media.pictures, [&](const MediaFile &image) {
          return image.id == file.id;
        })) {
      ShowBest(*raw);
    } else if (raw->requested.contains(file.id)) {
      Prefetch(*raw);
    }
  }, raw->lifetime);
  // The first search goes out before the photo shows, so that showing it doesn't ask for a page of its own.
  if (raw->gallery) Search(*raw, 0);
  Display(*raw, message.id_);
}

}  // namespace

void ShowPhotoViewer(ChatView &chat, const api::message &message, const api::photo &photo, bool sponsored) {
  Open(chat, message, PhotoOf(message, photo), sponsored);
}

bool ShowVideoViewer(ChatView &chat, const api::message &message, bool sponsored) {
  const auto *content = message.content_ && message.content_->get_id() == api::messageVideo::ID
      ? static_cast<const api::messageVideo *>(message.content_.get()) : nullptr;
  // The tapped video itself plays here even behind a spoiler: the tap was on it. Swipes still skip such ones.
  if (!content || content->is_secret_ || message.self_destruct_type_) return false;
  auto media = VideoOf(message, *content);
  if (!media.hasFile()) return false;
  Open(chat, message, std::move(media), sponsored);
  return true;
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
              "panels=%d gallery=%zu video=%d playable=%d playing=%d ready=%d full=%d %s progress=\"%s\"",
              (long long)viewer.message, viewer.shown, media.pictures.size(), shown.width, shown.height,
              gtk_widget_get_visible(viewer.spinner), TexturesAlive.load(), int(viewer.panels), viewer.items.size(),
              int(media.video.id != 0), int(viewer.stream && gtk_media_stream_is_prepared(viewer.stream)),
              int(viewer.stream && gtk_media_stream_get_playing(viewer.stream)),
              int(std::ranges::count_if(viewer.ready, [](const auto &entry) { return entry.second.index >= 0; })),
              int(viewer.full), ZoomViewState(viewer.zoom).c_str(),
              gtk_widget_get_visible(viewer.progress) ? gtk_label_get_text(GTK_LABEL(viewer.progress)) : "");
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
