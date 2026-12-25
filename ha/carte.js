// Chauffage pour Home Assistant (radiateurs LVI, module à partir de la version 2.12.0)
// Carte personnalisée (type: custom:chauffage-carte) : la page Accueil du module, dans un cadre, avec les états et les
// commandes de Home Assistant. Les pièces sont retrouvées seules : aucune n'est à déclarer, même ajoutée plus tard.
// Fichier généré par outils/carte_ha.py du dépôt lvi-radiateurs : ne pas le modifier ici.

const PAGE = "@PAGE@";

const PROGRAMMES = ["Manuel", "Je suis là", "Absent, hors gel", "Absent, arrêt"];
const PRESETS = {0: "Confort", 3: "Éco", 2: "Hors gel"};

class ChauffageCarte extends HTMLElement {
  setConfig() {}
  getCardSize() { return 12; }

  connectedCallback() {
    if (this.shadowRoot) return;
    this.attachShadow({mode: "open"}).innerHTML = `<style>
      :host{display:block;position:relative;height:calc(100vh - var(--header-height,56px));height:calc(100dvh - var(--header-height,56px) - env(safe-area-inset-top,0px));min-height:420px;background:#f3f5f4;color:#10201f}
      :host(.sombre){background:#0f1513;color:#e7eeec}
      iframe{display:block;width:100%;height:100%;border:0}
      iframe.cache{visibility:hidden}
      #attente{position:absolute;inset:0;box-sizing:border-box;padding:16px;max-width:480px;margin:0 auto;font:15px/1.5 system-ui,sans-serif}
      #attente[hidden]{display:none}
      #attente b{display:block;font-size:17px;margin-bottom:6px}
      #attente p{margin:0;opacity:.8}
      #attente.vide{text-align:center;padding-top:64px}
      i{display:block;border-radius:20px;background:currentColor;opacity:.08;height:120px;margin-top:12px}
      i:first-of-type{height:340px}
      .vide i{display:none}
    </style><div id="attente" role="status"><b></b><p></p><i></i><i></i></div>`;
    this.cadre = document.createElement("iframe");
    this.cadre.title = "Chauffage";
    this.cadre.className = "cache";
    this.cadre.carte = this;
    this.cadre.srcdoc = PAGE;
    this.shadowRoot.append(this.cadre);
    this.afficher();
  }

  set hass(hass) {
    const avant = this._hass;
    this._hass = hass;
    // Une pièce ajoutée est déclarée d'abord, puis reçoit ses valeurs : c'est leur arrivée qui compte.
    const nombre = Object.values(hass.states).filter(s => s.attributes.app).length;
    if (!avant || nombre !== this.nombre || avant.entities !== hass.entities || avant.devices !== hass.devices) this.chercher();
    this.nombre = nombre;
    const vus = this.lien ? [this.lien.maison, this.lien.programme, ...this.lien.pieces.map(p => p.id)] : [];
    if (avant && avant.themes === hass.themes && avant.config === hass.config && this.lien && vus.every(id => avant.states[id] === hass.states[id])) return;
    this.afficher();
  }

  // Les capteurs du module portent dans « app » ce que montre l'Accueil ; les commandes sont sur les mêmes appareils.
  chercher() {
    const {states, entities, devices} = this._hass;
    const appareil = id => entities[id] && entities[id].device_id;
    const sur = (dev, domaine) => Object.keys(entities).find(id => entities[id].device_id === dev && id.startsWith(domaine + "."));
    const app = Object.values(states).filter(s => s.attributes.app && appareil(s.entity_id));
    const maison = app.find(s => s.attributes.app.maison);
    if (!maison) { this.lien = null; return; }
    const dev = appareil(maison.entity_id);
    this.lien = {
      maison: maison.entity_id, programme: sur(dev, "select"), arrivee: sur(dev, "datetime"), annuler: sur(dev, "button"),
      pieces: app.filter(s => s.attributes.i != null && (devices[appareil(s.entity_id)] || {}).via_device_id === dev)
        .sort((a, b) => a.attributes.i - b.attributes.i)
        .map(s => ({id: s.entity_id, thermostat: sur(appareil(s.entity_id), "climate"), interroger: sur(appareil(s.entity_id), "button")})),
    };
  }

