#include "PenPanelToolItem.h"

#include <algorithm>  // for clamp, max
#include <cmath>      // for sqrt, sin, M_PI
#include <cstdio>   // for snprintf
#include <utility>  // for move

#include "control/Control.h"            // for Control
#include "control/ToolEnums.h"          // for ToolType
#include "control/ToolHandler.h"        // for ToolHandler
#include "control/settings/Settings.h"  // for Settings
#include "util/Color.h"                 // for Color, rgb_to_GdkRGBA
#include "util/i18n.h"                  // for _

namespace {

// The slider works on sqrt(thickness), so small pen sizes get fine control and big highlighters are still reachable.
constexpr double MIN_THICKNESS = 0.2;
constexpr double MAX_THICKNESS = 25.0;

struct PenPanel {
    Control* control = nullptr;
    GtkWidget* root = nullptr;
    GtkWidget* title = nullptr;
    GtkWidget* scale = nullptr;
    GtkWidget* valueLabel = nullptr;
    GtkWidget* preview = nullptr;
    GtkWidget* pressure = nullptr;
    guint timer = 0;
    bool updating = false;

    // last known state (to only refresh when something changed)
    int lastTool = -1;
    double lastThickness = -1;
    uint32_t lastColor = 0;
    int lastPressure = -1;
    bool hasSize = false;
};

auto toolName(ToolType t) -> const char* {
    switch (t) {
        case TOOL_PEN:
            return _("Pen");
        case TOOL_HIGHLIGHTER:
            return _("Highlighter");
        case TOOL_ERASER:
            return _("Eraser");
        default:
            return _("Tool");
    }
}

void updateValueLabel(PenPanel* p, double thickness) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%.1f", thickness);
    gtk_label_set_text(GTK_LABEL(p->valueLabel), buf);
}

auto refresh(PenPanel* p) -> gboolean {
    if (p->root == nullptr || !gtk_widget_get_mapped(p->root)) {
        return G_SOURCE_CONTINUE;
    }
    ToolHandler* th = p->control->getToolHandler();
    ToolType type = th->getToolType();
    double thickness = th->getToolbarThickness();
    auto color = static_cast<uint32_t>(th->getColor());
    int pressure = p->control->getSettings()->isPressureSensitivity() ? 1 : 0;

    if (static_cast<int>(type) == p->lastTool && thickness == p->lastThickness && color == p->lastColor &&
        pressure == p->lastPressure) {
        return G_SOURCE_CONTINUE;
    }
    p->lastTool = static_cast<int>(type);
    p->lastThickness = thickness;
    p->lastColor = color;
    p->lastPressure = pressure;
    p->hasSize = thickness > 0;

    p->updating = true;
    gtk_label_set_text(GTK_LABEL(p->title), toolName(type));
    gtk_widget_set_sensitive(p->scale, p->hasSize);
    if (p->hasSize) {
        gtk_range_set_value(GTK_RANGE(p->scale), std::sqrt(std::clamp(thickness, MIN_THICKNESS, MAX_THICKNESS)));
        updateValueLabel(p, thickness);
    } else {
        gtk_label_set_text(GTK_LABEL(p->valueLabel), "–");
    }
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(p->pressure), pressure == 1);
    p->updating = false;
    gtk_widget_queue_draw(p->preview);
    return G_SOURCE_CONTINUE;
}

