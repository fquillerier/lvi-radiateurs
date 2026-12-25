#!/usr/bin/env python3
"""Fabrique la carte de Home Assistant à partir de la page du module, assemblée par le socle.

  carte_ha.py chemin/esp32-socle build/index.html build/chauffage-carte.js
"""
import json, os, sys

ICI = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CSS = """header,#tabs [data-tab=plus],#she{display:none!important}
.tabs{grid-template-columns:repeat(2,minmax(0,1fr))}
#main{padding-top:14px}
.seg.n6{grid-template-columns:repeat(6,1fr);width:auto;padding:3px;margin-bottom:10px}
.seg.n6 button{padding:6px 0;font-size:13px}
.squel{height:170px;border-radius:12px;background:var(--seg)}
.empty p{margin:6px 0 14px;font-size:14px}
#version{padding:0 6px 4px 38px;font-size:13px}
#version b{color:var(--text);font-weight:600}
"""

def lire(chemin):
    return open(chemin, encoding="utf-8").read()

def remplacer(texte, repere, nouveau):
    if texte.count(repere) != 1:
        sys.exit("repère absent ou en double : " + repere)
    return texte.replace(repere, nouveau)

ICI_HA = os.path.join(ICI, "ha")
page = lire(sys.argv[2])
page = "\n".join(l for l in page.split("\n") if not l.startswith(('<link rel="', '<meta name="apple-', '<meta name="mobile-')))
page = remplacer(page, "</style>\n</head>", CSS + "</style>\n</head>")
page = remplacer(page, "// ---------- démarrage\n", lire(os.path.join(ICI_HA, "adaptateur.js")) + "// ---------- démarrage\n")
page = remplacer(page, "// ---------- start\n", lire(os.path.join(ICI_HA, "historique.js")) + "// ---------- start\n")
# Historique : durées ajoutées, et une courbe interrompue quand la température manque.
page = remplacer(page, '<div class="seg seg3" id="hper"><button data-h="6">6 h</button><button data-h="12">12 h</button><button data-h="24" class="sel">24 h</button></div></div>',
    '</div><div class="seg n6" id="hper"><button data-h="6">6 h</button><button data-h="12">12 h</button><button data-h="24" class="sel">24 h</button>'
    '<button data-h="168">7 j</button><button data-h="720">30 j</button><button data-h="8760">1 an</button></div>')
page = remplacer(page, 'let p="";se.h.s.forEach(q=>{if(q[1]==null){return}p+=(p?"L":"M")+', 'let p="",trou=1;se.h.s.forEach(q=>{if(q[1]==null){trou=1;return}const m=trou?"M":"L";trou=0;p+=m+')
carte = remplacer(lire(os.path.join(ICI_HA, "carte.js")), "// @HISTORIQUE@\n", lire(os.path.join(sys.argv[1], "ha/historique.js")))
carte = remplacer(carte, '"@PAGE@"', json.dumps(page, ensure_ascii=False))
open(sys.argv[3], "w", encoding="utf-8").write(carte)
print("carte : %d octets" % len(carte.encode("utf-8")))
