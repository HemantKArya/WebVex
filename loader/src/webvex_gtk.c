#include "webvex_gtk.h"

#include <cairo.h>
#include <gdk/gdkkeysyms.h>
#include <gdk/gdkx.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>

typedef struct WvGtkState {
    WvEnvironment* env;
    WvWebViewOptions opts;
    WvCallbacks user_callbacks;
    char* title;
    char* initial_url;
    char* initial_html;
    WvWebView* webview;
    GtkWidget* widget;
    bool is_wayland_osr;

    /* Protected OSR pixel buffer for Wayland/Cairo rendering */
    pthread_mutex_t frame_mu;
    uint8_t* frame_buf;
    int frame_w;
    int frame_h;
    gboolean redraw_queued;
} WvGtkState;

static gboolean idle_queue_draw(gpointer data) {
    WvGtkState* st = (WvGtkState*)data;
    pthread_mutex_lock(&st->frame_mu);
    st->redraw_queued = FALSE;
    GtkWidget* w = st->widget;
    pthread_mutex_unlock(&st->frame_mu);
    if (w && GTK_IS_WIDGET(w)) {
        gtk_widget_queue_draw(w);
    }
    return G_SOURCE_REMOVE;
}

static void wayland_on_frame_paint(WvWebView* wv, const void* buffer, int32_t width, int32_t height, void* ud) {
    WvGtkState* st = (WvGtkState*)ud;
    if (!st || !buffer || width <= 0 || height <= 0) return;

    size_t nbytes = (size_t)width * (size_t)height * 4u;
    pthread_mutex_lock(&st->frame_mu);
    if (st->frame_w != width || st->frame_h != height || !st->frame_buf) {
        uint8_t* nb = (uint8_t*)realloc(st->frame_buf, nbytes);
        if (nb) {
            st->frame_buf = nb;
            st->frame_w = width;
            st->frame_h = height;
        }
    }
    if (st->frame_buf) {
        memcpy(st->frame_buf, buffer, nbytes);
    }
    if (!st->redraw_queued) {
        st->redraw_queued = TRUE;
        g_idle_add(idle_queue_draw, st);
    }
    pthread_mutex_unlock(&st->frame_mu);

    if (st->user_callbacks.on_frame_paint) {
        st->user_callbacks.on_frame_paint(wv, buffer, width, height, st->user_callbacks.user_data);
    }
}

static void gtk_destroy_userdata(void* ud) {
    WvGtkState* st = (WvGtkState*)ud;
    if (!st) return;
    if (st->user_callbacks.on_destroy_userdata) {
        st->user_callbacks.on_destroy_userdata(st->user_callbacks.user_data);
    }
}

/* Forward user callbacks when wrapped under Wayland OSR */
static void wrap_ready(WvWebView* wv, void* ud) {
    WvGtkState* st = (WvGtkState*)ud;
    if (st && st->user_callbacks.on_ready) st->user_callbacks.on_ready(wv, st->user_callbacks.user_data);
}
static void wrap_message(WvWebView* wv, const char* msg, const char* origin, void* ud) {
    WvGtkState* st = (WvGtkState*)ud;
    if (st && st->user_callbacks.on_message) st->user_callbacks.on_message(wv, msg, origin, st->user_callbacks.user_data);
}
static void wrap_title(WvWebView* wv, const char* title, void* ud) {
    WvGtkState* st = (WvGtkState*)ud;
    if (st && st->user_callbacks.on_title_changed) st->user_callbacks.on_title_changed(wv, title, st->user_callbacks.user_data);
}
static void wrap_url(WvWebView* wv, const char* url, void* ud) {
    WvGtkState* st = (WvGtkState*)ud;
    if (st && st->user_callbacks.on_url_changed) st->user_callbacks.on_url_changed(wv, url, st->user_callbacks.user_data);
}
static void wrap_load_start(WvWebView* wv, const char* url, void* ud) {
    WvGtkState* st = (WvGtkState*)ud;
    if (st && st->user_callbacks.on_load_start) st->user_callbacks.on_load_start(wv, url, st->user_callbacks.user_data);
}
static void wrap_load_end(WvWebView* wv, const char* url, int32_t status, void* ud) {
    WvGtkState* st = (WvGtkState*)ud;
    if (st && st->user_callbacks.on_load_end) st->user_callbacks.on_load_end(wv, url, status, st->user_callbacks.user_data);
}
static void wrap_close(WvWebView* wv, void* ud) {
    WvGtkState* st = (WvGtkState*)ud;
    if (st && st->user_callbacks.on_close) st->user_callbacks.on_close(wv, st->user_callbacks.user_data);
}

static uint32_t gdk_mods_to_ov(guint state) {
    uint32_t m = 0;
    if (state & GDK_SHIFT_MASK) m |= 1u;
    if (state & GDK_CONTROL_MASK) m |= 2u;
    if (state & GDK_MOD1_MASK) m |= 4u;
    if (state & GDK_SUPER_MASK) m |= 8u;
    return m;
}

