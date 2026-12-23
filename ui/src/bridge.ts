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
  safe: boolean;      // true : l'onglet affiche la vue sûre (safe-engine).
  reader: boolean;    // Vue sûre en mode lecture (sinon : mode sûr).
  readable: boolean;  // Le mode lecture est possible pour la page de la vue sûre.
}

export interface SearchEngineInfo {
  id: string;
  name: string;
}

export interface UiState {
  tabs: TabInfo[];
  searchEngine: string;              // identifiant du moteur actif
  searchEngines: SearchEngineInfo[]; // moteurs proposés
}

export const EMPTY_STATE: UiState = { tabs: [], searchEngine: "", searchEngines: [] };

// Messages envoyés par le core.
export type SafeStatus = "idle" | "loading" | "ready" | "error";

export type CoreEvent =
  | { type: "state"; state: UiState }
  | { type: "focus_address" }
  | { type: "palette_open" }
  | { type: "safe_frame"; seq: number }                         // Nouvelle image (0 : aucune).
  | { type: "safe_status"; status: SafeStatus; message: string }; // État de la vue sûre.

// Commandes envoyées au core (liste blanche, identique côté C++).
export type Command =
  | { cmd: "new_tab" }
  | { cmd: "close_tab"; id: number }
  | { cmd: "activate_tab"; id: number }
  | { cmd: "next_tab" }
  | { cmd: "prev_tab" }
  | { cmd: "navigate"; input: string }   // adresse ou recherche : le core décide
  | { cmd: "set_search_engine"; id: string }
  | { cmd: "reload" }
  | { cmd: "back" }
  | { cmd: "forward" }
  | { cmd: "focus_address" }
  | { cmd: "palette_close" }     // Échap : cache la palette, focus sur la page.
  | { cmd: "palette_dismiss" }   // Clic ailleurs : cache la palette seulement.
  | { cmd: "toggle_safe_view" }  // Bouclier : vue normale <-> vue sûre (lecture).
  | { cmd: "open_reader_view" }  // Mode lecture : copie de la page, sans script.
  | { cmd: "open_safe_view" }    // Mode sûr : page retéléchargée sans cookies.
  | { cmd: "quit" }
  // Réservées à la page safe.html (le core refuse ailleurs).
  | { cmd: "safe_viewport"; width: number; height: number; scale: number }
  | { cmd: "safe_scroll"; delta: number }
  | { cmd: "safe_click"; x: number; y: number };

export type PageName = "toolbar" | "palette" | "safe";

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
    typeof tab["active"] === "boolean" &&
    typeof tab["safe"] === "boolean" &&
    typeof tab["reader"] === "boolean" &&
    typeof tab["readable"] === "boolean"
  );
}

function isSearchEngineInfo(value: unknown): value is SearchEngineInfo {
  if (typeof value !== "object" || value === null) {
    return false;
  }
  const engine = value as Record<string, unknown>;
  return typeof engine["id"] === "string" && typeof engine["name"] === "string";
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
      const searchEngine = state?.["searchEngine"];
      const searchEngines = state?.["searchEngines"];
      if (!Array.isArray(tabs) || !tabs.every(isTabInfo) ||
          typeof searchEngine !== "string" ||
          !Array.isArray(searchEngines) || !searchEngines.every(isSearchEngineInfo)) {
        return null;
      }
      return { type: "state", state: { tabs, searchEngine, searchEngines } };
    }
    case "focus_address":
      return { type: "focus_address" };
    case "palette_open":
      return { type: "palette_open" };
    case "safe_frame": {
      const seq = event["seq"];
      if (typeof seq !== "number" || !Number.isInteger(seq) || seq < 0) {
        return null;
      }
      return { type: "safe_frame", seq };
    }
    case "safe_status": {
      const status = event["status"];
      const message = event["message"];
      if ((status !== "idle" && status !== "loading" && status !== "ready" && status !== "error") ||
          typeof message !== "string") {
        return null;
      }
      return { type: "safe_status", status, message };
    }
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
