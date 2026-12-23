// Barre du haut : onglets + barre d'adresse.
// SECURITY: les titres et adresses viennent du web : uniquement textContent,
// jamais innerHTML.

import { send, subscribe, type TabInfo, type UiState } from "./bridge.js";

const PLACEHOLDER = "Rechercher ou saisir une adresse";
const REFUSED = "Adresse refusée : ce type d'adresse est bloqué (file:, javascript:, ...)";
const SAFE_REFUSED = "La vue sûre s'ouvre uniquement sur une page web";
const SHIELD_OPEN = "Vue sûre : page sans JavaScript (Ctrl+Maj+S)";
const SHIELD_CLOSE = "Revenir à la vue normale (Ctrl+Maj+S)";
const READER = "Mode lecture : copie de la page de la vue normale, sans JavaScript";
const READER_UNAVAILABLE = "Rien à copier : cette page n'est pas ouverte dans la vue normale";
const SVG_NS = "http://www.w3.org/2000/svg";

function getElement<T extends HTMLElement>(id: string): T {
  const element = document.getElementById(id);
  if (!element) {
    throw new Error(`Élément #${id} introuvable`);
  }
  return element as T;
}

const tabsElement = getElement<HTMLDivElement>("tabs");
const address = getElement<HTMLInputElement>("address");
const shield = getElement<HTMLButtonElement>("shield");
const modes = getElement<HTMLDivElement>("modes");
const readerMode = getElement<HTMLButtonElement>("mode-reader");
const safeMode = getElement<HTMLButtonElement>("mode-safe");

// Icône du bouclier, construite élément par élément (pas d'innerHTML).
function buildShieldIcon(): SVGSVGElement {
  const svg = document.createElementNS(SVG_NS, "svg");
  svg.setAttribute("viewBox", "0 0 16 16");
  svg.setAttribute("width", "16");
  svg.setAttribute("height", "16");
  svg.setAttribute("aria-hidden", "true");
  const path = document.createElementNS(SVG_NS, "path");
  path.setAttribute("d", "M8 1.5 2.5 3.5v4c0 3.4 2.3 5.9 5.5 7 3.2-1.1 5.5-3.6 5.5-7v-4z");
  svg.append(path);
  return svg;
}
shield.append(buildShieldIcon());

shield.addEventListener("click", () => {
  send({ cmd: "toggle_safe_view" }).catch(() => {
    address.value = "";
    address.placeholder = SAFE_REFUSED;
    address.focus();
  });
});

// Choix du mode de la vue sûre. Refus du core : la page vient de changer, l'état
// qui arrive remettra les boutons à jour.
readerMode.addEventListener("click", () => {
  send({ cmd: "open_reader_view" }).catch(() => undefined);
});
safeMode.addEventListener("click", () => {
  send({ cmd: "open_safe_view" }).catch(() => undefined);
});

let shownUrl = "";     // Adresse affichée (pour ne pas écraser la saisie).
let submitted = false; // Entrée pressée : la saisie laissera place à la vraie adresse.
let activeTabId = 0;

function tabLabel(tab: TabInfo): string {
  return tab.title || tab.url || "Nouvel onglet";
}

function createTab(tab: TabInfo): HTMLElement {
  const element = document.createElement("div");
  element.className = tab.active ? "tab active" : "tab";
  element.setAttribute("role", "tab");
  element.setAttribute("aria-selected", String(tab.active));
  element.title = tab.title || tab.url;  // Info-bulle (texte brut).

  const title = document.createElement("span");
  title.className = "tab-title";
  title.textContent = tabLabel(tab);

  const close = document.createElement("button");
  close.className = "tab-close";
  close.textContent = "×";
  close.title = "Fermer l'onglet (Ctrl+W)";
  close.addEventListener("click", (event) => {
    event.stopPropagation();
    void send({ cmd: "close_tab", id: tab.id });
  });

  element.addEventListener("click", () => {
    void send({ cmd: "activate_tab", id: tab.id });
  });
  // Clic du milieu sur un onglet : le fermer.
  element.addEventListener("auxclick", (event) => {
    if (event.button === 1) {
      void send({ cmd: "close_tab", id: tab.id });
    }
  });

  element.append(title, close);
  return element;
}

function render(state: UiState): void {
  const items: HTMLElement[] = state.tabs.map(createTab);

  const newTab = document.createElement("button");
  newTab.className = "new-tab";
  newTab.textContent = "+";
  newTab.title = "Nouvel onglet (Ctrl+T)";
  newTab.addEventListener("click", () => {
    void send({ cmd: "new_tab" });
  });
  items.push(newTab);

  tabsElement.replaceChildren(...items);

  // Barre d'adresse : mise à jour seulement si l'adresse a changé ou si on a
  // changé d'onglet, pour ne pas écraser ce que l'utilisateur tape.
  // SECURITY: après Entrée aussi, même si la page n'a pas changé (téléchargement
  // par exemple) : l'adresse demandée ne doit pas rester au-dessus d'un autre site.
  const active = state.tabs.find((tab) => tab.active);
  const safe = active?.safe ?? false;
  shield.classList.toggle("active", safe);
  shield.setAttribute("aria-pressed", String(safe));
  shield.title = safe ? SHIELD_CLOSE : SHIELD_OPEN;
  const reader = active?.reader ?? false;
  modes.hidden = !safe;
  readerMode.setAttribute("aria-pressed", String(reader));
  safeMode.setAttribute("aria-pressed", String(!reader));
  readerMode.disabled = !reader && !active?.readable;
  readerMode.title = readerMode.disabled ? READER_UNAVAILABLE : READER;
  const url = active?.url ?? "";
  const tabChanged = (active?.id ?? 0) !== activeTabId;
  activeTabId = active?.id ?? 0;
  if (tabChanged || submitted || url !== shownUrl) {
    address.value = url;
    shownUrl = url;
    submitted = false;
    address.placeholder = PLACEHOLDER;
  }
}

address.addEventListener("keydown", (event) => {
  if (event.key === "Enter") {
    event.preventDefault();
    submitted = true;
    // Le core décide si l'adresse est acceptée (http/https uniquement).
    send({ cmd: "navigate", input: address.value }).then(
      () => {
        address.placeholder = PLACEHOLDER;
      },
      () => {
        submitted = false;
        address.value = "";
        address.placeholder = REFUSED;
      },
    );
  } else if (event.key === "Escape") {
    address.value = shownUrl;
    address.select();
  }
});

address.addEventListener("input", () => {
  submitted = false;
  address.placeholder = PLACEHOLDER;
});

subscribe("toolbar", (event) => {
  switch (event.type) {
    case "state":
      render(event.state);
      break;
    case "focus_address":
      address.focus();
      address.select();
      break;
    case "palette_open":
    case "safe_frame":
    case "safe_status":
      break;
  }
});