static gboolean on_draw(GtkWidget* widget, cairo_t* cr, gpointer user_data) {
    (void)widget;
    WvGtkState* st = (WvGtkState*)user_data;
    if (!st || !st->is_wayland_osr) return FALSE;

    pthread_mutex_lock(&st->frame_mu);
    if (st->frame_buf && st->frame_w > 0 && st->frame_h > 0) {
        cairo_surface_t* surf = cairo_image_surface_create_for_data(
            st->frame_buf,
            CAIRO_FORMAT_ARGB32,
            st->frame_w,
            st->frame_h,
            st->frame_w * 4
        );
        cairo_set_source_surface(cr, surf, 0, 0);
        cairo_paint(cr);
        cairo_surface_destroy(surf);
    }
    pthread_mutex_unlock(&st->frame_mu);
    return TRUE;
}

static gboolean on_motion(GtkWidget* widget, GdkEventMotion* ev, gpointer user_data) {
    (void)widget;
    WvGtkState* st = (WvGtkState*)user_data;
    if (!st || !st->is_wayland_osr || !st->webview) return FALSE;
    WvInputEvent e;
    memset(&e, 0, sizeof(e));
    e.type = WV_INPUT_MOUSE_MOVE;
    e.x = (int32_t)ev->x;
    e.y = (int32_t)ev->y;
    e.modifiers = gdk_mods_to_ov(ev->state);
    wv_webview_send_input(st->webview, &e);
    return TRUE;
}

static gboolean on_button(GtkWidget* widget, GdkEventButton* ev, gpointer user_data) {
    WvGtkState* st = (WvGtkState*)user_data;
    if (!st || !st->is_wayland_osr || !st->webview) return FALSE;
    if (ev->type == GDK_BUTTON_PRESS) gtk_widget_grab_focus(widget);
    WvInputEvent e;
    memset(&e, 0, sizeof(e));
    e.type = (ev->type == GDK_BUTTON_RELEASE) ? WV_INPUT_MOUSE_UP : WV_INPUT_MOUSE_DOWN;
    e.x = (int32_t)ev->x;
    e.y = (int32_t)ev->y;
    e.button = (ev->button == 2) ? 1 : (ev->button == 3) ? 2 : 0;
    e.modifiers = gdk_mods_to_ov(ev->state);
    wv_webview_send_input(st->webview, &e);
    return TRUE;
}

static gboolean on_scroll(GtkWidget* widget, GdkEventScroll* ev, gpointer user_data) {
    (void)widget;
    WvGtkState* st = (WvGtkState*)user_data;
    if (!st || !st->is_wayland_osr || !st->webview) return FALSE;
    WvInputEvent e;
    memset(&e, 0, sizeof(e));
    e.type = WV_INPUT_MOUSE_WHEEL;
    e.x = (int32_t)ev->x;
    e.y = (int32_t)ev->y;
    e.delta_x = (int32_t)(-ev->delta_x * 60.0);
    e.delta_y = (int32_t)(-ev->delta_y * 60.0);
    if (ev->direction == GDK_SCROLL_UP) e.delta_y = 120;
    else if (ev->direction == GDK_SCROLL_DOWN) e.delta_y = -120;
    e.modifiers = gdk_mods_to_ov(ev->state);
    wv_webview_send_input(st->webview, &e);
    return TRUE;
}

static gboolean on_key(GtkWidget* widget, GdkEventKey* ev, gpointer user_data) {
    (void)widget;
    WvGtkState* st = (WvGtkState*)user_data;
    if (!st || !st->is_wayland_osr || !st->webview) return FALSE;
    WvInputEvent e;
    memset(&e, 0, sizeof(e));
    e.type = (ev->type == GDK_KEY_RELEASE) ? WV_INPUT_KEY_UP : WV_INPUT_KEY_DOWN;
    e.key_code = (int32_t)ev->hardware_keycode;
    e.character = gdk_keyval_to_unicode(ev->keyval);
    e.modifiers = gdk_mods_to_ov(ev->state);
    wv_webview_send_input(st->webview, &e);
    if (ev->type == GDK_KEY_PRESS && e.character >= 32) {
        e.type = WV_INPUT_CHAR;
        wv_webview_send_input(st->webview, &e);
    }
    return TRUE;
}

static void wv_gtk_state_free(gpointer data) {
    WvGtkState* st = (WvGtkState*)data;
    if (!st) return;
    st->widget = NULL;
    if (st->webview) {
        wv_webview_destroy(st->webview);
        st->webview = NULL;
    }
    pthread_mutex_destroy(&st->frame_mu);
    free(st->frame_buf);
    free(st->title);
    free(st->initial_url);
    free(st->initial_html);
    free(st);
}

