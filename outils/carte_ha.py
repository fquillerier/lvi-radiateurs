#!/usr/bin/env python3
"""Fabrique la carte de Home Assistant à partir de la page du module, assemblée par le socle.

  carte_ha.py build/index.html build/chauffage-carte.js
"""
import json, os, sys

ICI = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CSS = """header,#tabs,#she{display:none!important}
#main{padding-top:14px;padding-bottom:20px}
#version{padding:0 6px 4px 38px;font-size:13px}
#version b{color:var(--text);font-weight:600}
"""

def lire(chemin):
    return open(chemin, encoding="utf-8").read()

def remplacer(texte, repere, nouveau):
    if texte.count(repere) != 1:
        sys.exit("repère absent ou en double : " + repere)
    return texte.replace(repere, nouveau)

page = lire(sys.argv[1])
page = "\n".join(l for l in page.split("\n") if not l.startswith(('<link rel="', '<meta name="apple-', '<meta name="mobile-')))
page = remplacer(page, "</style>\n</head>", CSS + "</style>\n</head>")
page = remplacer(page, "// ---------- démarrage\n", lire(os.path.join(ICI, "ha/adaptateur.js")) + "// ---------- démarrage\n")
carte = remplacer(lire(os.path.join(ICI, "ha/carte.js")), '"@PAGE@"', json.dumps(page, ensure_ascii=False))
open(sys.argv[2], "w", encoding="utf-8").write(carte)
print("carte : %d octets" % len(carte.encode("utf-8")))