auto drawPreview(GtkWidget* widget, cairo_t* cr, PenPanel* p) -> gboolean {
    const double w = gtk_widget_get_allocated_width(widget);
    const double h = gtk_widget_get_allocated_height(widget);

    // paper-like rounded background
    const double r = 10;
    cairo_new_sub_path(cr);
    cairo_arc(cr, w - r, r, r, -M_PI / 2, 0);
    cairo_arc(cr, w - r, h - r, r, 0, M_PI / 2);
    cairo_arc(cr, r, h - r, r, M_PI / 2, M_PI);
    cairo_arc(cr, r, r, r, M_PI, 3 * M_PI / 2);
    cairo_close_path(cr);
    cairo_set_source_rgb(cr, 1, 1, 1);
    cairo_fill(cr);

    ToolHandler* th = p->control->getToolHandler();
    ToolType type = th->getToolType();
    double thickness = th->getToolbarThickness();
    if (thickness <= 0) {
        return FALSE;
    }
    GdkRGBA c = Util::rgb_to_GdkRGBA(th->getColor());
    double alpha = type == TOOL_HIGHLIGHTER ? 0.5 : 1.0;
    if (type == TOOL_ERASER) {
        c = {0.75, 0.75, 0.78, 1.0};
    }

    // Show the stroke roughly as it looks at 150% zoom, but keep it inside the preview
    double lw = std::clamp(thickness * 1.5, 1.0, h * 0.7);
    bool pressure = p->control->getSettings()->isPressureSensitivity() && type == TOOL_PEN;

    cairo_set_line_cap(cr, type == TOOL_HIGHLIGHTER ? CAIRO_LINE_CAP_BUTT : CAIRO_LINE_CAP_ROUND);
    cairo_set_line_join(cr, CAIRO_LINE_JOIN_ROUND);

    const double x0 = 18, x1 = w - 18, mid = h / 2, amp = std::max(2.0, (h - lw) / 2 - 6);
    const int n = 60;
    if (!pressure) {
        cairo_set_source_rgba(cr, c.red, c.green, c.blue, alpha);
        cairo_set_line_width(cr, lw);
        for (int i = 0; i <= n; i++) {
            double t = static_cast<double>(i) / n;
            double x = x0 + (x1 - x0) * t;
            double y = mid - amp * std::sin(t * 2 * M_PI);
            if (i == 0) {
                cairo_move_to(cr, x, y);
            } else {
                cairo_line_to(cr, x, y);
            }
        }
        cairo_stroke(cr);
    } else {
        // pressure preview: width swells in the middle like a real pen stroke
        cairo_set_source_rgba(cr, c.red, c.green, c.blue, alpha);
        double px = x0, py = mid;
        for (int i = 1; i <= n; i++) {
            double t = static_cast<double>(i) / n;
            double x = x0 + (x1 - x0) * t;
            double y = mid - amp * std::sin(t * 2 * M_PI);
            cairo_set_line_width(cr, std::max(0.8, lw * (0.35 + 0.65 * std::sin(t * M_PI))));
            cairo_move_to(cr, px, py);
            cairo_line_to(cr, x, y);
            cairo_stroke(cr);
            px = x;
            py = y;
        }
    }
    return FALSE;
}

}  // namespace

PenPanelToolItem::PenPanelToolItem(std::string id, Control* control, std::string iconName):
        AbstractToolItem(std::move(id), Category::TOOLS), control(control), iconName(std::move(iconName)) {}

