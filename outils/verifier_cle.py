"""Vérifie que la clé publique de src/cle_publique.h correspond à la clé privée de signature (CI)."""
import re
import sys

pem, entete = sys.argv[1], sys.argv[2]
corps = lambda t: "".join(l.strip() for l in t.splitlines() if l.strip() and "-----" not in l)
attendue = corps(open(pem).read())
lignes = re.findall(r'"([^"]*)"', open(entete).read())
trouvee = corps("\n".join(l.replace("\\n", "") for l in lignes))
if attendue != trouvee:
    sys.exit("clé publique de src/cle_publique.h différente de celle de la clé de signature")
print("clé publique conforme")