  afficher() {
    if (!this.shadowRoot || !this._hass) return;
    this.classList.toggle("sombre", this.sombre());
    const demarre = this._hass.config && this._hass.config.state !== "RUNNING";
    const a = this.shadowRoot.getElementById("attente"), vide = !this.lien && !demarre;
    a.classList.toggle("vide", vide);
    a.querySelector("b").textContent = vide ? "Aucun module de chauffage trouvé" : "Chargement des radiateurs…";
    a.querySelector("p").textContent = vide ? "Vérifiez que le module est en version 2.12.0 ou plus et connecté à Home Assistant. Les pièces apparaîtront ici toutes seules." : "";
    a.hidden = !!(this.lien && this.affiche);
    this.cadre.classList.toggle("cache", !a.hidden);
    const page = this.cadre.contentWindow;
    if (this.lien && page && page.actualiser) page.actualiser();
  }

  // ---------- appelé par la page (ha/adaptateur.js)
  pret() {
    if (this.affiche) return;
    this.affiche = true;
    this.afficher();
  }

  sombre() { return !!(this._hass.themes && this._hass.themes.darkMode); }

  // Depuis quand le module est déconnecté (millisecondes), 0 s'il est connecté.
  horsDepuis() {
    const s = this.lien && this._hass.states[this.lien.programme];
    return s && s.state === "unavailable" ? Date.parse(s.last_changed) : 0;
  }

  // Version connue de Home Assistant, et heure de démarrage envoyée par le module à partir de la 2.12.2 (secondes).
  module() {
    const {states, entities, devices} = this._hass, {maison} = this.lien;
    return {version: (devices[entities[maison].device_id] || {}).sw_version, demarre: states[maison].attributes.app.demarre};
  }

  // Même forme que /api/etat du module. Déconnecté : l'âge des mesures reste celui du moment de la coupure.
  etat() {
    if (!this.lien) throw new Error("module introuvable");
    const {states} = this._hass;
    const attributs = id => (states[id] && states[id].attributes) || {};
    return {
      ...attributs(this.lien.maison).app, complet: true, devices: [], pending: 0, now: this.horsDepuis() || Date.now(),
      rooms: this.lien.pieces.map(p => attributs(p.id)).filter(a => a.app).map(a => ({...a.app, ms: a.vu ? Date.parse(a.vu) : null})),
    };
  }

  historique(i) {
    const p = this.lien.pieces[i];
    if (p) this.dispatchEvent(new CustomEvent("hass-more-info", {bubbles: true, composed: true, detail: {entityId: p.thermostat}}));
  }

  async commander(q) {
    const {lien} = this, piece = lien.pieces[q.get("piece_cmd") || q.get("interroger_piece")];
    const service = (domaine, nom, entity_id, donnees) => {
      if (!entity_id) throw new Error("commande désactivée dans Home Assistant");
      return this._hass.callService(domaine, nom, donnees, {entity_id});
    };
    try {
      if (q.has("programme")) await service("select", "select_option", lien.programme, {option: PROGRAMMES[q.get("programme")]});
      else if (q.get("arrivee") === "0") await service("button", "press", lien.annuler);
      else if (q.has("arrivee")) await service("datetime", "set_value", lien.arrivee, {datetime: new Date(q.get("arrivee") * 1000).toISOString()});
      else if (q.has("interroger_piece")) await service("button", "press", piece.interroger);
      else if (q.get("m") === "1") await service("climate", "set_hvac_mode", piece.thermostat, {hvac_mode: "off"});
      else {
        const preset_mode = PRESETS[q.get("m")], t = this._hass.states[piece.thermostat];
        // La consigne s'applique au mode en cours : le mode d'abord, s'il change.
        if (!q.has("c") || !t || t.state === "off" || t.attributes.preset_mode !== preset_mode) await service("climate", "set_preset_mode", piece.thermostat, {preset_mode});
        if (q.has("c")) await service("climate", "set_temperature", piece.thermostat, {temperature: +q.get("c")});
      }
      return {ok: true};
    } catch (e) {
      return {ok: false, error: "Commande refusée : " + (e.message || "Home Assistant ne répond pas")};
    }
  }
}

if (!customElements.get("chauffage-carte")) customElements.define("chauffage-carte", ChauffageCarte);
window.customCards = window.customCards || [];
window.customCards.push({type: "chauffage-carte", name: "Chauffage", description: "L'Accueil du module de chauffage, avec toutes ses pièces."});
