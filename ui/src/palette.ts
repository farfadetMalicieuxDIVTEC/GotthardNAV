// Palette de commandes (Ctrl+K), affichée par-dessus la page.
// SECURITY: les titres d'onglets viennent du web : uniquement textContent.

import { EMPTY_STATE, send, subscribe, type UiState } from "./bridge.js";
import { buildItems, filterItems, type PaletteItem } from "./commands.js";

function getElement<T extends HTMLElement>(id: string): T {
  const element = document.getElementById(id);
  if (!element) {
    throw new Error(`Élément #${id} introuvable`);
  }
  return element as T;
}

const input = getElement<HTMLInputElement>("query");
const results = getElement<HTMLUListElement>("results");

let state: UiState = EMPTY_STATE;
let visibleItems: PaletteItem[] = [];
let selected = 0;

function render(): void {
  visibleItems = filterItems(buildItems(state), input.value);
  selected = Math.min(selected, Math.max(visibleItems.length - 1, 0));

  const rows = visibleItems.map((item, index) => {
    const row = document.createElement("li");
    row.className = index === selected ? "palette-item selected" : "palette-item";
    row.setAttribute("role", "option");
    row.setAttribute("aria-selected", String(index === selected));

    const label = document.createElement("span");
    label.className = "palette-label";
    label.textContent = item.label;

    const hint = document.createElement("span");
    hint.className = "palette-hint";
    hint.textContent = item.hint;

    row.append(label, hint);
    // mousedown (et non click) : agit avant que la palette perde le focus.
    row.addEventListener("mousedown", (event) => {
      event.preventDefault();
      run(item);
    });
    return row;
  });

  if (rows.length === 0) {
    const empty = document.createElement("li");
    empty.className = "palette-empty";
    empty.textContent = "Aucune commande trouvée";
    rows.push(empty);
  }
  results.replaceChildren(...rows);
  results.children[selected]?.scrollIntoView({ block: "nearest" });
}

// Le core ferme la palette lui-même quand il reçoit une commande d'ici.
function run(item: PaletteItem): void {
  send(item.command).catch(() => {
    void send({ cmd: "palette_close" });
  });
}

input.addEventListener("input", () => {
  selected = 0;
  render();
});

input.addEventListener("keydown", (event) => {
  switch (event.key) {
    case "ArrowDown":
      event.preventDefault();
      if (visibleItems.length > 0) {
        selected = (selected + 1) % visibleItems.length;
        render();
      }
      break;
    case "ArrowUp":
      event.preventDefault();
      if (visibleItems.length > 0) {
        selected = (selected - 1 + visibleItems.length) % visibleItems.length;
        render();
      }
      break;
    case "Enter": {
      event.preventDefault();
      const item = visibleItems[selected];
      if (item) {
        run(item);
      }
      break;
    }
    case "Escape":
      event.preventDefault();
      void send({ cmd: "palette_close" });
      break;
  }
});

// Clic en dehors de la palette : on la cache sans déplacer le focus.
window.addEventListener("blur", () => {
  void send({ cmd: "palette_dismiss" }).catch(() => undefined);
});

subscribe("palette", (event) => {
  switch (event.type) {
    case "state":
      state = event.state;
      render();
      break;
    case "palette_open":
      input.value = "";
      selected = 0;
      render();
      input.focus();
      break;
    case "safe_frame":
    case "safe_status":
    case "focus_address":
      break;
  }
});
