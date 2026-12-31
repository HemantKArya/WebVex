#ifndef WEBVEX_GTK_H
#define WEBVEX_GTK_H

#include "webvex.h"
#include <gtk/gtk.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Creates a GTK3 widget backed by an embedded WebVex Chromium child X11 window.
 * Once realized, the underlying WvWebView can be retrieved via webvex_gtk_widget_get_webview().
 */
GtkWidget* webvex_gtk_widget_new(
    WvEnvironment* env,
    const WvWebViewOptions* opts,
    const WvCallbacks* callbacks
);

WvWebView* webvex_gtk_widget_get_webview(GtkWidget* widget);

#ifdef __cplusplus
}
#endif

#endif /* WEBVEX_GTK_H */
