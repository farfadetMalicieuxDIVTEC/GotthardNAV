// Canal de communication avec le core C++ (CefMessageRouter).
//
// SECURITY: la fonction window.gotthardQuery n'existe que dans les pages
// gotthard://ui/ (injectée par le core). Le core valide chaque message :
// ce fichier ne fait que les mettre en forme.

export interface TabInfo {
  id: number;
  title: string;
  url: string;
  active: boolean;
}

export interface UiState {
  tabs: TabInfo[];
}

// Messages envoyés par le core.
export type CoreEvent =
  | { type: "state"; state: UiState }
  | { type: "focus_address" }
  | { type: "palette_open" };

// Commandes envoyées au core (liste blanche, identique côté C++).
export type Command =
  | { cmd: "new_tab" }
  | { cmd: "close_tab"; id: number }
  | { cmd: "activate_tab"; id: number }
  | { cmd: "next_tab" }
  | { cmd: "prev_tab" }
  | { cmd: "navigate"; input: string }
  | { cmd: "reload" }
  | { cmd: "back" }
  | { cmd: "forward" }
  | { cmd: "focus_address" }
  | { cmd: "palette_close" }     // Échap : cache la palette, focus sur la page.
  | { cmd: "palette_dismiss" }   // Clic ailleurs : cache la palette seulement.
  | { cmd: "quit" };

export type PageName = "toolbar" | "palette";

interface QueryOptions {
  request: string;
  persistent?: boolean;
  onSuccess: (response: string) => void;
  onFailure: (code: number, message: string) => void;
}

declare global {
  interface Window {
    gotthardQuery?: (options: QueryOptions) => number;
  }
}

function query(options: QueryOptions): void {
  if (!window.gotthardQuery) {
    throw new Error("Canal gotthard indisponible");
  }
  window.gotthardQuery(options);
}

// Envoie une commande. La promesse est rejetée si le core la refuse.
export function send(command: Command): Promise<void> {
  return new Promise((resolve, reject) => {
    query({
      request: JSON.stringify(command),
      onSuccess: () => resolve(),
      onFailure: (_code, message) => reject(new Error(message)),
    });
  });
}

function isTabInfo(value: unknown): value is TabInfo {
  if (typeof value !== "object" || value === null) {
    return false;
  }
  const tab = value as Record<string, unknown>;
  return (
    typeof tab["id"] === "number" &&
    typeof tab["title"] === "string" &&
    typeof tab["url"] === "string" &&
    typeof tab["active"] === "boolean"
  );
}

function parseEvent(text: string): CoreEvent | null {
  let data: unknown;
  try {
    data = JSON.parse(text);
  } catch {
    return null;
  }
  if (typeof data !== "object" || data === null) {
    return null;
  }
  const event = data as Record<string, unknown>;
  switch (event["type"]) {
    case "state": {
      const state = event["state"] as Record<string, unknown> | undefined;
      const tabs = state?.["tabs"];
      if (!Array.isArray(tabs) || !tabs.every(isTabInfo)) {
        return null;
      }
      return { type: "state", state: { tabs } };
    }
    case "focus_address":
      return { type: "focus_address" };
    case "palette_open":
      return { type: "palette_open" };
    default:
      return null;
  }
}

// S'abonne aux messages du core pour cette page (requête persistante).
export function subscribe(page: PageName, onEvent: (event: CoreEvent) => void): void {
  query({
    request: JSON.stringify({ cmd: "subscribe", page }),
    persistent: true,
    onSuccess: (response) => {
      const event = parseEvent(response);
      if (event) {
        onEvent(event);
      }
    },
    onFailure: (_code, message) => {
      console.error("Abonnement refusé :", message);
    },
  });
}
