// Barre du haut : onglets + barre d'adresse.
// SECURITY: les titres et adresses viennent du web : uniquement textContent,
// jamais innerHTML.

import { send, subscribe, type TabInfo, type UiState } from "./bridge.js";

const PLACEHOLDER = "Rechercher ou saisir une adresse";
const REFUSED = "Adresse refusée : ce type d'adresse est bloqué (file:, javascript:, ...)";

function getElement<T extends HTMLElement>(id: string): T {
  const element = document.getElementById(id);
  if (!element) {
    throw new Error(`Élément #${id} introuvable`);
  }
  return element as T;
}

const tabsElement = getElement<HTMLDivElement>("tabs");
const address = getElement<HTMLInputElement>("address");

let shownUrl = "";     // Adresse affichée (pour ne pas écraser la saisie).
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
  const active = state.tabs.find((tab) => tab.active);
  const url = active?.url ?? "";
  const tabChanged = (active?.id ?? 0) !== activeTabId;
  activeTabId = active?.id ?? 0;
  if (tabChanged || url !== shownUrl) {
    address.value = url;
    shownUrl = url;
    address.placeholder = PLACEHOLDER;
  }
}

address.addEventListener("keydown", (event) => {
  if (event.key === "Enter") {
    event.preventDefault();
    // Le core décide si l'adresse est acceptée (http/https uniquement).
    send({ cmd: "navigate", input: address.value }).then(
      () => {
        address.placeholder = PLACEHOLDER;
      },
      () => {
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
      break;
  }
});
