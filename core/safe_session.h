#pragma once

#include <memory>
#include <string>
#include <vector>

#include "include/cef_urlrequest.h"

#include "core/dom_snapshot.h"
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

// La vue sûre d'un onglet. La page vient soit d'un téléchargement sans
// cookies ni session (mode sûr), soit d'une copie de la vue normale (mode
// lecture, voir docs/0004-mode-lecture.md). Elle est affichée par un
// safe-engine propre à l'onglet (processus sandboxé). Garde la dernière image,
// la position de défilement et l'historique.
// Toutes les méthodes s'appellent sur le thread UI.
class SafeSession : public CefBaseRefCounted, public SafeEngineHostDelegate {
 public:
  SafeSession(int tab_id, SafeSessionObserver* observer);

  // Navigation (l'adresse est revérifiée : http/https uniquement). La page
  // est téléchargée, en mode sûr.
  void Navigate(const std::string& url);
  void Reload();
  // Retrouve la copie si la page était en mode lecture.
  void GoBack();
  void GoForward();

  // Mode lecture : attend la copie de cette page de la vue normale. Retourne
  // le numéro à donner à RequestDomSnapshot(). `after_reload` : la page est
  // d'abord rechargée, la copie peut arriver plus tard.
  int BeginSnapshot(const std::string& url, bool after_reload);
  // true : la copie portant ce numéro est encore attendue.
  bool IsWaitingForSnapshot(int id) const { return snapshot_pending_ && id == load_id_; }
  // La copie est arrivée. `url` : adresse de la page copiée, connue du core.
  void OnSnapshotDone(const std::string& url, const DomSnapshot& snapshot);

  // Zone d'affichage : pixels réels et échelle (100 = 1 pixel par pixel CSS).
  void SetViewport(int width, int height, int scale);
  void ScrollBy(int delta);   // pixels CSS
  void Click(int x, int y);   // pixels CSS dans la zone visible

  // Arrête le téléchargement et le moteur. Plus aucune notification ensuite.
  void Shutdown();

  const std::string& url() const { return url_; }
  // true : mode lecture (copie), false : mode sûr (page téléchargée).
  bool reader_mode() const { return reader_mode_; }
  const std::string& title() const { return title_; }
  SafeStatus status() const { return status_; }
  const std::string& message() const { return message_; }
  // Image à montrer (fichier BMP complet), ou nullptr.
  // SECURITY: jamais celle d'une autre page que celle dont on affiche
  // l'adresse (page suivante en cours de chargement, erreur...), ni celle de
  // l'autre mode.
  std::shared_ptr<const std::string> frame() const {
    const bool shown = frame_url_ == url_ && frame_reader_ == reader_mode_;
    return status_ != SafeStatus::kError && shown ? frame_ : nullptr;
  }

  // SafeEngineHostDelegate
  void OnEngineMessage(const std::string& type,
                       CefRefPtr<CefDictionaryValue> message,
                       std::string binary) override;
  void OnEngineFailed(const std::string& reason) override;

  // Appelé par le téléchargement en cours.
  void OnFetchDone(int fetch_id, const FetchResult& result);

 private:
  struct HistoryEntry {
    std::string url;
    // Copie du mode lecture. nullptr : la page est (re)téléchargée.
    std::shared_ptr<const std::string> snapshot;
  };

  void AddToHistory(const std::string& url);
  void OpenHistoryEntry();
  void ForgetOldSnapshots();
  void CancelLoad();
  void StartFetch(const std::string& url, int redirects);
  void OnSnapshotTimeout(int load_id);
  void ShowPage(const std::string& html, bool snapshot);
  bool EnsureEngine();
  void RequestRender();
  void SetStatus(SafeStatus status, const std::string& message);
  void FailEngine(const std::string& message);
  void Notify();

  int tab_id_;
  SafeSessionObserver* observer_;  // nullptr après Shutdown().
  CefRefPtr<SafeEngineHost> engine_;

  // Navigation.
  std::vector<HistoryEntry> history_;
  size_t history_index_ = 0;
  std::string url_;
  bool reader_mode_ = false;
  std::string page_url_;      // Adresse de la page affichée (base des liens).
  bool page_reader_ = false;  // Page affichée en mode lecture.
  std::string title_;
  SafeStatus status_ = SafeStatus::kIdle;
  std::string message_;

  // Chargement en cours : téléchargement (mode sûr) ou copie (mode lecture).
  int load_id_ = 0;  // Change à chaque chargement : les anciens sont ignorés.
  CefRefPtr<CefURLRequest> request_;
  std::string fetch_url_;
  int fetch_redirects_ = 0;
  bool snapshot_pending_ = false;  // Copie demandée, pas encore reçue.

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
  std::shared_ptr<const std::string> frame_;  // Dernière image reçue.
  std::string frame_url_;                     // Adresse de la page dessinée.
  bool frame_reader_ = false;                 // Page dessinée en mode lecture.

  IMPLEMENT_REFCOUNTING(SafeSession);
};

}  // namespace gotthard
