// Linux Input Visualizer: touch / mouse / pen event demo (GTK 3 + Cairo).
// Port of Win32InputVisualizer.
#include <gtk/gtk.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <deque>
#include <map>
#include <set>
#include <string>
#include <vector>

#define APP_VERSION "1.0.0"   // bump on each release

namespace {

enum class Source { Mouse, Touch, Pen };
enum class PenMode { Nib, Barrel, Eraser };

struct Point {
    double x = 0, y = 0, pressure = 0.5;
    int tiltX = 0, tiltY = 0;
};

struct Stroke {
    Source source = Source::Mouse;
    PenMode mode = PenMode::Nib;
    guint button = 1;
    unsigned color = 0;
    std::vector<Point> points;
};

struct Live {
    Source source = Source::Mouse;
    PenMode mode = PenMode::Nib;
    guint button = 0;
    unsigned color = 0;
    bool contact = false;
    Point point;
};

// A contact is identified by its touch sequence. All mice share one key, as do
// all pen tools; these sit at the top of the range, clear of sequence ids.
using Key = std::uintptr_t;
constexpr Key kMouseKey = UINTPTR_MAX;
constexpr Key kPenKey = UINTPTR_MAX - 1;

struct LogEntry { Source source; std::string text; };
struct Button { double x, y, w, h; guint key; };

struct App {
    GtkWidget* window = nullptr;
    GtkWidget* canvas = nullptr;
    std::vector<Stroke> done;
    std::map<Key, Stroke> active;
    std::map<Key, Live> live;
    std::deque<LogEntry> log;
    std::set<Key> hudContacts;   // contacts that started on a HUD button
    std::vector<Button> buttons;
    unsigned long long counts[3] = {0, 0, 0};
    unsigned touchSeq = 0;
    bool points = true, grid = true, hud = true, telemetry = true;
    int fullscreen = 0;          // 0 windowed, 1 one monitor, 2 all monitors
} app;

struct Rgb { double r, g, b; };
constexpr Rgb rgb(int r, int g, int b) { return {r / 255.0, g / 255.0, b / 255.0}; }

Rgb colorOf(Source s, PenMode m, guint button, unsigned index) {
    static const Rgb touch[] = {rgb(52, 211, 153), rgb(163, 230, 53), rgb(34, 211, 238),
                                rgb(244, 114, 182), rgb(251, 146, 60), rgb(192, 132, 252)};
    if (s == Source::Touch) return touch[index % 6];
    if (s == Source::Pen) {
        if (m == PenMode::Eraser) return rgb(251, 113, 133);
        if (m == PenMode::Barrel) return rgb(167, 139, 250);
        return rgb(251, 191, 36);
    }
    if (button == 3) return rgb(129, 140, 248);
    if (button == 2) return rgb(45, 212, 191);
    if (button >= 8) return rgb(96, 165, 250);
    return rgb(56, 189, 248);
}

const char* sourceName(Source s) {
    return s == Source::Mouse ? "Mouse" : s == Source::Touch ? "Touch" : "Pen";
}
const char* modeName(PenMode m) {
    return m == PenMode::Nib ? "Nib" : m == PenMode::Barrel ? "Barrel" : "Eraser";
}

void redraw() { gtk_widget_queue_draw(app.canvas); }

// ---------------------------------------------------------------- events

const char* eventName(GdkEventType t) {
    switch (t) {
    case GDK_BUTTON_PRESS:   return "BUTTON_PRESS";
    case GDK_BUTTON_RELEASE: return "BUTTON_RELEASE";
    case GDK_MOTION_NOTIFY:  return "MOTION_NOTIFY";
    case GDK_TOUCH_BEGIN:    return "TOUCH_BEGIN";
    case GDK_TOUCH_UPDATE:   return "TOUCH_UPDATE";
    case GDK_TOUCH_END:      return "TOUCH_END";
    case GDK_TOUCH_CANCEL:   return "TOUCH_CANCEL";
    case GDK_SCROLL:         return "SCROLL";
    default:                 return "EVENT";
    }
}

void record(Source s, GdkEventType type, const Point& p, const std::string& detail) {
    ++app.counts[static_cast<int>(s)];
    char line[200];
    g_snprintf(line, sizeof line, "%-14s %-5s (%.0f, %.0f) %s",
               eventName(type), sourceName(s), p.x, p.y, detail.c_str());
    app.log.push_front({s, line});
    if (app.log.size() > 8) app.log.pop_back();
}

Source sourceOf(GdkEvent* ev) {
    GdkDevice* dev = gdk_event_get_source_device(ev);
    if (!dev) return Source::Mouse;
    switch (gdk_device_get_source(dev)) {
    case GDK_SOURCE_PEN:
    case GDK_SOURCE_ERASER:      return Source::Pen;
    case GDK_SOURCE_TOUCHSCREEN: return Source::Touch;
    default:                     return Source::Mouse;
    }
}

bool isEraser(GdkEvent* ev) {
    if (GdkDeviceTool* tool = gdk_event_get_device_tool(ev))
        if (gdk_device_tool_get_tool_type(tool) == GDK_DEVICE_TOOL_TYPE_ERASER) return true;
    GdkDevice* dev = gdk_event_get_source_device(ev);
    return dev && gdk_device_get_source(dev) == GDK_SOURCE_ERASER;
}

Point pointOf(GdkEvent* ev) {
    Point p;
    gdk_event_get_coords(ev, &p.x, &p.y);
    double v = 0;
    if (gdk_event_get_axis(ev, GDK_AXIS_PRESSURE, &v)) p.pressure = std::clamp(v, 0.0, 1.0);
    // GDK reports tilt as -1..1; shown here as approximate degrees.
    if (gdk_event_get_axis(ev, GDK_AXIS_XTILT, &v)) p.tiltX = static_cast<int>(std::lround(v * 90));
    if (gdk_event_get_axis(ev, GDK_AXIS_YTILT, &v)) p.tiltY = static_cast<int>(std::lround(v * 90));
    return p;
}

void finish(Key key, bool canceled) {
    auto it = app.active.find(key);
    if (it == app.active.end()) return;
    if (!canceled) app.done.push_back(std::move(it->second));
    app.active.erase(it);
}

void begin(Key key, const Live& l) {
    finish(key, false);
    app.active[key] = Stroke{l.source, l.mode, l.button, l.color, {l.point}};
}

void append(Key key, const Live& l) {
    auto it = app.active.find(key);
    if (it == app.active.end()) return;
    it->second.mode = l.mode;
    it->second.points.push_back(l.point);
}

void runAction(guint key);

bool hitHud(Key key, double x, double y) {
    if (!app.hud) return false;
    for (const Button& b : app.buttons) {
        if (x >= b.x && x < b.x + b.w && y >= b.y && y < b.y + b.h) {
            app.hudContacts.insert(key);
            runAction(b.key);
            return true;
        }
    }
    return false;
}

gboolean onTouch(GtkWidget*, GdkEvent* ev, gpointer) {
    const GdkEventType type = ev->type;
    const Key key = reinterpret_cast<Key>(gdk_event_get_event_sequence(ev));
    Live l;
    l.source = Source::Touch;
    l.button = 1;
    l.point = pointOf(ev);
    l.contact = type == GDK_TOUCH_BEGIN || type == GDK_TOUCH_UPDATE;

    if (type == GDK_TOUCH_BEGIN && hitHud(key, l.point.x, l.point.y)) return TRUE;
    if (app.hudContacts.count(key)) {
        if (!l.contact) app.hudContacts.erase(key);
        return TRUE;
    }

    auto prev = app.live.find(key);
    l.color = type == GDK_TOUCH_BEGIN || prev == app.live.end() ? app.touchSeq++ : prev->second.color;

    if (type == GDK_TOUCH_BEGIN) {
        begin(key, l);
        app.live[key] = l;
    } else if (type == GDK_TOUCH_UPDATE) {
        append(key, l);
        app.live[key] = l;
    } else {
        if (type == GDK_TOUCH_END) append(key, l);
        finish(key, type == GDK_TOUCH_CANCEL);
        app.live.erase(key);
    }

    char detail[48];
    g_snprintf(detail, sizeof detail, "slot=%u", l.color);
    record(Source::Touch, type, l.point, detail);
    redraw();
    return TRUE;   // handled: no emulated mouse events
}

// Mouse and pen: button press/release and motion.
gboolean onPointer(GtkWidget*, GdkEvent* ev, gpointer) {
    if (gdk_event_get_pointer_emulated(ev)) return TRUE;
    const Source source = sourceOf(ev);
    if (source == Source::Touch) return TRUE;   // handled by onTouch
    const GdkEventType type = ev->type;
    // GTK adds 2BUTTON/3BUTTON events on top of the real presses.
    if (type == GDK_2BUTTON_PRESS || type == GDK_3BUTTON_PRESS) return TRUE;

    const Key key = source == Source::Pen ? kPenKey : kMouseKey;
    GdkModifierType state = static_cast<GdkModifierType>(0);
    gdk_event_get_state(ev, &state);
    guint button = 0;
    gdk_event_get_button(ev, &button);

    // `state` describes the buttons *before* this event, so apply the change.
    bool down[10] = {false};
    for (int b = 1; b <= 5; ++b) down[b] = state & (GDK_BUTTON1_MASK << (b - 1));
    auto prev = app.live.find(key);
    if (prev != app.live.end() && prev->second.button >= 8 && prev->second.contact)
        down[std::min(prev->second.button, 9u)] = true;   // X1/X2 have no state bit
    if (button >= 1 && button <= 9) down[button] = type == GDK_BUTTON_PRESS;

    Live l;
    l.source = source;
    l.point = pointOf(ev);
    if (source == Source::Pen) {
        l.contact = down[1];   // tip; buttons 2/3 are barrel switches
        l.button = 1;
        l.mode = isEraser(ev) ? PenMode::Eraser
               : (down[2] || down[3]) ? PenMode::Barrel : PenMode::Nib;
    } else {
        for (guint b : {1u, 3u, 2u, 8u, 9u})
            if (down[b]) { l.button = b; break; }
        l.contact = l.button != 0;
    }

    if (type == GDK_BUTTON_PRESS && button == 1 && hitHud(key, l.point.x, l.point.y)) return TRUE;
    if (app.hudContacts.count(key)) {
        if (type == GDK_BUTTON_RELEASE && button == 1) app.hudContacts.erase(key);
        return TRUE;
    }

    if (l.contact) {
        if (app.active.count(key)) append(key, l);
        else begin(key, l);
    } else if (app.active.count(key)) {
        append(key, l);
        finish(key, false);
    }
    app.live[key] = l;

    char detail[96];
    if (source == Source::Pen)
        g_snprintf(detail, sizeof detail, "%s %s P=%.0f%% tilt=(%d,%d) btn=%u",
                   l.contact ? "Down" : "Hover", modeName(l.mode),
                   l.point.pressure * 100, l.point.tiltX, l.point.tiltY, button);
    else
        g_snprintf(detail, sizeof detail, "btn=%u", button ? button : l.button);
    record(source, type, l.point, detail);
    redraw();
    return TRUE;
}

gboolean onScroll(GtkWidget*, GdkEvent* ev, gpointer) {
    if (gdk_event_get_pointer_emulated(ev)) return TRUE;
    double dx = 0, dy = 0;
    GdkScrollDirection dir;
    if (!gdk_event_get_scroll_deltas(ev, &dx, &dy) && gdk_event_get_scroll_direction(ev, &dir)) {
        dx = dir == GDK_SCROLL_LEFT ? -1 : dir == GDK_SCROLL_RIGHT ? 1 : 0;
        dy = dir == GDK_SCROLL_UP ? -1 : dir == GDK_SCROLL_DOWN ? 1 : 0;
    }
    char detail[64];
    g_snprintf(detail, sizeof detail, "dx=%.2f dy=%.2f", dx, dy);
    record(sourceOf(ev), GDK_SCROLL, pointOf(ev), detail);
    redraw();
    return TRUE;
}

// Pointer left the window or pen left proximity: drop the hover marker.
gboolean onLeave(GtkWidget*, GdkEvent* ev, gpointer) {
    const Key key = sourceOf(ev) == Source::Pen ? kPenKey : kMouseKey;
    if (!app.active.count(key)) {
        app.live.erase(key);
        redraw();
    }
    return FALSE;
}

gboolean onGrabBroken(GtkWidget*, GdkEvent*, gpointer) {
    while (!app.active.empty()) finish(app.active.begin()->first, false);
    app.live.clear();
    app.hudContacts.clear();
    redraw();
    return FALSE;
}

// ---------------------------------------------------------------- actions

void setFullscreen(int mode) {
    if (app.fullscreen == mode) mode = 0;
    GtkWindow* win = GTK_WINDOW(app.window);
    if (app.fullscreen) gtk_window_unfullscreen(win);
    app.fullscreen = mode;
    if (!mode) return;
    if (GdkWindow* gw = gtk_widget_get_window(app.window))
        gdk_window_set_fullscreen_mode(gw, mode == 2 ? GDK_FULLSCREEN_ON_ALL_MONITORS
                                                     : GDK_FULLSCREEN_ON_CURRENT_MONITOR);
    gtk_window_fullscreen(win);
}

void runAction(guint key) {
    switch (key) {
    case GDK_KEY_F11: setFullscreen(1); break;
    case GDK_KEY_F12: setFullscreen(2); break;   // also Shift+F11
    case GDK_KEY_p: app.points = !app.points; break;
    case GDK_KEY_g: app.grid = !app.grid; break;
    case GDK_KEY_t: app.telemetry = !app.telemetry; break;
    case GDK_KEY_h: app.hud = !app.hud; break;
    case GDK_KEY_z: if (!app.done.empty()) app.done.pop_back(); break;
    case GDK_KEY_c: app.done.clear(); app.active.clear(); break;
    }
    redraw();
}

gboolean onKey(GtkWidget*, GdkEventKey* ev, gpointer) {
    guint key = gdk_keyval_to_lower(ev->keyval);
    if (key == GDK_KEY_Escape) {
        if (app.fullscreen) setFullscreen(app.fullscreen);
        return TRUE;
    }
    if (key == GDK_KEY_F11 && (ev->state & GDK_SHIFT_MASK)) key = GDK_KEY_F12;
    if (key == GDK_KEY_Return && (ev->state & GDK_MOD1_MASK)) key = GDK_KEY_F11;
    if (key == GDK_KEY_Tab) key = GDK_KEY_h;
    if (key == GDK_KEY_Delete) key = GDK_KEY_c;
    if (key == GDK_KEY_z && !(ev->state & GDK_CONTROL_MASK)) return TRUE;
    runAction(key);
    return TRUE;
}

// ---------------------------------------------------------------- drawing

void setColor(cairo_t* cr, Rgb c, double a = 1) { cairo_set_source_rgba(cr, c.r, c.g, c.b, a); }

void line(cairo_t* cr, double x1, double y1, double x2, double y2) {
    cairo_move_to(cr, x1, y1);
    cairo_line_to(cr, x2, y2);
    cairo_stroke(cr);
}

void circle(cairo_t* cr, double x, double y, double r) {
    cairo_new_sub_path(cr);
    cairo_arc(cr, x, y, r, 0, 2 * G_PI);
}

void text(cairo_t* cr, double x, double y, const char* s, Rgb c, double size = 11.5) {
    cairo_set_font_size(cr, size);
    setColor(cr, c);
    cairo_move_to(cr, x, y);
    cairo_show_text(cr, s);
}

void panel(cairo_t* cr, double x, double y, double w, double h, bool on = false) {
    cairo_rectangle(cr, x, y, w, h);
    setColor(cr, on ? rgb(14, 116, 144) : rgb(15, 23, 42), 0.85);
    cairo_fill_preserve(cr);
    setColor(cr, rgb(71, 85, 105));
    cairo_set_line_width(cr, 1);
    cairo_stroke(cr);
}

void drawStroke(cairo_t* cr, const Stroke& s) {
    const Rgb c = colorOf(s.source, s.mode, s.button, s.color);
    setColor(cr, c);
    cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
    cairo_set_line_join(cr, CAIRO_LINE_JOIN_ROUND);
    if (s.points.size() == 1) {
        circle(cr, s.points[0].x, s.points[0].y, 2.5);
        cairo_fill(cr);
    } else if (s.source == Source::Pen) {
        for (size_t i = 1; i < s.points.size(); ++i) {
            const Point &a = s.points[i - 1], &b = s.points[i];
            const double p = (a.pressure + b.pressure) / 2;
            cairo_set_line_width(cr, s.mode == PenMode::Eraser ? 4 + p * 14 : 1.5 + p * 10);
            line(cr, a.x, a.y, b.x, b.y);
        }
    } else {
        cairo_set_line_width(cr, 3);
        for (const Point& p : s.points) cairo_line_to(cr, p.x, p.y);
        cairo_stroke(cr);
    }
    if (!app.points) return;
    for (const Point& p : s.points) circle(cr, p.x, p.y, 2.4);
    cairo_set_source_rgba(cr, 1, 1, 1, 0.9);
    cairo_fill(cr);
}

void drawLive(cairo_t* cr, const Live& l, int width) {
    const Point& p = l.point;
    const Rgb c = colorOf(l.source, l.mode, l.button, l.color);
    setColor(cr, c);
    cairo_set_line_width(cr, l.contact ? 2 : 1.3);
    if (l.source == Source::Touch) {
        circle(cr, p.x, p.y, 28);
        cairo_stroke(cr);
        line(cr, p.x - 8, p.y, p.x + 8, p.y);
        line(cr, p.x, p.y - 8, p.x, p.y + 8);
    } else if (l.source == Source::Pen) {
        const double dash[] = {5, 4};
        if (!l.contact) cairo_set_dash(cr, dash, 2, 0);
        circle(cr, p.x, p.y, l.contact ? 10 + p.pressure * 22 : 14);
        cairo_stroke(cr);
        cairo_set_dash(cr, nullptr, 0, 0);
        line(cr, p.x - 6, p.y, p.x + 6, p.y);
        line(cr, p.x, p.y - 6, p.x, p.y + 6);
        if (p.tiltX || p.tiltY) {
            cairo_set_source_rgb(cr, 1, 1, 1);
            line(cr, p.x, p.y, p.x + p.tiltX * 0.65, p.y + p.tiltY * 0.65);
        }
    } else {
        circle(cr, p.x, p.y, l.contact ? 11 : 8);
        cairo_stroke(cr);
    }
    if (!app.telemetry) return;
    char label[96];
    if (l.source == Source::Pen)
        g_snprintf(label, sizeof label, "Pen %s P=%.0f%% (%.0f,%.0f)",
                   l.contact ? modeName(l.mode) : "Hover", p.pressure * 100, p.x, p.y);
    else
        g_snprintf(label, sizeof label, "%s (%.0f,%.0f)", sourceName(l.source), p.x, p.y);
    cairo_text_extents_t ext;
    cairo_set_font_size(cr, 11);
    cairo_text_extents(cr, label, &ext);
    const double x = p.x + 16 + ext.width > width ? p.x - ext.width - 20 : p.x + 16;
    const double y = p.y < 40 ? p.y + 30 : p.y - 18;
    panel(cr, x - 4, y - 12, ext.width + 10, 17);
    text(cr, x, y, label, c, 11);
}

void drawHud(cairo_t* cr, int width, int height) {
    app.buttons.clear();
    if (!app.hud) return;   // pure canvas: no panels and no hit targets

    const Rgb white = rgb(248, 250, 252), muted = rgb(148, 163, 184);
    struct { const char* label; guint key; bool on; } items[] = {
        {"Full (F11)", GDK_KEY_F11, app.fullscreen == 1},
        {"Span All (Shift+F11)", GDK_KEY_F12, app.fullscreen == 2},
        {"Points (P)", GDK_KEY_p, app.points},
        {"Grid (G)", GDK_KEY_g, app.grid},
        {"Undo (Ctrl+Z)", GDK_KEY_z, false},
        {"Clear (C)", GDK_KEY_c, false},
        {"Hide (H)", GDK_KEY_h, false},
    };
    const double panelW = std::min(500.0, width - 24.0);
    const double left = width > 800 ? panelW + 24 : 12;
    double x = width - 12, y = 12;
    for (int i = G_N_ELEMENTS(items) - 1; i >= 0; --i) {
        cairo_text_extents_t ext;
        cairo_set_font_size(cr, 11.5);
        cairo_text_extents(cr, items[i].label, &ext);
        const double w = ext.width + 20;
        if (x - w < left && x < width - 13) { x = width - 12; y += 34; }
        x -= w;
        panel(cr, x, y, w, 28, items[i].on);
        text(cr, x + 10, y + 18, items[i].label, white);
        app.buttons.push_back({x, y, w, 28, items[i].key});
        x -= 6;
    }

    const double top = width > 800 ? 12 : y + 36;
    panel(cr, 12, top, panelW, 74 + 16.0 * app.log.size());
    char buf[200];
    g_snprintf(buf, sizeof buf, "Linux Input Visualizer v" APP_VERSION "  %dx%d  (%s)", width, height,
               G_OBJECT_TYPE_NAME(gdk_display_get_default()));
    text(cr, 24, top + 20, buf, white, 13);
    g_snprintf(buf, sizeof buf, "Strokes: %zu   Events  Mouse: %llu  Touch: %llu  Pen: %llu",
               app.done.size() + app.active.size(), app.counts[0], app.counts[1], app.counts[2]);
    text(cr, 24, top + 40, buf, white);
    text(cr, 24, top + 58, "Esc exit full screen | H/Tab HUD | P points | G grid | T labels", muted);
    cairo_select_font_face(cr, "monospace", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
    double ly = top + 76;
    for (const LogEntry& e : app.log) {
        text(cr, 24, ly, e.text.c_str(), colorOf(e.source, PenMode::Nib, 1, 0), 10.5);
        ly += 16;
    }
}

gboolean onDraw(GtkWidget* widget, cairo_t* cr, gpointer) {
    const int w = gtk_widget_get_allocated_width(widget);
    const int h = gtk_widget_get_allocated_height(widget);
    setColor(cr, rgb(11, 17, 32));
    cairo_paint(cr);
    cairo_select_font_face(cr, "sans-serif", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
    if (app.grid) {
        cairo_set_line_width(cr, 1);
        for (int x = 40; x < w; x += 40) {
            setColor(cr, rgb(148, 163, 184), x % 200 ? 0.09 : 0.18);
            line(cr, x + 0.5, 0, x + 0.5, h);
        }
        for (int y = 40; y < h; y += 40) {
            setColor(cr, rgb(148, 163, 184), y % 200 ? 0.09 : 0.18);
            line(cr, 0, y + 0.5, w, y + 0.5);
        }
        setColor(cr, rgb(56, 189, 248), 0.3);
        line(cr, w / 2.0, 0, w / 2.0, h);
        line(cr, 0, h / 2.0, w, h / 2.0);
        cairo_rectangle(cr, 0.5, 0.5, w - 1, h - 1);
        cairo_stroke(cr);
    }
    for (const Stroke& s : app.done) drawStroke(cr, s);
    for (const auto& kv : app.active) drawStroke(cr, kv.second);
    for (const auto& kv : app.live) drawLive(cr, kv.second, w);
    drawHud(cr, w, h);
    return TRUE;
}

// Deliver every motion sample instead of one per frame.
void onRealize(GtkWidget* widget, gpointer) {
    gdk_window_set_event_compression(gtk_widget_get_window(widget), FALSE);
}

}  // namespace

int main(int argc, char** argv) {
    for (int i = 1; i < argc; ++i)
        if (!std::strcmp(argv[i], "--version")) {
            std::puts("Linux Input Visualizer " APP_VERSION);
            return 0;
        }
    gtk_init(&argc, &argv);
    bool full = false;
    for (int i = 1; i < argc; ++i) {
        if (!std::strcmp(argv[i], "--fullscreen")) full = true;
        else if (!std::strcmp(argv[i], "--no-hud") || !std::strcmp(argv[i], "--pure")) app.hud = false;
    }

    app.window = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_title(GTK_WINDOW(app.window), "Linux Input Visualizer v" APP_VERSION " (Touch/Mouse/Pen)");
    gtk_window_set_default_size(GTK_WINDOW(app.window), 1280, 800);
    app.canvas = gtk_drawing_area_new();
    gtk_widget_add_events(app.canvas,
        GDK_BUTTON_PRESS_MASK | GDK_BUTTON_RELEASE_MASK | GDK_POINTER_MOTION_MASK |
        GDK_TOUCH_MASK | GDK_SCROLL_MASK | GDK_SMOOTH_SCROLL_MASK |
        GDK_LEAVE_NOTIFY_MASK | GDK_PROXIMITY_OUT_MASK);
    gtk_container_add(GTK_CONTAINER(app.window), app.canvas);

    auto on = [](const char* signal, GCallback cb) { g_signal_connect(app.canvas, signal, cb, nullptr); };
    on("draw", G_CALLBACK(onDraw));
    on("realize", G_CALLBACK(onRealize));
    on("touch-event", G_CALLBACK(onTouch));
    on("button-press-event", G_CALLBACK(onPointer));
    on("button-release-event", G_CALLBACK(onPointer));
    on("motion-notify-event", G_CALLBACK(onPointer));
    on("scroll-event", G_CALLBACK(onScroll));
    on("leave-notify-event", G_CALLBACK(onLeave));
    on("proximity-out-event", G_CALLBACK(onLeave));
    on("grab-broken-event", G_CALLBACK(onGrabBroken));
    g_signal_connect(app.window, "key-press-event", G_CALLBACK(onKey), nullptr);
    g_signal_connect(app.window, "destroy", G_CALLBACK(gtk_main_quit), nullptr);

    gtk_widget_show_all(app.window);
    if (full) setFullscreen(1);
    gtk_main();
    return 0;
}