static void on_realize(GtkWidget* widget, gpointer user_data) {
    WvGtkState* st = (WvGtkState*)user_data;
    if (!st || st->webview) return;

    GdkWindow* gdk_win = gtk_widget_get_window(widget);
    if (!gdk_win) return;

    GtkAllocation alloc;
    gtk_widget_get_allocation(widget, &alloc);

    WvWebViewOptions opts = st->opts;
    opts.title = st->title;
    opts.initial_url = st->initial_url;
    opts.initial_html = st->initial_html;
    opts.width = alloc.width > 0 ? alloc.width : (opts.width > 0 ? opts.width : 800);
    opts.height = alloc.height > 0 ? alloc.height : (opts.height > 0 ? opts.height : 600);

    if (GDK_IS_X11_WINDOW(gdk_win)) {
        st->is_wayland_osr = false;
        opts.parent_window = (uintptr_t)GDK_WINDOW_XID(gdk_win);
        wv_webview_create(st->env, &opts, &st->user_callbacks, &st->webview);
    } else {
        /* Native Wayland: use OSR with Cairo blitting and forwarded GTK input events. */
        st->is_wayland_osr = true;
        opts.parent_window = 0;
        opts.headless_osr = true;

        WvCallbacks wrapped;
        memset(&wrapped, 0, sizeof(wrapped));
        wrapped.user_data = st;
        wrapped.on_destroy_userdata = gtk_destroy_userdata;
        wrapped.on_ready = wrap_ready;
        wrapped.on_message = wrap_message;
        wrapped.on_title_changed = wrap_title;
        wrapped.on_url_changed = wrap_url;
        wrapped.on_load_start = wrap_load_start;
        wrapped.on_load_end = wrap_load_end;
        wrapped.on_close = wrap_close;
        wrapped.on_frame_paint = wayland_on_frame_paint;
        wv_webview_create(st->env, &opts, &wrapped, &st->webview);
    }
}

static void on_size_allocate(GtkWidget* widget, GtkAllocation* allocation, gpointer user_data) {
    (void)widget;
    WvGtkState* st = (WvGtkState*)user_data;
    if (!st || !st->webview) return;
    if (allocation->width > 0 && allocation->height > 0) {
        if (st->is_wayland_osr) {
            wv_webview_resize_osr(st->webview, allocation->width, allocation->height);
        } else {
            wv_webview_set_bounds(st->webview, 0, 0, allocation->width, allocation->height);
        }
    }
}

GtkWidget* webvex_gtk_widget_new(
    WvEnvironment* env,
    const WvWebViewOptions* opts,
    const WvCallbacks* callbacks
) {
    GtkWidget* area = gtk_drawing_area_new();
    WvGtkState* st = (WvGtkState*)calloc(1, sizeof(WvGtkState));
    pthread_mutex_init(&st->frame_mu, NULL);
    st->env = env;
    st->widget = area;
    st->opts = opts ? *opts : wv_webview_options_default();
    if (callbacks) st->user_callbacks = *callbacks;
    if (opts && opts->title) st->title = strdup(opts->title);
    if (opts && opts->initial_url) st->initial_url = strdup(opts->initial_url);
    if (opts && opts->initial_html) st->initial_html = strdup(opts->initial_html);

    gtk_widget_add_events(
        area,
        GDK_POINTER_MOTION_MASK | GDK_BUTTON_PRESS_MASK | GDK_BUTTON_RELEASE_MASK |
        GDK_SCROLL_MASK | GDK_SMOOTH_SCROLL_MASK | GDK_KEY_PRESS_MASK | GDK_KEY_RELEASE_MASK
    );
    gtk_widget_set_can_focus(area, TRUE);

    g_object_set_data_full(G_OBJECT(area), "webvex-gtk-state", st, wv_gtk_state_free);
    g_signal_connect(area, "realize", G_CALLBACK(on_realize), st);
    g_signal_connect(area, "size-allocate", G_CALLBACK(on_size_allocate), st);
    g_signal_connect(area, "draw", G_CALLBACK(on_draw), st);
    g_signal_connect(area, "motion-notify-event", G_CALLBACK(on_motion), st);
    g_signal_connect(area, "button-press-event", G_CALLBACK(on_button), st);
    g_signal_connect(area, "button-release-event", G_CALLBACK(on_button), st);
    g_signal_connect(area, "scroll-event", G_CALLBACK(on_scroll), st);
    g_signal_connect(area, "key-press-event", G_CALLBACK(on_key), st);
    g_signal_connect(area, "key-release-event", G_CALLBACK(on_key), st);
    return area;
}

WvWebView* webvex_gtk_widget_get_webview(GtkWidget* widget) {
    if (!widget) return NULL;
    WvGtkState* st = (WvGtkState*)g_object_get_data(G_OBJECT(widget), "webvex-gtk-state");
    return st ? st->webview : NULL;
}
