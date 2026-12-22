// Vue sûre : affiche l'image de la page rendue par le safe-engine et
// transmet au core la taille, le défilement et les clics.
// SECURITY: rien ne vient du site sous forme de HTML ; le message d'état est
// inséré avec textContent uniquement.

import { send, subscribe, type SafeStatus } from "./bridge.js";

const LINE_HEIGHT = 40;  // Pixels CSS par ligne (molette, flèches).

function getElement<T extends HTMLElement>(id: string): T {
  const element = document.getElementById(id);
  if (!element) {
    throw new Error(`Élément #${id} introuvable`);
  }
  return element as T;
}

const frame = getElement<HTMLImageElement>("frame");
const statusElement = getElement<HTMLDivElement>("status");

function clamp(value: number, min: number, max: number): number {
  return Math.min(max, Math.max(min, value));
}

// Taille en pixels réels de l'écran (l'image est rendue à cette taille, puis
// affichée à la taille CSS : nette sur les écrans haute densité).
function sendViewport(): void {
  const ratio = window.devicePixelRatio || 1;
  const width = Math.round(window.innerWidth * ratio);
  const height = Math.round(window.innerHeight * ratio);
  if (width < 1 || height < 1) {
    return;  // Vue cachée : rien à rendre.
  }
  void send({
    cmd: "safe_viewport",
    width: clamp(width, 1, 4096),
    height: clamp(height, 1, 4096),
    scale: clamp(Math.round(ratio * 100), 50, 400),
  });
}

// Défilement regroupé par image d'animation (pas un message par cran).
let pendingScroll = 0;
let scrollScheduled = false;

function scrollBy(cssPixels: number): void {
  pendingScroll += cssPixels;
  if (scrollScheduled) {
    return;
  }
  scrollScheduled = true;
  requestAnimationFrame(() => {
    scrollScheduled = false;
    const delta = Math.round(clamp(pendingScroll * (window.devicePixelRatio || 1), -1e7, 1e7));
    pendingScroll = 0;
    if (delta !== 0) {
      void send({ cmd: "safe_scroll", delta });
    }
  });
}

function setStatus(status: SafeStatus, message: string): void {
  let text = message;
  if (!text && status === "loading") {
    text = "Chargement en mode sûr…";
  }
  statusElement.textContent = text;
  statusElement.hidden = text.length === 0;
  statusElement.classList.toggle("error", status === "error");
  if (status === "error") {
    frame.hidden = true;
  }
}

window.addEventListener("resize", sendViewport);

window.addEventListener("wheel", (event) => {
  event.preventDefault();
  let delta = event.deltaY;
  if (event.deltaMode === WheelEvent.DOM_DELTA_LINE) {
    delta *= LINE_HEIGHT;
  } else if (event.deltaMode === WheelEvent.DOM_DELTA_PAGE) {
    delta *= window.innerHeight;
  }
  scrollBy(delta);
}, { passive: false });

window.addEventListener("keydown", (event) => {
  const page = Math.max(LINE_HEIGHT, window.innerHeight - LINE_HEIGHT);
  switch (event.key) {
    case "ArrowDown":
      scrollBy(LINE_HEIGHT);
      break;
    case "ArrowUp":
      scrollBy(-LINE_HEIGHT);
      break;
    case "PageDown":
    case " ":
      scrollBy(event.shiftKey ? -page : page);
      break;
    case "PageUp":
      scrollBy(-page);
      break;
    case "Home":
      scrollBy(-1e7);
      break;
    case "End":
      scrollBy(1e7);
      break;
    default:
      return;
  }
  event.preventDefault();
});

frame.addEventListener("click", (event) => {
  const ratio = window.devicePixelRatio || 1;
  void send({
    cmd: "safe_click",
    x: clamp(Math.round(event.offsetX * ratio), 0, 100000),
    y: clamp(Math.round(event.offsetY * ratio), 0, 100000),
  });
});

subscribe("safe", (event) => {
  switch (event.type) {
    case "safe_frame":
      // SECURITY: 0 = aucune image pour l'adresse affichée. L'ancienne page
      // est cachée : elle ne doit pas passer pour la nouvelle.
      if (event.seq === 0) {
        frame.hidden = true;
        frame.removeAttribute("src");
        break;
      }
      // L'image est servie par le core ; le numéro évite le cache.
      frame.src = `safe-frame.bmp?n=${event.seq}`;
      frame.hidden = false;
      break;
    case "safe_status":
      setStatus(event.status, event.message);
      // La vue vient peut-être d'apparaître : on redonne sa taille.
      sendViewport();
      break;
    case "state":
    case "focus_address":
    case "palette_open":
      break;
  }
});

sendViewport();
