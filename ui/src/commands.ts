// Liste des commandes de la palette (Ctrl+K).
// Règle du projet : toute nouvelle fonctionnalité commence par une commande ici.

import type { Command, UiState } from "./bridge.js";

export interface PaletteItem {
  label: string;
  hint: string;       // Raccourci ou précision, affiché à droite.
  command: Command;
}

function staticCommands(state: UiState): PaletteItem[] {
  const active = state.tabs.find((tab) => tab.active);
  const items: PaletteItem[] = [
    { label: "Nouvel onglet", hint: "Ctrl+T", command: { cmd: "new_tab" } },
  ];
  if (active) {
    items.push({ label: "Fermer l'onglet", hint: "Ctrl+W", command: { cmd: "close_tab", id: active.id } });
  }
  items.push(
    { label: "Onglet suivant", hint: "Ctrl+Tab", command: { cmd: "next_tab" } },
    { label: "Onglet précédent", hint: "Ctrl+Maj+Tab", command: { cmd: "prev_tab" } },
    { label: "Aller à l'adresse", hint: "Ctrl+L", command: { cmd: "focus_address" } },
  );
  // Vue sûre : seulement les actions utiles depuis la vue affichée.
  if (active?.safe) {
    items.push({ label: "Revenir à la vue normale", hint: "Ctrl+Maj+S", command: { cmd: "toggle_safe_view" } });
  }
  if (active?.url && !active.reader && (!active.safe || active.readable)) {
    items.push({
      label: "Mode lecture (copie de la page, sans JavaScript)",
      hint: active.safe ? "" : "Ctrl+Maj+S",
      command: { cmd: "open_reader_view" },
    });
  }
  if (active?.url && (!active.safe || active.reader)) {
    items.push({
      label: "Mode sûr (page retéléchargée sans cookies, sans JavaScript)",
      hint: "",
      command: { cmd: "open_safe_view" },
    });
  }
  items.push(
    { label: "Recharger la page", hint: "", command: { cmd: "reload" } },
    { label: "Page précédente", hint: "", command: { cmd: "back" } },
    { label: "Page suivante", hint: "", command: { cmd: "forward" } },
    { label: "Quitter gotthard", hint: "", command: { cmd: "quit" } },
  );
  return items;
}

function tabCommands(state: UiState): PaletteItem[] {
  return state.tabs
    .filter((tab) => !tab.active)
    .map((tab) => ({
      label: `Aller à l'onglet : ${tab.title || tab.url || "Nouvel onglet"}`,
      hint: tab.url,
      command: { cmd: "activate_tab", id: tab.id } as Command,
    }));
}

function searchEngineCommands(state: UiState): PaletteItem[] {
  return state.searchEngines.map((engine) => ({
    label: `Moteur de recherche : ${engine.name}`,
    hint: engine.id === state.searchEngine ? "actif" : "",
    command: { cmd: "set_search_engine", id: engine.id } as Command,
  }));
}

export function buildItems(state: UiState): PaletteItem[] {
  return [...staticCommands(state), ...tabCommands(state), ...searchEngineCommands(state)];
}

// Minuscules, sans accents : « recharger » trouve « Recharger ».
function normalize(text: string): string {
  return text.normalize("NFD").replace(/[\u0300-\u036f]/g, "").toLowerCase();
}

// Garde les éléments qui contiennent tous les mots tapés ; ceux dont le
// libellé commence par le premier mot passent en tête.
export function filterItems(items: PaletteItem[], query: string): PaletteItem[] {
  const words = normalize(query).split(/\s+/).filter((word) => word.length > 0);
  if (words.length === 0) {
    return items;
  }
  const scored: { item: PaletteItem; score: number }[] = [];
  for (const item of items) {
    const label = normalize(item.label);
    const haystack = `${label} ${normalize(item.hint)}`;
    if (words.every((word) => haystack.includes(word))) {
      const first = words[0] ?? "";
      const score = label.startsWith(first) ? 0 : label.includes(first) ? 1 : 2;
      scored.push({ item, score });
    }
  }
  scored.sort((a, b) => a.score - b.score);
  return scored.map((entry) => entry.item);
}
