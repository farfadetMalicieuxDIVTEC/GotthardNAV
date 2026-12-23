#include "core/page_closer.h"

#include <algorithm>
#include <string>

#include "include/cef_task_manager.h"
#include "include/cef_v8.h"
#include "include/cef_values.h"
#include "include/wrapper/cef_helpers.h"

namespace gotthard {

namespace {

// Messages entre le core et le processus de rendu d'un onglet.
//   demande : [id]
//   réponse : [id, page remplie, défilement x, défilement y]
constexpr char kRequestName[] = "gotthard.page_state";
constexpr char kReplyName[] = "gotthard.page_state_reply";

constexpr int kMaxScroll = 10'000'000;

// « :user-valid » et « :user-invalid » désignent les champs que l'utilisateur a
// modifiés, jamais ceux remplis par la page. S'y ajoutent les fichiers joints et
// l'éditeur en cours d'utilisation. Il faut chercher aussi dans chaque composant
// web (« shadowRoot »).
// SECURITY: le contenu des champs n'est jamais envoyé au core.
constexpr char kFilledInScript[] = R"js((() => {
  const hasEdits = (root) =>
      !!root.querySelector(":user-valid, :user-invalid") ||
      [...root.querySelectorAll("*")].some(
          (e) => e.files?.length > 0 || (e.shadowRoot && hasEdits(e.shadowRoot)));
  const active = document.activeElement;
  return hasEdits(document) || !!(active?.isContentEditable && active.textContent.trim());
})())js";

// La page s'allonge au fil de son chargement : on réessaie, 10 secondes au
// maximum, jusqu'à ce que l'endroit existe ou que l'utilisateur bouge lui-même.
constexpr char kScrollScript[] = R"js((left, top) => {
  let tries = 200;
  const timer = setInterval(() => {
    scrollTo({ left, top, behavior: "instant" });
    if (--tries === 0 || Math.abs(scrollY - top) <= 2) clearInterval(timer);
  }, 50);
  for (const type of ["wheel", "pointerdown", "keydown"]) {
    addEventListener(type, () => clearInterval(timer), { capture: true, once: true, passive: true });
  }
})js";

// Retourne nullptr si le script échoue.
CefRefPtr<CefV8Value> Eval(CefRefPtr<CefV8Context> context, const char* script) {
  CefRefPtr<CefV8Value> value;
  CefRefPtr<CefV8Exception> error;
  return context->Eval(script, CefString(), 0, value, error) ? value : nullptr;
}

int EvalInt(CefRefPtr<CefV8Context> context, const char* script) {
  CefRefPtr<CefV8Value> value = Eval(context, script);
  return value && value->IsInt() ? value->GetIntValue() : 0;
}

// Processus d'un cadre. CEF ne le donne pas directement, mais l'identifiant du
// cadre commence par son numéro : « 1F- », puis 32 chiffres hexadécimaux. Ce
// format n'est pas documenté : s'il change, on retourne une chaîne vide.
std::string ProcessOf(const CefString& frame_id) {
  const std::string id = frame_id.ToString();
  const size_t end = id.find('-');
  const bool known = end != std::string::npos && end > 0 && id.size() == end + 33 &&
                     id.find_first_not_of("0123456789ABCDEF", end + 1) == std::string::npos;
  return known ? id.substr(0, end) : std::string();
}

bool HasFrameInProcess(CefRefPtr<CefBrowser> browser, const std::string& process) {
  std::vector<CefString> frames;
  browser->GetFrameIdentifiers(frames);
  return std::any_of(frames.begin(), frames.end(), [&process](const CefString& frame) {
    const std::string other = ProcessOf(frame);
    return other.empty() || other == process;  // dans le doute : oui
  });
}

// Script partagé entre plusieurs onglets d'un site : il tourne dans le
// processus de l'un d'eux, on ne sait pas lequel.
bool HasSharedWorker(CefRefPtr<CefTaskManager> tasks) {
  CefTaskManager::TaskIdList ids;
  tasks->GetTaskIdsList(ids);
  return std::any_of(ids.begin(), ids.end(), [&tasks](int64_t id) {
    CefTaskInfo info;
    return tasks->GetTaskInfo(id, info) && info.type == CEF_TASK_TYPE_SHARED_WORKER;
  });
}

}  // namespace

