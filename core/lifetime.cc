#include "core/lifetime.h"

#include "include/cef_app.h"
#include "include/wrapper/cef_helpers.h"

namespace gotthard::lifetime {

namespace {

int g_live_browsers = 0;
bool g_quit_requested = false;

void QuitIfDone() {
  if (g_quit_requested && g_live_browsers == 0) {
    g_quit_requested = false;
    CefQuitMessageLoop();
  }
}

}  // namespace

void OnBrowserCreated() {
  CEF_REQUIRE_UI_THREAD();
  ++g_live_browsers;
}

void OnBrowserClosed() {
  CEF_REQUIRE_UI_THREAD();
  --g_live_browsers;
  QuitIfDone();
}

void QuitWhenAllBrowsersClosed() {
  CEF_REQUIRE_UI_THREAD();
  g_quit_requested = true;
  QuitIfDone();
}

}  // namespace gotthard::lifetime
