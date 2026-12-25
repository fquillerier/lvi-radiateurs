// ---------- Historique : l'onglet de l'application, plus 7 jours, 30 jours et 1 an (un point par jour).
// Placé par outils/carte_ha.py à la fin du code de l'application. Données : CARTE.historique (ha/carte.js).
const DUREES = {6: "6 h", 12: "12 h", 24: "24 h", 168: "7 j", 720: "30 j", 8760: "1 an"};
const arrondi = v => v >= 100 ? Math.round(v).toLocaleString("fr-FR") : f1(v);
const legende = (couleur, texte, bloc) => '<span><i style="background:' + couleur + (bloc ? ";height:9px" : "") + '"></i>' + texte + "</span>";
let histDemande = 0, histErreur = false;

// Une durée choisie remplace aussitôt l'ancienne courbe : chargement, puis résultat ou erreur.
loadHist = async () => {
  const demande = ++histDemande, heures = S.hh;
  S.histAt = Date.now() + (heures > 24 ? 540000 : 0);  // relu chaque minute jusqu'à 24 h, toutes les 10 min au-delà
  if (S.hist && S.hist.heures !== heures) S.hist = null;
  histErreur = false;
  if (!S.hist) renderHist();
  try {
    const h = await api("/api/historique?heures=" + heures);
    if (demande === histDemande) S.hist = {...h, heures};
  } catch (e) {
    console.error("chauffage-carte", e);
    if (demande !== histDemande) return;
    histErreur = !S.hist;
    S.histAt = Date.now();
  }
  if (demande === histDemande) renderHist();
};

function histVide(html) {
  $("hchart").innerHTML = html;
  $("hleg").innerHTML = $("htiles").innerHTML = "";
  $("hlist").style.display = "none";
}
const histApplication = renderHist;
renderHist = () => {
  if (S.hist && S.hist.jours) return rendreJours();
  histApplication();
  if (!S.st || !S.st.rooms.length) return;
  if (!S.hist) {
    $("htitle").textContent = S.hroom === "all" ? "Toutes les pièces" : S.st.rooms[S.hroom].name;
    histVide(histErreur ? '<div class="empty" role="alert"><b>Historique indisponible</b><p>Home Assistant n\'a pas répondu. Les commandes du chauffage restent utilisables.</p><button class="btn" id="hre">Réessayer</button></div>'
      : '<div class="squel" role="status" aria-label="Chargement de l\'historique"></div>');
    if (histErreur) $("hre").onclick = () => loadHist();
    return;
  }
  if ($("hchart").querySelector(".empty")) histVide('<div class="empty">Aucune mesure enregistrée sur cette durée.</div>');
  else $("htiles").innerHTML = $("htiles").innerHTML.replaceAll("sur " + S.hh + " h", "sur " + DUREES[S.hh]);
};

// Moyenne de chaque jour (bande mini et maxi s'il n'y a qu'une pièce) ; dessous, l'énergie par jour ou par mois.
function courbeJours(pieces, debut, fin, reduit) {
  const seule = pieces.length === 1, W = 360, H = reduit ? 44 : 236, L = reduit ? 4 : 30, bas = reduit ? H - 6 : H - 58, an = fin - debut > 60 * 86400;
  const X = t => L + (W - L - 4) * Math.min(1, Math.max(0, (t - debut) / (fin - debut)));
  const mesures = pieces.flatMap(p => p.jours.filter(j => j[1] != null).flatMap(j => seule ? [j[2], j[3]] : [j[1]]));
  const lo = Math.floor(Math.min(...mesures) - 0.2), hi = Math.ceil(Math.max(...mesures) + 0.2), Y = v => 6 + (bas - 6) * (1 - (v - lo) / (hi - lo));
  let g = '<svg viewBox="0 0 ' + W + " " + H + '">';
  if (!reduit) for (let k = 0; k <= 3; k++) {
    const v = lo + (hi - lo) * k / 3;
    g += '<line x1="' + L + '" x2="' + W + '" y1="' + Y(v) + '" y2="' + Y(v) + '" stroke="var(--line)"/><text x="' + (L - 5) + '" y="' + (Y(v) + 4) + '" font-size="10" text-anchor="end" fill="var(--muted)">' + f1(v) + "°</text>";
  }
  pieces.forEach(p => {
    // Jours sans mesure : la courbe s'interrompt.
    const morceaux = [];
    p.jours.filter(j => j[1] != null).forEach((j, i, l) => { if (!i || j[0] - l[i - 1][0] > 2.5 * 86400) morceaux.push([]); morceaux[morceaux.length - 1].push(j); });
    const couleur = seule ? "var(--accent)" : COLORS[p.i % COLORS.length], point = k => j => X(j[0] + 43200).toFixed(1) + "," + Y(j[k]).toFixed(1);
    morceaux.forEach(m => {
      if (seule) g += '<polygon fill="' + couleur + '" opacity=".2" points="' + m.map(point(3)).concat(m.slice().reverse().map(point(2))).join(" ") + '"/>';
      g += '<polyline fill="none" stroke="' + couleur + '" stroke-width="' + (an ? 1.6 : 2.2) + '" stroke-linejoin="round" stroke-linecap="round" points="' + (m.length > 1 ? m : [m[0], m[0]]).map(point(1)).join(" ") + '"/>';
    });
  });
  if (!reduit) {
    const barres = new Map();
    pieces.forEach(p => p.jours.forEach(j => {
      const d = new Date(j[0] * 1000), cle = an ? d.getFullYear() * 12 + d.getMonth() : j[0], b = barres.get(cle) || {t: j[0], fin: 0, kwh: 0, d};
      b.t = Math.min(b.t, j[0]);
      b.fin = Math.max(b.fin, j[0] + 86400);
      b.kwh += j[4];
      barres.set(cle, b);
    }));
    const maxi = Math.max(...[...barres.values()].map(b => b.kwh)) || 1;
    barres.forEach(b => {
      const a = X(b.t) + 0.8, z = X(b.fin) - 0.8, h = 30 * b.kwh / maxi, milieu = (a + z) / 2;
      if (b.kwh) g += '<rect x="' + a + '" y="' + (H - 18 - h) + '" width="' + Math.max(1, z - a) + '" height="' + h + '" rx="1" fill="var(--warm)"/>';
      const texte = an ? (b.d.getMonth() % 2 ? "" : b.d.toLocaleDateString("fr-FR", {month: "short"})) : Math.round((fin - b.t) / 86400) % 6 === 3 ? pad(b.d.getDate()) + "/" + pad(b.d.getMonth() + 1) : "";
      if (texte && milieu > L + 8 && milieu < W - 12) g += '<text x="' + milieu + '" y="' + (H - 4) + '" font-size="10" text-anchor="middle" fill="var(--muted)">' + texte + "</text>";
    });
  }
  return g + "</svg>";
}

