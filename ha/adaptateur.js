// ---------- Home Assistant : la page Accueil du module, alimentée par Home Assistant au lieu du module.
// Placé par outils/carte_ha.py dans la page, avant son démarrage. frameElement.carte : la carte (ha/carte.js).
const CARTE = frameElement.carte;
api = async (chemin) => {
  const [route, q] = chemin.split("?");
  if (route === "/api/action") return CARTE.commander(new URLSearchParams(q));
  if (route === "/api/etat") return CARTE.etat();
  if (route === "/api/trames") return {now: 0, last: 0, lost: false, frames: []};
  if (route === "/api/module") return {version: "ha", auth: true, connecte: true, meteo: CARTE.etat().meteo};
  throw new Error("absent de Home Assistant : " + route);
};
// Seuls l'Accueil et le détail d'une pièce existent ici ; l'historique est celui de Home Assistant.
const ouvrirVue = show;
show = v => {
  if (v === "home" || v === "room") ouvrirVue(v);
  else if (v === "hist") CARTE.historique(S.hroom);
};
// L'en-tête est celui de Home Assistant : restent la météo et le bandeau de déconnexion.
afficherModule = () => {
  if (SOCLE.module) afficherMeteo(SOCLE.module.meteo);
  const hors = CARTE.horsDepuis(), d = new Date(hors);
  SOCLE.injoignable = !!hors;
  SOCLE.vuesCommande.forEach(v => $("v-" + v).classList.toggle("fige", !!hors));
  $("horsLigne").classList.toggle("show", !!hors);
  $("horsLigne").textContent = hors ? "Module déconnecté depuis " + (d.toDateString() === new Date().toDateString() ? pad(d.getHours()) + ":" + pad(d.getMinutes()) : "le " + heureTxt(hors / 1000)) +
    ". Voici les dernières valeurs reçues. S'il est alimenté, il continue son programme, mais les commandes sont bloquées ici." : "";
};
appliquerTheme = () => {
  const sombre = CARTE.sombre();
  document.documentElement.classList.toggle("dark", sombre);
  document.documentElement.dataset.theme = sombre ? "dark" : "light";
};
// Appelée par la carte à chaque changement dans Home Assistant.
window.actualiser = async () => { appliquerTheme(); afficherModule(); await tick(); CARTE.pret(); };
addEventListener("load", () => window.actualiser());
