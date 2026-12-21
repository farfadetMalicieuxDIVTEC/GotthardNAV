#pragma once

#include <memory>
#include <string>
#include <vector>

#include "include/cef_urlrequest.h"

#include "core/safe_engine_host.h"

namespace gotthard {

enum class SafeStatus { kIdle, kLoading, kReady, kError };

// Changements d'une vue sûre (thread UI). Implémenté par le TabManager.
class SafeSessionObserver {
 public:
  // Adresse, titre ou état modifiés.
  virtual void OnSafeSessionChanged(int tab_id) = 0;
  // Nouvelle image disponible (frame()).
  virtual void OnSafeFrameReady(int tab_id) = 0;

 protected:
  ~SafeSessionObserver() = default;
};

// Résultat d'un téléchargement (voir SafeFetcher dans safe_session.cc).
struct FetchResult {
  bool complete = false;      // Réponse reçue en entier.
  bool too_large = false;
  int error_code = 0;         // Erreur réseau Chromium (0 si aucune).
  int status = 0;             // Code HTTP.
  std::string mime_type;
  std::string location;       // En-tête Location (redirection).
  std::string body;
};

// La vue sûre d'un onglet : télécharge la page (sans cookies ni session),
// la fait afficher par son propre safe-engine (processus sandboxé), et
// garde la dernière image, la position de défilement et l'historique.
// Toutes les méthodes s'appellent sur le thread UI.
class SafeSession : public CefBaseRefCounted, public SafeEngineHostDelegate {
 public:
  SafeSession(int tab_id, SafeSessionObserver* observer);

  // Navigation (l'adresse est revérifiée : http/https uniquement).
  void Navigate(const std::string& url);
  void Reload();
  void GoBack();
  void GoForward();

  // Zone d'affichage : pixels réels et échelle (100 = 1 pixel par pixel CSS).
  void SetViewport(int width, int height, int scale);
  void ScrollBy(int delta);   // pixels CSS
  void Click(int x, int y);   // pixels CSS dans la zone visible

  // Arrête le téléchargement et le moteur. Plus aucune notification ensuite.
  void Shutdown();

  const std::string& url() const { return url_; }
  const std::string& title() const { return title_; }
  SafeStatus status() const { return status_; }
  const std::string& message() const { return message_; }
  // Dernière image (fichier BMP complet), ou nullptr.
  std::shared_ptr<const std::string> frame() const { return frame_; }
  int frame_sequence() const { return frame_sequence_; }

  // SafeEngineHostDelegate
  void OnEngineMessage(const std::string& type,
                       CefRefPtr<CefDictionaryValue> message,
                       std::string binary) override;
  void OnEngineFailed(const std::string& reason) override;

  // Appelé par le téléchargement en cours.
  void OnFetchDone(int fetch_id, const FetchResult& result);

 private:
  void StartFetch(const std::string& url, int redirects);
  void ShowPage(const std::string& html);
  bool EnsureEngine();
  void RequestRender();
  void SetStatus(SafeStatus status, const std::string& message);
  void FailEngine(const std::string& message);
  void Notify();

  int tab_id_;
  SafeSessionObserver* observer_;  // nullptr après Shutdown().
  CefRefPtr<SafeEngineHost> engine_;

  // Navigation.
  std::vector<std::string> history_;
  size_t history_index_ = 0;
  std::string url_;
  std::string page_url_;  // Adresse de la page affichée (base des liens).
  std::string title_;
  SafeStatus status_ = SafeStatus::kIdle;
  std::string message_;

  // Téléchargement en cours.
  CefRefPtr<CefURLRequest> request_;
  int fetch_id_ = 0;
  std::string fetch_url_;
  int fetch_redirects_ = 0;

  // Rendu.
  int loads_pending_ = 0;       // "load" envoyés sans "loaded" reçu.
  bool page_loaded_ = false;
  int width_ = 0;
  int height_ = 0;
  int scale_ = 100;
  int scroll_y_ = 0;
  int document_height_ = 0;
  bool render_in_flight_ = false;
  bool render_dirty_ = false;
  int requested_width_ = 0;
  int requested_height_ = 0;
  std::shared_ptr<const std::string> frame_;
  int frame_sequence_ = 0;

  IMPLEMENT_REFCOUNTING(SafeSession);
};

}  // namespace gotthard
