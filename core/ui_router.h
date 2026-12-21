#pragma once

#include "include/wrapper/cef_message_router.h"

namespace gotthard {

// Configuration du canal UI <-> core. Doit être identique dans le processus
// principal et dans les processus de rendu.
inline CefMessageRouterConfig MakeUiRouterConfig() {
  CefMessageRouterConfig config;
  config.js_query_function = "gotthardQuery";
  config.js_cancel_function = "gotthardQueryCancel";
  return config;
}

}  // namespace gotthard
