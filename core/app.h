#pragma once

#include "include/cef_app.h"

namespace gotthard {

// Application CEF côté processus principal (« browser process »).
// Crée la fenêtre principale une fois CEF prêt.
class App : public CefApp, public CefBrowserProcessHandler {
 public:
  App() = default;

  // CefApp
  CefRefPtr<CefBrowserProcessHandler> GetBrowserProcessHandler() override {
    return this;
  }

  void OnBeforeCommandLineProcessing(
      const CefString& process_type,
      CefRefPtr<CefCommandLine> command_line) override;

  // CefBrowserProcessHandler
  void OnContextInitialized() override;

 private:
  IMPLEMENT_REFCOUNTING(App);
};

}  // namespace gotthard