function rendreJours() {
  const H = S.hist, rooms = S.st.rooms, duree = DUREES[H.heures], unite = H.heures > 1440 ? "mois" : "jour";
  S.hist = {time_ok: true, now_min: 0, rooms: []};  // l'application dessine les pièces à choisir
  histApplication();
  S.hist = H;
  if (!rooms.length) return;
  const toutes = S.hroom === "all";
  $("htitle").textContent = toutes ? "Toutes les pièces" : rooms[S.hroom].name;
  const series = H.jours.filter(p => rooms[p.i]).map(p => {
    const t = p.jours.filter(j => j[1] != null), kwh = p.jours.reduce((a, j) => a + j[4], 0), r = rooms[p.i];
    return {...p, r, mesures: t.length, kwh, min: t.length ? Math.min(...t.map(j => j[2])) : null, max: t.length ? Math.max(...t.map(j => j[3])) : null, chauffe: r.watts ? kwh * 1000 / r.watts : 0};
  });
  const vues = series.filter(p => p.mesures && (toutes || p.i === S.hroom));
  if (!vues.some(p => p.mesures > 1)) return histVide('<div class="empty">Pas encore assez de jours pour cette durée.<br>Elle se remplira toute seule.</div>');
  $("hchart").innerHTML = courbeJours(vues, H.debut, H.fin);
  $("hleg").innerHTML = (toutes ? vues.map(p => legende(COLORS[p.i % COLORS.length], esc(p.r.name))).join("") : legende("var(--accent)", "moyenne du jour") + legende("var(--accent);opacity:.25", "mini et maxi", true)) +
    legende("var(--warm)", "énergie par " + unite, true);
  const kwh = vues.reduce((a, p) => a + p.kwh, 0), chauffe = vues.reduce((a, p) => a + p.chauffe, 0), prix = (S.st.maison || {}).prix || 0, kw = kwNow(vues.map(p => p.r));
  const tuile = (nom, valeur, note, style) => '<div class="tile"><small>' + nom + "</small><b" + (style ? ' style="color:var(--' + style + ')"' : "") + ">" + valeur + "</b>" + (note ? "<span>" + note + "</span>" : "") + "</div>";
  $("htiles").innerHTML = (toutes ? "" : tuile("Mini", f1(vues[0].min) + "°", "", "lo") + tuile("Maxi", f1(vues[0].max) + "°", "", "hi")) +
    tuile("Puissance", kw == null ? "—" : f1(kw) + " kW", "en ce moment", "ok") +
    tuile("Coût", !prix ? "—" : kwh * prix >= 100 ? arrondi(kwh * prix) + " €" : euros(kwh * prix), prix ? "sur " + duree + " · " + prix.toFixed(2).replace(".", ",") + " €/kWh" : "prix du kWh à saisir dans Maison") +
    (toutes ? tuile("Énergie estimée", arrondi(kwh) + " kWh", "sur " + duree) + tuile("Temps de chauffe", arrondi(chauffe) + " h", "cumulé, à pleine puissance")
      : tuile("Chauffe", arrondi(chauffe) + " h", "à pleine puissance") + tuile("Énergie estimée", arrondi(kwh) + " kWh", vues[0].r.watts ? "radiateur de " + vues[0].r.watts + " W" : "puissance à saisir"));
  $("hlist").style.display = toutes ? "" : "none";
  $("hlist").innerHTML = '<div class="lbl">Par pièce <span class="m">maxi · mini</span></div>' + series.map(p =>
    '<div class="mini" data-r="' + p.i + '"><div class="nm">' + esc(p.r.name) + "<small>" + (p.mesures ? arrondi(p.chauffe) + " h de chauffe" : "pas de relevé") + "</small></div><div>" +
    (p.mesures ? courbeJours([p], H.debut, H.fin, true) : '<div style="text-align:center;color:var(--muted);font-size:12px">—</div>') + '</div><div class="mx">' + (p.mesures ? "<b>" + f1(p.max) + "°</b>" + f1(p.min) + "°" : "—") + "</div></div>").join("");
}