void RequestPageState(CefRefPtr<CefBrowser> browser, int id) {
  CEF_REQUIRE_UI_THREAD();
  std::vector<CefString> frame_ids;
  browser->GetFrameIdentifiers(frame_ids);
  for (const CefString& frame_id : frame_ids) {
    if (CefRefPtr<CefFrame> frame = browser->GetFrameByIdentifier(frame_id)) {
      CefRefPtr<CefProcessMessage> message = CefProcessMessage::Create(kRequestName);
      message->GetArgumentList()->SetInt(0, id);
      frame->SendProcessMessage(PID_RENDERER, message);
    }
  }
}

std::optional<PageState> ParsePageStateReply(CefRefPtr<CefFrame> frame,
                                             CefProcessId source_process,
                                             CefRefPtr<CefProcessMessage> message) {
  CEF_REQUIRE_UI_THREAD();
  if (source_process != PID_RENDERER || !frame ||
      message->GetName().ToString() != kReplyName) {
    return std::nullopt;
  }
  CefRefPtr<CefListValue> arguments = message->GetArgumentList();
  if (!arguments || arguments->GetSize() != 4 || arguments->GetType(0) != VTYPE_INT ||
      arguments->GetType(1) != VTYPE_BOOL || arguments->GetType(2) != VTYPE_INT ||
      arguments->GetType(3) != VTYPE_INT) {
    return std::nullopt;
  }
  PageState state;
  state.id = arguments->GetInt(0);
  state.filled_in = arguments->GetBool(1);
  state.scroll_x = std::clamp(arguments->GetInt(2), -kMaxScroll, kMaxScroll);
  state.scroll_y = std::clamp(arguments->GetInt(3), -kMaxScroll, kMaxScroll);
  return state;
}

bool ClosePage(CefRefPtr<CefBrowser> browser,
               const std::vector<CefRefPtr<CefBrowser>>& other_tabs) {
  CEF_REQUIRE_UI_THREAD();
  const std::string process = ProcessOf(browser->GetMainFrame()->GetIdentifier());
  CefRefPtr<CefTaskManager> tasks = CefTaskManager::GetTaskManager();
  if (process.empty() || !tasks || (!other_tabs.empty() && HasSharedWorker(tasks))) {
    return false;
  }
  for (CefRefPtr<CefBrowser> other : other_tabs) {
    if (HasFrameInProcess(other, process)) {
      return false;
    }
  }
  return tasks->KillTask(tasks->GetTaskIdForBrowserId(browser->GetIdentifier()));
}

void RestoreScroll(CefRefPtr<CefFrame> frame, const PageState& state) {
  CEF_REQUIRE_UI_THREAD();
  if (state.scroll_x == 0 && state.scroll_y == 0) {
    return;
  }
  // SECURITY: seuls deux nombres entiers sont ajoutés au script.
  frame->ExecuteJavaScript("(" + std::string(kScrollScript) + ")(" +
                               std::to_string(state.scroll_x) + ", " +
                               std::to_string(state.scroll_y) + ")",
                           CefString(), 0);
}

bool HandlePageStateRequest(CefRefPtr<CefFrame> frame,
                            CefProcessId source_process,
                            CefRefPtr<CefProcessMessage> message) {
  if (source_process != PID_BROWSER || message->GetName().ToString() != kRequestName) {
    return false;
  }
  CEF_REQUIRE_RENDERER_THREAD();
  CefRefPtr<CefListValue> arguments = message->GetArgumentList();
  CefRefPtr<CefV8Context> context = frame ? frame->GetV8Context() : nullptr;
  if (!arguments || arguments->GetSize() != 1 || arguments->GetType(0) != VTYPE_INT ||
      !context || !context->Enter()) {
    return true;
  }
  // Un script échoue si la page a remplacé les fonctions du navigateur. Dans le
  // doute, elle est gardée.
  CefRefPtr<CefV8Value> filled_in = Eval(context, kFilledInScript);
  CefRefPtr<CefProcessMessage> reply = CefProcessMessage::Create(kReplyName);
  CefRefPtr<CefListValue> values = reply->GetArgumentList();
  values->SetInt(0, arguments->GetInt(0));
  values->SetBool(1, !filled_in || !filled_in->IsBool() || filled_in->GetBoolValue());
  values->SetInt(2, EvalInt(context, "scrollX | 0"));
  values->SetInt(3, EvalInt(context, "scrollY | 0"));
  frame->SendProcessMessage(PID_BROWSER, reply);
  context->Exit();
  return true;
}

}  // namespace gotthard
