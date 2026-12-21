#pragma once

#include <condition_variable>
#include <deque>
#include <mutex>
#include <optional>
#include <string>
#include <thread>

#include "include/cef_base.h"
#include "include/cef_values.h"

#include "core/sandbox_launcher.h"

namespace gotthard {

// Reçoit les messages du moteur, sur le thread UI de CEF.
class SafeEngineHostDelegate {
 public:
  // Message dont l'en-tête et le JSON sont valides (objet avec un "type").
  // Les champs restent à vérifier par le destinataire.
  virtual void OnEngineMessage(const std::string& type,
                               CefRefPtr<CefDictionaryValue> message,
                               std::string binary) = 0;
  // Le moteur s'est arrêté ou a envoyé un message invalide. Plus aucun
  // message ne suivra.
  virtual void OnEngineFailed(const std::string& reason) = 0;

 protected:
  ~SafeEngineHostDelegate() = default;
};

// Un processus gotthard-safe.exe lancé dans la sandbox, et ses tubes.
//
// Deux fils de travail : un qui lit les messages du moteur (et les transmet
// au thread UI), un qui écrit les messages du core (pour que le thread UI ne
// soit jamais bloqué par un moteur lent).
// Start(), Send() et Stop() s'appellent sur le thread UI.
class SafeEngineHost : public CefBaseRefCounted {
 public:
  explicit SafeEngineHost(SafeEngineHostDelegate* delegate);
  ~SafeEngineHost();

  // Lance le moteur dans la sandbox. Retourne false (et `error`) en cas
  // d'échec : le moteur n'est jamais lancé sans sandbox.
  bool Start(std::string* error);

  // Envoie un message (JSON + données binaires éventuelles).
  void Send(const std::string& json, const std::string& binary = std::string());

  // Tue le moteur et attend la fin des fils. Ensuite, plus aucun appel au
  // délégué. Peut être appelé plusieurs fois.
  void Stop();

 private:
  void ReaderLoop(HANDLE from_child);
  void WriterLoop(HANDLE to_child);
  void DeliverOnUi(std::string json, std::string binary);
  void FailOnUi(std::string reason);

  SafeEngineHostDelegate* delegate_;  // Thread UI. nullptr après Stop().
  std::optional<SandboxedProcess> process_;
  std::thread reader_;
  std::thread writer_;

  std::mutex mutex_;
  std::condition_variable wake_writer_;
  std::deque<std::string> outgoing_;  // Protégé par mutex_.
  bool stopping_ = false;              // Protégé par mutex_.

  IMPLEMENT_REFCOUNTING(SafeEngineHost);
};

}  // namespace gotthard