auto PenPanelToolItem::createItem(bool /*horizontal*/) -> xoj::util::WidgetSPtr {
    auto* p = new PenPanel();
    p->control = control;

    GtkWidget* box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_style_context_add_class(gtk_widget_get_style_context(box), "ink-pen-panel");
    gtk_widget_set_margin_start(box, 10);
    gtk_widget_set_margin_end(box, 10);
    gtk_widget_set_margin_top(box, 6);
    gtk_widget_set_margin_bottom(box, 6);
    p->root = box;

    p->title = gtk_label_new(_("Pen"));
    gtk_style_context_add_class(gtk_widget_get_style_context(p->title), "ink-pen-title");
    gtk_box_pack_start(GTK_BOX(box), p->title, false, false, 0);

    GtkWidget* sizeRow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    GtkWidget* sizeLabel = gtk_label_new(_("Size"));
    gtk_style_context_add_class(gtk_widget_get_style_context(sizeLabel), "ink-pen-caption");
    p->scale = gtk_scale_new_with_range(GTK_ORIENTATION_HORIZONTAL, std::sqrt(MIN_THICKNESS), std::sqrt(MAX_THICKNESS),
                                        0.01);
    gtk_scale_set_draw_value(GTK_SCALE(p->scale), false);
    gtk_widget_set_size_request(p->scale, 200, -1);
    gtk_widget_set_hexpand(p->scale, true);
    p->valueLabel = gtk_label_new("1.0");
    gtk_label_set_width_chars(GTK_LABEL(p->valueLabel), 4);
    gtk_style_context_add_class(gtk_widget_get_style_context(p->valueLabel), "ink-pen-value");
    gtk_box_pack_start(GTK_BOX(sizeRow), sizeLabel, false, false, 0);
    gtk_box_pack_start(GTK_BOX(sizeRow), p->scale, true, true, 0);
    gtk_box_pack_start(GTK_BOX(sizeRow), p->valueLabel, false, false, 0);
    gtk_box_pack_start(GTK_BOX(box), sizeRow, false, false, 0);

    p->preview = gtk_drawing_area_new();
    gtk_widget_set_size_request(p->preview, 260, 54);
    gtk_box_pack_start(GTK_BOX(box), p->preview, false, false, 2);

    p->pressure = gtk_check_button_new_with_label(_("Pressure sensitivity"));
    gtk_widget_set_can_focus(p->pressure, false);
    gtk_box_pack_start(GTK_BOX(box), p->pressure, false, false, 0);

    g_signal_connect(p->preview, "draw", G_CALLBACK(+[](GtkWidget* w, cairo_t* cr, gpointer d) -> gboolean {
                         return drawPreview(w, cr, static_cast<PenPanel*>(d));
                     }),
                     p);

    g_signal_connect(p->scale, "value-changed", G_CALLBACK(+[](GtkRange* range, gpointer d) {
                         auto* p = static_cast<PenPanel*>(d);
                         if (p->updating || !p->hasSize) {
                             return;
                         }
                         double pos = gtk_range_get_value(range);
                         double thickness = pos * pos;
                         p->control->getToolHandler()->setCustomThickness(thickness);
                         p->lastThickness = thickness;
                         updateValueLabel(p, thickness);
                         gtk_widget_queue_draw(p->preview);
                     }),
                     p);

    g_signal_connect(p->pressure, "toggled", G_CALLBACK(+[](GtkToggleButton* btn, gpointer d) {
                         auto* p = static_cast<PenPanel*>(d);
                         if (p->updating) {
                             return;
                         }
                         bool on = gtk_toggle_button_get_active(btn);
                         p->control->getSettings()->setPressureSensitivity(on);
                         p->lastPressure = on ? 1 : 0;
                         gtk_widget_queue_draw(p->preview);
                     }),
                     p);

    // Keep the panel in sync with the current tool, color and size (cheap; only runs work while visible)
    p->timer = g_timeout_add(150, reinterpret_cast<GSourceFunc>(+[](gpointer d) -> gboolean {
                                 return refresh(static_cast<PenPanel*>(d));
                             }),
                             p);
    g_signal_connect(box, "map", G_CALLBACK(+[](GtkWidget*, gpointer d) {
                         auto* p = static_cast<PenPanel*>(d);
                         p->lastTool = -1;  // force refresh
                         refresh(p);
                     }),
                     p);

    g_object_weak_ref(
            G_OBJECT(box),
            +[](gpointer d, GObject*) {
                auto* p = static_cast<PenPanel*>(d);
                if (p->timer) {
                    g_source_remove(p->timer);
                }
                delete p;
            },
            p);

    gtk_widget_show_all(box);
    return xoj::util::WidgetSPtr(box, xoj::util::adopt);
}

auto PenPanelToolItem::getToolDisplayName() const -> std::string { return _("Pen menu (size, preview, pressure)"); }

auto PenPanelToolItem::getNewToolIcon() const -> GtkWidget* {
    return gtk_image_new_from_icon_name(iconName.c_str(), GTK_ICON_SIZE_SMALL_TOOLBAR);
}
