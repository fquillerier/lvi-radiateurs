// ---------- Home Assistant : la page Accueil du module, alimentée par Home Assistant au lieu du module.
// Placé par outils/carte_ha.py dans la page, avant son démarrage. frameElement.carte : la carte (ha/carte.js).
const CARTE = frameElement.carte;
api = async (chemin) => {
  const [route, q] = chemin.split("?");
  if (route === "/api/action") return CARTE.commander(new URLSearchParams(q));
  if (route === "/api/etat") return CARTE.etat();
  if (route === "/api/historique") return CARTE.historique(+new URLSearchParams(q).get("heures"));
  if (route === "/api/trames") return {now: 0, last: 0, lost: false, frames: []};
  if (route === "/api/module") return {version: "ha", titre: "Chauffage", auth: true, connecte: true, meteo: CARTE.etat().meteo};
  throw new Error("absent de Home Assistant : " + route);
};
// Les pages de Plus règlent le module : elles restent dans l'application.
const ouvrirVue = show;
show = v => { if (["home", "room", "hist"].includes(v)) ouvrirVue(v); };
// Sous la météo : version et heure de démarrage du module.
const ligneModule = document.createElement("section");
ligneModule.className = "wxcard";
ligneModule.id = "version";
$("wx").after(ligneModule);
function jourHeure(d) {
  const hier = new Date();
  hier.setDate(hier.getDate() - 1);
  const jour = d.toDateString() === new Date().toDateString() ? "aujourd'hui" : d.toDateString() === hier.toDateString() ? "hier" : "le " + d.toLocaleDateString("fr-FR", {day: "numeric", month: "short"});
  return jour + " à " + pad(d.getHours()) + ":" + pad(d.getMinutes());
}
function afficherVersion(hors) {
  const {version, demarre} = CARTE.module(), quand = demarre ? jourHeure(new Date(demarre * 1000)) : "";
  ligneModule.innerHTML = "<span>Module" + (version ? " version <b>" + esc(version) + "</b>" : "") + " · " + (!quand ? "heure de démarrage inconnue" : hors ? "dernier démarrage connu : " + quand : "démarré " + quand) + "</span>";
}
// L'en-tête et la météo sont ceux du socle ; la liaison est celle du module avec Home Assistant.
const moduleDuSocle = afficherModule;
afficherModule = () => {
  const hors = CARTE.horsDepuis(), d = new Date(hors);
  SOCLE.enLigne = !hors;
  moduleDuSocle();
  afficherVersion(hors);
  SOCLE.injoignable = !!hors;
  SOCLE.vuesCommande.forEach(v => $("v-" + v).classList.toggle("fige", !!hors));
  $("horsLigne").classList.toggle("show", !!hors);
  $("horsLigne").textContent = hors ? "Module déconnecté depuis " + (d.toDateString() === new Date().toDateString() ? pad(d.getHours()) + ":" + pad(d.getMinutes()) : "le " + heureTxt(hors / 1000)) +
    ". Voici les dernières valeurs reçues. S'il est alimenté, il continue son programme, mais les commandes sont bloquées ici." : "";
};
$("rfBtn").onclick = async () => {
  const b = $("rfBtn");
  if (b.disabled) return;
  b.disabled = true;
  b.classList.add("spin");
  toast(await CARTE.rafraichir());
  b.classList.remove("spin");
  b.disabled = false;
};
appliquerTheme = () => {
  const sombre = CARTE.sombre();
  document.documentElement.classList.toggle("dark", sombre);
  document.documentElement.dataset.theme = sombre ? "dark" : "light";
};
// Appelée par la carte à chaque changement dans Home Assistant.
window.actualiser = async () => { appliquerTheme(); afficherModule(); await tick(); CARTE.pret(); };
addEventListener("load", () => window.actualiser());
