#include "motion.hpp"

namespace {

typedef struct _ContrailSlideBin {
  GtkWidget parent;
  GtkWidget *child;
  float x, y;
} ContrailSlideBin;

typedef GtkWidgetClass ContrailSlideBinClass;

G_DEFINE_FINAL_TYPE(ContrailSlideBin, contrail_slide_bin, GTK_TYPE_WIDGET)

static void contrail_slide_bin_init(ContrailSlideBin *) {}

static void contrail_slide_bin_class_init(ContrailSlideBinClass *klass) {
  gtk_widget_class_set_layout_manager_type(klass, GTK_TYPE_BIN_LAYOUT);
  klass->snapshot = [](GtkWidget *widget, GtkSnapshot *snapshot) {
    const auto bin = reinterpret_cast<ContrailSlideBin *>(widget);
    if (!bin->child) return;
    const auto point = GRAPHENE_POINT_INIT(bin->x, bin->y);
    gtk_snapshot_save(snapshot);
    gtk_snapshot_translate(snapshot, &point);
    gtk_widget_snapshot_child(widget, bin->child, snapshot);
    gtk_snapshot_restore(snapshot);
  };
  G_OBJECT_CLASS(klass)->dispose = [](GObject *object) {
    auto *bin = reinterpret_cast<ContrailSlideBin *>(object);
    g_clear_pointer(&bin->child, gtk_widget_unparent);
    G_OBJECT_CLASS(contrail_slide_bin_parent_class)->dispose(object);
  };
}

}  // namespace

namespace Contrail {

Motion MotionPreference(GtkWidget *widget) {
  if (!adw_get_enable_animations(widget)) return Motion::Off;
  auto *settings = gtk_widget_get_settings(widget);
  if (g_object_class_find_property(G_OBJECT_GET_CLASS(settings), "gtk-interface-reduced-motion")) {
    // GTK 4.22 introduced this setting. On older GTK, only gtk-enable-animations applies.
    int motion = 0;
    g_object_get(settings, "gtk-interface-reduced-motion", &motion, nullptr);
    if (motion == 1) return Motion::Reduced;
  }
  return Motion::Full;
}

GtkWidget *MakeSlideBin(GtkWidget *child) {
  auto *bin = reinterpret_cast<ContrailSlideBin *>(g_object_new(contrail_slide_bin_get_type(), nullptr));
  bin->child = child;
  gtk_widget_set_parent(child, GTK_WIDGET(bin));
  return GTK_WIDGET(bin);
}

void SetSlideOffset(GtkWidget *widget, double x, double y) {
  auto *bin = reinterpret_cast<ContrailSlideBin *>(widget);
  if (float(x) == bin->x && float(y) == bin->y) return;
  bin->x = float(x);
  bin->y = float(y);
  gtk_widget_queue_draw(widget);
}

void RevealWithFade(GtkWidget *widget, bool revealed) {
  auto *revealer = GTK_REVEALER(widget);
  if (gtk_revealer_get_reveal_child(revealer) == revealed) return;
  const auto preference = MotionPreference(widget);
  gtk_revealer_set_transition_duration(revealer, preference == Motion::Full ? 250 : preference == Motion::Reduced ? 100 : 0);
  gtk_revealer_set_reveal_child(revealer, revealed);
}

}  // namespace Contrail
