# Versions

## 2.13.1 — seulement les vrais avertissements

- **Journal et « Dernière alerte »** : « Mémoire au plus bas » n'est écrit que sous 30 Ko. Au-dessus, la valeur se lit en tête du fichier du journal.
- **Démarrage** : plus d'avertissement « heure inconnue » pendant que l'heure arrive. Il reste écrit si elle manque encore 2 minutes après la connexion au Wi-Fi.

## 2.13.0 — fonctions communes avec le spa

- **Pièce supprimée** : la détection de fenêtre, la vitesse de chauffe apprise, l'aération en cours et les alertes suivent maintenant les pièces suivantes. Avant, elles pouvaient se retrouver sur la mauvaise pièce, et une aération en cours laisser une pièce en hors gel.
- **Mémoire** : la coupure de la liaison Home Assistant et le redémarrage quand la mémoire s'épuise comptent la mémoire vraiment utilisable. Avant, ils ne pouvaient pas se déclencher.
- **Socle 0.39.0** : « Dernière alerte », « Firmware », « Mode production » et la réserve du Wi-Fi viennent du socle, communs avec le spa. Rien ne change dans Home Assistant.
- **Historique du module** : une écriture ratée est retentée 30 min plus tard, même sans nouveau relevé. Les fichiers des versions 1.1 à 2.0.2 ne sont plus repris.

## 2.12.4 — signée avec la clé commune

- **Signature** : première version signée avec la clé commune aux radiateurs et au spa. En ligne, elle s'installe depuis la 2.12.3 seulement.

## 2.12.3 — une seule clé de signature

- **Version à installer avant les suivantes** : elle remplace la clé qui vérifie les mises à jour en ligne par celle du socle, commune aux radiateurs et au spa.
- **Retour à la 2.12.3 ou avant** : par l'envoi de son fichier `lvi-complet.bin` (page Mise à jour), plus en ligne. La liste des anciennes versions ne les propose plus. Depuis une version plus ancienne, réinstaller d'abord la 2.12.3.

## 2.12.2 — version et heure de démarrage dans Home Assistant

- **Tableau de bord Home Assistant** : sous la météo, la version du module et son heure de démarrage. Demande aussi la nouvelle carte « chauffage-carte.js ».
- **Mémoire affichée** (page Module et tête du fichier du journal) : seule la mémoire utilisable est comptée, comme dans la ligne « Mémoire au plus bas ». Les valeurs baissent d'environ 41 Ko, sans que le module en ait moins.

## 2.12.1 — signe de vie en mode production

- **Mode production, journal** : la ligne de démarrage (version, cause, mode production) est toujours gardée. Le journal n'est plus jamais vide.
- **Fichier du journal** : il commence par l'heure du téléchargement, la mémoire, le Wi-Fi et l'état de Home Assistant avec l'heure du dernier échange. En mode production, si le module ne répond pas, aucun fichier n'est créé.
- **Home Assistant** : changer de programme n'envoie plus que l'état des pièces, pas toute leur description.
- **Journal** : une pièce réglée à la main qui revient au programme y est notée (« suit de nouveau la maison »). Cette ligne d'information n'apparaît pas en mode production.

## 2.12.0 — Accueil dans Home Assistant et mode production

- **Tableau de bord Home Assistant** : le module envoie tout ce que montre son Accueil (programme, horaires, puissance, âge des mesures, limites). La carte « chauffage-carte.js », fabriquée à partir de la même page, l'affiche avec les mêmes commandes et toutes les pièces, y compris celles ajoutées plus tard. Nouveau bouton « Interroger » par pièce.
- **Mode production** (Plus › Home Assistant, ou l'interrupteur dans Home Assistant) : le module redémarre et ne garde que Home Assistant, le Wi-Fi, la mise à jour et le téléchargement du journal. Radio, programme, hors gel, énergie, fenêtre et alertes continuent, même sans internet.
- **S'arrêtent dans ce mode** : Accueil, historique, réglages du module et espion. Les relevés enregistrés sont conservés et reviennent en quittant le mode. Le journal ne garde que les erreurs et avertissements, 40 lignes au lieu de 120.
- **Retour automatique** au mode complet après un plantage, ou si Home Assistant est désactivé.
- **« Dernière alerte »** dans « Chauffage maison » : chaque erreur ou avertissement du module, avec le nom de la pièce s'il y a lieu. Une alerte survenue pendant une coupure part à la reconnexion, sauf si le module a redémarré entre-temps.
- **Journal** : température basse, radiateur sans nouvelles et radiateur qui n'entend plus le module y sont écrits. Le fichier exporté commence par la mémoire libre.
- **Reconnexion** : la description des pièces n'est plus renvoyée si rien n'a changé.
- **Mémoire en mode production** : 20 à 25 Ko libérés d'après le calcul, et réserve du Wi-Fi limitée à une trentaine de Ko.
- **À savoir** : essayé sur ordinateur, pas encore sur un vrai module. Les gains de mémoire et la tenue du Wi-Fi restent à mesurer, 6 h en mode production avant de déplacer le module.

## 2.11.1 — historique de nouveau enregistré avec Home Assistant

- **Historique** (socle 0.36.1) : avec Home Assistant actif au démarrage, le module fermait par erreur le fichier de l'historique. Les relevés n'étaient plus enregistrés, et les anciens n'étaient plus affichés. Les relevés déjà enregistrés sont conservés.
- **Journal** : chaque coupure de la liaison avec Home Assistant est écrite avec son motif, puis la mémoire après l'envoi des pièces.
- **À savoir** : les relevés faits en 2.11.0 avec Home Assistant actif ne sont qu'en mémoire, ils sont perdus à l'installation. Défaut reproduit et corrigé sur ordinateur, pas encore essayé sur un vrai module.

## 2.11.0 — mode installation, Home Assistant par pièce

- **Home Assistant, un appareil par pièce** : chaque radiateur peut être rangé dans sa pièce. « Chauffage maison » reste à part, pour toute la maison. Les informations gardées conservent leur identifiant et leur historique.
- **Ajouté par pièce** : fenêtre, signal du radiateur et « Liaison radio » (OK, radiateur muet, n'entend plus le module, aucun radiateur associé), qui remplace « radiateur muet » et « liaison perdue ».
- **Ajouté pour la maison** : température moyenne, nombre de radiateurs en chauffe, « J'arrive le » modifiable et bouton pour annuler l'arrivée.
- **Retiré** : taux de chauffe, puissance moyenne, consigne et « en chauffe » séparés, déjà dans le thermostat. Une automatisation qui les utilise est à corriger.
- **Renommé dans Home Assistant** : « Je suis absent » devient « Absent, hors gel », et « Arrêt » devient « Absent, arrêt ». Une automatisation qui utilise les anciens noms est à corriger.
- **Sans mesure récente ou sans radiateur**, les informations sont « inconnues » au lieu d'afficher « OK ».
- **Mise à jour en ligne** (socle 0.36.0) : le module redémarre en « mode installation », où seuls le Wi-Fi, la page et le journal tournent. Home Assistant, la radio, le chauffage, l'historique et la météo sont arrêtés, pour laisser un maximum de mémoire.
- **Pendant l'installation**, 1 à 2 minutes : les radiateurs gardent leur dernière consigne, et les commandes sont refusées. Un changement prévu à ce moment-là est appliqué au redémarrage.
- **En cas d'échec, de plantage ou après 10 minutes** : le module revient à la version en place, en marche normale, et affiche « Installation échouée » avec la cause.
- **À savoir** : ce mode sert à partir de la mise à jour suivante. Pour installer cette version, désactiver Home Assistant puis redémarrer le module. Testé sur ordinateur, avec un vrai Home Assistant 2026.12.3 pour les appareils, pas encore sur un vrai module.

## 2.10.1 — Home Assistant sans épuiser la mémoire

- **Home Assistant** (socle 0.35.0) : la 2.10.0 épuisait la mémoire et plantait une fois connectée au tunnel. La connexion chiffrée est maintenant plus légère, avec le certificat toujours vérifié.
- **Protection** : la liaison attend, ou se coupe 5 min, quand la mémoire manque. Après un plantage, elle reste en pause 1 h ; « Enregistrer » la reprend tout de suite. Le chauffage continue.
- **Journal** : les échecs de connexion, la mémoire et la pile de la liaison y sont écrits.
- **À savoir** : essayée sur ordinateur, pas encore sur un vrai module. En cas de souci, désactiver Home Assistant ou revenir à la 2.9.2.

## 2.10.0 — Home Assistant par internet, sans ouvrir la box

- **Home Assistant** (socle 0.34.0) : sur le port 443 avec le chiffrement, le module passe par un tunnel Cloudflare. Aucun port n'est à ouvrir dans la box du serveur. Le module vérifie le certificat : il refuse un serveur qui ne porte pas le bon nom.
- Une liaison directe à un serveur du même réseau fonctionne comme avant. Les pages ne changent pas.
- En cas d'échec par le tunnel, l'erreur affichée dit ce qui bloque : nom introuvable, certificat refusé, tunnel sans réponse ou serveur MQTT arrêté.

## 2.9.2 — installations plus sûres, calendrier commun

- **Installation en ligne** (socle 0.33.0) : un téléchargement coupé reprend là où il s'est arrêté. La signature est vérifiée une fois la connexion fermée, avec plus de mémoire libre, et la vraie erreur est affichée.
- Le calendrier de « J'arrive le… » vient maintenant du socle commun : le spa utilise exactement le même. Rien ne change à l'écran.

## 2.9.1 — Wi-Fi : sécurité par défaut

- **Wi-Fi** (socle 0.32.1) : le module ne force plus le WPA2, qui n'avait pas réduit les pertes. Il reprend le choix par défaut de la puce : WPA3 si la box le propose, WPA2 sinon. Le mode simplifié automatique ne change pas.

## 2.9.0 — Wi-Fi adapté aux box récentes

- **Wi-Fi** (socle 0.32.0) : si des réponses de la box se perdent encore après la connexion, le module passe seul en mode simplifié (802.11g), plus lent mais suffisant ici. Il garde ce mode pour ce réseau, même après un redémarrage. Si la box le refuse, il revient au mode normal.
- **Wi-Fi** : bibliothèque d'Espressif de février 2024 au lieu de janvier 2023 (Arduino 2.0.17, ESP-IDF 4.4.7). C'est une piste pour les pertes sur une box Wi-Fi 6, pas une cause prouvée.
- **Journal** : à chaque connexion, une ligne donne le mode Wi-Fi et la bibliothèque. Après 4 contrôles (7 à 10 min), une autre donne le nombre de réponses de la box.

## 2.8.0 — changer de Wi-Fi malgré les coupures, boutons plus visibles

- **Changer de réseau** (socle 0.31.0) : le mot de passe se saisit même si le module est injoignable, et il n'est plus effacé. « Connecter » réessaie seul pendant 2 min ; la recherche reprend après une coupure.
- **Changer de réseau** : « Autre réseau : saisir son nom » évite la recherche. Les erreurs disent quoi faire.
- **Boutons** : les boutons secondaires ont un contour et un texte verts, les actions à risque un contour rouge.

## 2.7.0 — Wi-Fi en WPA2, installation plus économe en mémoire

- **Wi-Fi** (socle 0.30.0) : sur une box en WPA2/WPA3 mixte, le module se connecte maintenant en WPA2. Si la box refuse, il revient seul au choix automatique. C'est une piste pour les réponses perdues entre la box et le module (48 sur 150 en 6 h dans la nuit du 24/12), pas une cause prouvée.
- **Wi-Fi** : canal de 20 MHz au lieu de 40, moins sensible aux réseaux voisins.
- **Journal** : une ligne indique à chaque connexion le canal, sa largeur et si le WPA3 est utilisé. « Liaison rétablie » n'apparaît plus qu'à 5 réponses sur 5.
- **Installation en ligne** : la page ouverte fait moins de demandes pendant le téléchargement, et la mémoire est notée à chaque étape. Le module ne redémarre avant d'installer que si la mémoire est insuffisante ou après un échec.

## 2.6.0 — accès aux fichiers groupés, liaison Wi-Fi

- **Wi-Fi** (socle 0.29.1) : la radio ne se met plus en veille. C'est une piste pour le module devenu injoignable le 23/12, pas une cause prouvée. Le Wi-Fi est aussi relancé quand la majorité des pings vers la box se perd, au plus toutes les 30 min.
- **Démarrage** : un démarrage de plus de 30 s (Wi-Fi introuvable) ne risque plus de redémarrer en boucle.
- **Heure** : plus de date fausse (2085) au premier démarrage après une mise à jour.
- **Courbes** : le fichier d'historique est lu une fois pour toutes les pièces, au lieu d'une fois par pièce. La réception radio n'attend plus pendant qu'un appareil lit la réponse.
- **Changement de programme** : les températures des pièces sont écrites en une fois, au lieu d'une écriture par pièce.
- **Historique** : relevés écrits et anciens fichiers relus par blocs. Le format du fichier ne change pas.

## 2.5.0 — boucle principale surveillée étape par étape

- **Boucle principale** (socle 0.29.0) : le module exécute maintenant une liste d'étapes (réseau, page web, MQTT, radio, chauffage…) et mesure chacune. Une étape de plus de 0,5 s est notée au journal : « Boucle : étape « page web » longue ».
- **Chien de garde** : il n'est réarmé que si toutes les étapes ont tourné. S'il redémarre le module, le journal dit quelle étape était en cours. Le démarrage est surveillé aussi (3 min).
- **Envoi manuel d'un fichier** : un envoi de plus de 30 s ne redémarre plus le module en plein transfert. Il est abandonné s'il n'avance plus, ou au bout de 3 min.
- **Page lente** : une réponse qu'un appareil lit trop lentement est abandonnée après 15 s.
- Le bilan de 6 h indique l'étape la plus longue.

## 2.4.2 — fin des redémarrages pour un ping perdu

- **Contrôle réseau** (socle 0.28.1) : le module envoie 5 pings à la box au lieu d'un, et une seule réponse suffit. Après un échec, il réessaie toutes les 2 min et relance le Wi-Fi au 3e ; il ne redémarre qu'après environ 30 min sans aucune réponse. Dans la nuit du 23/12, deux pings perdus de suite avaient suffi à le redémarrer, deux fois.
- Le journal indique toutes les 6 h combien de pings ont abouti, pour juger la liaison avec la box.
- **Journal** (socle 0.28.2) : « Envoi abandonné » n'affiche plus une fausse adresse quand l'appareil a déjà coupé.

## 2.4.1 — hors gel réglé pour toute la maison

- La température hors gel se règle seulement dans Plus › Maison. Sur la page d'un radiateur en hors gel, elle est affichée grisée et ne se modifie plus ; Home Assistant ne peut plus la changer pièce par pièce.
- Une pièce dont le hors gel avait été réglé à part reprend celui de la maison. Un changement dans Plus › Maison est envoyé tout de suite aux radiateurs en hors gel.

## 2.4.0 — absent : arrêt ou hors gel

- « Je suis absent » arrête maintenant tous les radiateurs, sans protection contre le gel. Le lien « Activer Hors gel », sous les boutons, garde la maison hors gel l'hiver ; le bouton reste allumé et l'accueil indique lequel est actif.
- Une maison déjà en « Je suis absent » avant la mise à jour reste en hors gel.
- « J'arrive le… » relance le chauffage dans les deux cas.
- Home Assistant : l'option « Arrêt » s'ajoute à la liste Maison ; « Je suis absent » y reste le hors gel, pour ne pas changer l'effet des automatisations.

## 2.3.1 — calendrier pour l'arrivée

- « J'arrive le… » : le jour se choisit dans un calendrier du mois, en français, et l'heure reste en 24 h.

## 2.3.0 — « Je suis là » aligne tous les radiateurs, page plus claire

- « Je suis là » et « Je suis absent » remettent à tous les radiateurs les températures de la maison (Plus › Maison), même si le bouton est déjà choisi. Les températures réglées pièce par pièce sont remplacées. Les exceptions par radiateur (« Toujours éco », « Toujours hors gel », « Hors programme ») sont supprimées : ces pièces suivent aussi la maison, dès la mise à jour.
- Un radiateur réglé à la main garde son réglage, même au changement d'horaire et après un redémarrage, jusqu'au prochain appui sur l'un des deux boutons (ou jusqu'à la relance d'une arrivée prévue). L'accueil indique lesquels sont réglés à part.
- « Arrêter le programme » est maintenant un lien sous les boutons.
- « J'arrive le… » : Annuler ferme la saisie ; « Supprimer l'arrivée » est un bouton à part.
- Dates et heures choisies dans des listes, toujours en 24 h et en français, quelle que soit la langue du navigateur.
- L'écran n'est plus reconstruit à chaque rafraîchissement : un appui n'est plus perdu.
- Module injoignable : valeurs grisées avec leur heure, commandes en pause (socle 0.27.0).
- Clavier et lecteurs d'écran : onglets, menus, tuiles et fenêtres utilisables sans souris ; contrastes renforcés.

## 2.2.20 — retour sur l'appli plus fiable

- Au retour sur la page (par exemple depuis l'icône de l'écran d'accueil de l'iPhone), le module est réinterrogé tout de suite.
- Socle 0.26.1 : après 30 s hors ligne, un bandeau indique quoi faire (⟳, ou fermer puis rouvrir l'appli de l'icône).

## 2.2.19 — revue du code

- Le module ne calcule plus, à chaque rafraîchissement de la page, l'énergie des 30 derniers jours de chaque pièce : la page ne l'affiche plus depuis la 2.2.2.
- Champs inutilisés retirés de l'état envoyé à la page (identifiant F1, état MQTT en double, nombre de relevés, vitesse de chauffe).
- Code mort retiré : fenêtre de saisie et fonction de rôle de la page, accesseurs jamais appelés.
- Socle 0.26.0 : commentaires nettoyés ; si l'annonce lvi.local échoue, une ligne au journal et un nouvel essai chaque minute.
- Plus d'avertissement « ESP_LOGI redefined » à la compilation ; la description d'une trame reçue n'est plus fabriquée pour un message du port série qui n'est pas affiché.

## 2.2.18 — file d'attente des connexions corrigée

- Socle 0.25.9 : les connexions ouvertes d'avance par le navigateur attendent dans une file de 8. Une connexion qui a envoyé sa demande n'est plus jamais jetée : seule la plus ancienne connexion muette peut céder sa place, et si la file est pleine de demandes, la nouvelle attend son tour. L'iPhone, qui ouvre jusqu'à 6 connexions d'un coup, est servi sans l'attente de 5 s de la 2.2.17.

## 2.2.17 — repli : connexions servies comme en 2.2.12

- Socle 0.25.8 : retour au fonctionnement standard du serveur web (une connexion à la fois), sans la file d'attente des 2.2.14 à 2.2.16. Celle-ci jetait les connexions qui portaient la demande quand l'iPhone en ouvrait plusieurs d'un coup : la page et même /api/vie ne répondaient plus sur l'iPhone. Les autres corrections restent (cache Safari, redémarrage en 5 min si la page ne répond plus, journal sauvegardé à 1 min).

## 2.2.16 — correction du blocage de la page web, « rappel de consigne »

- Socle 0.25.7 : la file d'attente des connexions (2.2.14) jetait des connexions saines dès qu'un navigateur en abandonnait une (erreur réseau relue par la bibliothèque ESP32) : plus rien n'était servi, même /api/vie, jusqu'au redémarrage. Corrigé.
- Espion et journal : la trame 8d (envoyée régulièrement par le module ou un thermostat avec la température de la pièce, la consigne et le mode) s'appelle maintenant « rappel de consigne » au lieu de « rapport du thermostat ».

## 2.2.14 — page de nouveau accessible sur iPhone

- Socle 0.25.6 : les connexions ouvertes d'avance par le navigateur attendent dans une petite file (4 au plus, fermées après 10 s sans requête) et le module sert la première qui parle. La 2.2.13 les coupait après 250 ms, ce qui empêchait l'iPhone (Safari, Chrome) d'afficher la page.
- Réponse « page inchangée » (304) corrigée, étiquette de cache calculée sur le contenu de la page : Safari ne peut plus garder une page vide.
- Redémarrage automatique en 5 min environ si la page ne répond plus (au lieu de 30).
- Journal copié en flash 1 min après le démarrage : une coupure de courant juste après une mise à jour ne l'efface plus.

## 2.2.13 — page web réactive sur Safari et iPhone

- Socle 0.25.4 : une connexion ouverte d'avance par le navigateur sans rien demander (Safari, iPhone) ne bloque plus le serveur web jusqu'à 5 s. Elle est lâchée dès qu'une autre connexion attend, et au plus tard après 1,5 s.

## 2.2.12 — Espion : couleur par émetteur

- Espion radio : une bande de couleur à gauche de chaque trame indique qui parle (orange : radiateur, bleu : thermostat ou télécommande, gris : ce module), avec une petite légende. Les étiquettes de message gardent leurs couleurs.

## 2.2.11 — port série lisible
- **Port série épuré** : les avertissements de la bibliothèque web (« content length is zero », un par réponse sans contenu) et les traces radio en double avec l'Espion n'y sont plus affichés. Le journal du module et les erreurs restent.

## 2.2.10 — plus de blocage quand le téléphone ne lit plus
- **Envois bornés** (socle 0.25.3) : quand un téléphone se met en veille ou passe par un répéteur en pleine réponse, le module ferme la connexion au lieu d'attendre jusqu'à 10 s par envoi, ce qui pouvait bloquer la boucle jusqu'au chien de garde et redémarrer le module. Les réponses des radiateurs (état, trames, historique) passent déjà par l'envoi du socle, rien d'autre ne change.

## 2.2.9 — page plus rapide à ouvrir
- **Page gardée par le navigateur** (socle 0.25.2) : à l'ouverture, le module ne renvoie plus la page entière si elle n'a pas changé (réponse 304), elle s'affiche plus vite et le module reste libre pour la radio.
- **Mise à jour sans redémarrage plus prudente** : elle ne se fait que si le module a au moins 120 Ko libres et un bloc de 80 Ko (au lieu de 100 et 64 Ko) ; sinon il redémarre d'abord, comme avant.

## 2.2.8 — cartes Puissance et Coût dans l'historique
- **Accueil** : la ligne « X kW en ce moment · Y kWh aujourd'hui (Z €) », trop longue, est retirée.
- **Historique** : deux cartes au-dessus d'« Énergie estimée » et de « Temps de chauffe » : **Puissance** (en vert, en ce moment) et **Coût** (sur la période affichée, au prix du kWh réglé dans Plus › Maison). Dans la vue d'une pièce, elles se placent entre Mini/Maxi et Chauffe/Énergie, pour ce seul radiateur. Même présentation que le spa.

## 2.2.7 — mise à jour sans redémarrage préalable
- **Mise à jour plus rapide** (socle 0.25.1) : quand la mémoire suffit (100 Ko libres, bloc de 64 Ko), la nouvelle version s'installe tout de suite, sans redémarrer d'abord. Si une installation directe échoue, la suivante redémarre avant d'installer, comme avant.
- Socle 0.25.0 : nom réseau facultatif distinct du nom de l'appareil (inutilisé ici, http://lvi.local ne change pas).

## 2.2.6 — page web qui ne répondait plus après une coupure du Wi-Fi
- **Serveur web surveillé** (socle 0.24.1) : après une coupure du Wi-Fi et l'ouverture du point d'accès de réglage, le serveur web pouvait ne pas reprendre le port 80, et la page restait muette jusqu'au débranchement. Le module vérifie maintenant toutes les 10 s que le port 80 écoute, relance le serveur sinon, et redémarre si ça ne suffit pas au bout de 2 min.
- À chaque retour du Wi-Fi, l'adresse lvi.local et le serveur web sont relancés proprement.
- Le contrôle des 15 min passe par l'adresse IP du module, et un contrôle resté sans réponse compte comme un échec (il pouvait rester bloqué sans rien dire).
- Le point d'accès « LVI-Setup » ne s'ouvre qu'après 5 min sans Wi-Fi (au lieu d'1) quand un réseau est enregistré : un redémarrage de la box ne le déclenche plus.

## 2.2.5 — étapes de la mise à jour
- **Mise à jour suivie jusqu'au bout** (socle 0.24.0) : la page affiche les étapes (préparation, téléchargement, écriture, redémarrage) jusqu'à « réussie », comme sur le spa.
- Socle 0.24.0 : la sauvegarde des paramètres sait lire l'espace de réglages propre à l'appareil (sans changement pour les radiateurs, qui utilisent l'espace « app »).

## 2.2.4 — plus de boîtes du navigateur, page à jour après une mise à jour
- **Page rechargée seule après une mise à jour** (socle 0.23.2) : une page restée ouverte (onglet en mémoire, écran d'accueil de l'iPhone) se recharge dès que le module annonce une nouvelle version, au lieu de garder l'ancien code (étiquettes de la 2.2.2 encore visibles après la 2.2.3).
- **Confirmations dans la page** au lieu des boîtes « OK / Annuler » du navigateur : annuler l'arrivée prévue, arrêter le programme, supprimer un radiateur, donner les températures à tous les radiateurs. Celles du socle (mise à jour, sauvegarde…) passent aussi dans la page.
- Socle 0.23.2 (avec 0.23.0 et 0.23.1 : historique du socle fiabilisé, courbe commune, table des routes portée à 96 ; sans effet sur l'historique des radiateurs, qui a le sien).

## 2.2.3 — couleurs de l'Espion
- **Correctif : étiquettes rouges sur toute la largeur** (« cmd 8d », « autre format ») : leur classe portait le même nom qu'une fenêtre du socle (largeur 100 %). Les étiquettes ont maintenant leurs propres noms de couleurs.
- **Couleurs cohérentes par type de message** : demande de rapport violet, rapport d'état vert, rapport du thermostat (8d, envoyé par le module) turquoise, consigne bleu, appairage ambre, accusé gris ; une commande inconnue en gris discret ; le rouge reste réservé aux trames d'un autre format.

## 2.2.2 — page radiateur allégée, puissance d'émission réglable
- **Puissance d'émission réglable** (Plus › État du module, carte Espion radio) : de +10 dBm (maximum du CC1101, par défaut) à −30 dBm, enregistrée et appliquée au démarrage ; le journal l'indique à côté de la correction de fréquence. Utile seulement pour un radiateur tout proche, si un signal trop fort gêne.
- **Page d'un radiateur** : plus de courbe « Dernières 24 h » ni de carte Énergie (kWh du jour, du mois et barres sur 30 jours). L'historique complet reste accessible par « Voir l'historique », et le total d'énergie du jour reste sur l'accueil.
- **Espion** : plus d'indicateur de signal (barres) sur les trames émises par le module, qui affichaient toujours 4 barres sans rien mesurer ; la ligne garde la mention « émis ».
- **Appairage** : le message « Appairage en cours » et le journal affichent l'identifiant réellement émis (D04F…), et non plus l'identifiant interne F14F… qui n'apparaît dans aucune trame.

## 2.2.1 — Espion comme le journal
- **Espion sur le modèle du journal** : quelques trames dans Plus › État du module, « Tout voir » ouvre la liste complète (plus récentes en haut) avec seulement Copier et Exporter. Les informations radio (identifiant, correction de fréquence, filtre CRC, interrupteur de l'Espion) et les compteurs de trames remontent dans la carte Espion d'État du module.
- **Répétitions regroupées** : les 2 ou 3 émissions d'un même envoi (même émetteur, destinataire et commande, moins de 2 s d'écart) tiennent sur une ligne « ×3 » avec le dernier contenu reçu ; un appui montre chaque trame (heure, signal, octets). ×1 ou ×2 signale un lien radio faible. L'export garde toutes les trames.
- **Correctif : page de l'Espion vide à l'ouverture**, remplie seulement à l'arrivée d'une nouvelle trame (la liste n'était pas dessinée à l'ouverture de la page).
- **Correctif : page figée** (socle 0.22.1) : chaque requête au module est abandonnée après 10 s. Une réponse perdue bloquait jusqu'ici toutes les lectures suivantes jusqu'au délai du navigateur (une minute ou plus).

## 2.2.0 — visionneuse du journal et de l'Espion, plus de mode « Optimisé pour Home Assistant »
- **Visionneuse commune** (socle 0.22.0) : le module garde ses petits tampons tournants (journal 120 lignes, Espion 50 trames) ; la page ne demande que les nouvelles lignes et les garde sans limite tant qu'elle reste ouverte. Les lignes déjà écrasées par le module (téléphone en veille) et les redémarrages sont signalés. Journal : 10 lignes dans État du module, tout dans Plus › Journal (pause, effacer, filtre alertes ou erreurs, copier, exporter). Moins de trafic : avant, les 120 lignes étaient relues toutes les 10 s.
- **Mode retiré** (socle 0.22.0) : il ne coupait plus que l'historique et l'Espion (environ 4 Ko et une écriture de 9 Ko toutes les 30 min). L'historique est toujours enregistré ; l'Espion garde son propre interrupteur (Plus › Espion). Si le mode était actif, l'Espion reste coupé jusqu'à ce qu'on le rallume.

## 2.1.0 — météo dans le navigateur, historique des radiateurs sur 24 h
- **Météo lue par le téléphone**, comme le spa (socle 0.21.0) : le module ne garde que la ville choisie et ne fait plus aucune requête météo (plus de tâche de relevé ni de connexion à Open-Meteo). La page affiche la température extérieure sur l'accueil, gardée 30 min sur le téléphone.
- **Home Assistant : le capteur « Température extérieure » du module est retiré** (le module efface sa configuration). Pour l'avoir dans Home Assistant, utiliser son intégration météo.
- **Historique : radiateurs seulement, 24 h** : 750 relevés (9 Ko), soit 24 h avec 5 radiateurs au rythme de 10 min ; plus de série extérieure. La page propose 6 h, 12 h et 24 h. Les relevés des radiateurs de l'historique précédent sont repris.

## 2.0.2 — page sur l'écran d'accueil de l'iPhone
- **La page s'ouvre depuis l'écran d'accueil** (socle 0.20.1) : manifeste, icône et balises Apple, comme le spa. Avant, iOS demandait plusieurs icônes au lancement et le module lui renvoyait chaque fois la page entière (50 Ko) : « Safari ne peut pas ouvrir la page ». Un fichier inconnu reçoit désormais un 404 immédiat. Après la mise à jour, supprimer l'icône de l'écran d'accueil et l'ajouter de nouveau.

## 2.0.1 — historique de nouveau enregistré, démarrage sans chien de garde
- **Historique ramené à 500 relevés (6 Ko)**, soit environ 14 h avec 5 radiateurs et l'extérieur : assez pour comprendre un problème récent, l'historique long revient à Home Assistant. La page propose 3 h, 6 h et 12 h. À 6000 relevés (72 Ko, depuis la 1.9.2), le fichier ne pouvait plus être réécrit dans la partition de 128 Ko (LittleFS recopie le fichier à chaque écriture et il faut autant de place libre) : « Historique non enregistré » toutes les 30 min depuis le 17/12 à 20:50. Les 500 relevés les plus récents de l'ancien fichier sont repris s'ils sont lisibles.
- **Historique : plus de fuite de mémoire quand l'écriture échoue.** Les relevés en attente n'étaient pas effacés et s'accumulaient (jusqu'à 6000, environ 72 Ko, depuis le 17/12 à 20:50), et la position d'écriture avançait quand même (doublons dans le fichier). Désormais rien n'avance si l'écriture échoue, et au plus 64 relevés (moins de 1 Ko) attendent en mémoire.
- **Chien de garde après le démarrage** (socle 0.20.0) : la création du fichier d'historique dépassait 30 s pendant le démarrage, le chien de garde redémarrait le module au milieu (démarrage n°61, 17/12 à 20:20) et les relevés étaient perdus.
- **Home Assistant : découverte par étapes**, une pièce toutes les 250 ms, au lieu de 136 messages d'un coup à chaque connexion (file pleine, messages perdus sans le dire, 30 à 40 Ko de mémoire).
- **Mise à jour seulement à la demande**, comme le spa (socle 0.20.0) : le module ne vérifie plus les versions au démarrage ni chaque jour et n'installe plus rien tout seul. La liste des versions est lue par le téléphone ; « Installer » redémarre le module puis installe (1 à 2 min). Depuis Home Assistant, « Installer » fait de même avec la dernière version publiée. Tous les plantages du 17/12 ont eu lieu pendant une connexion chiffrée lancée par le module.
- **Météo toutes les 2 h** (socle 0.20.0, au lieu de 30 min) : elle ne sert qu'à l'affichage, à l'historique et à Home Assistant, pas à la régulation.
- **Journal sans doublons** (socle 0.20.0) : une seule ligne pour le Wi-Fi et le serveur web au démarrage (au lieu de trois), la raison d'un redémarrage demandé dans la ligne « Démarrage n° » (au lieu de « Redémarrage : … » puis « cause : redémarrage demandé »), une seule ligne après un démarrage imprévu (au lieu de deux, dont une coupée), plus de ligne « téléchargement de la version » après « mise à jour vers ».
- **Code mort retiré** : table des 5 réglages radio (seul le premier servait), noms d'appareils qu'on ne pouvait plus modifier depuis la 1.6.0 (le nom de la pièce reste affiché), reprise de l'historique des versions 1.0.x, historique en mémoire qui ne servait plus qu'aux tests, variante « légère » et routes de mise à jour automatique du socle.
- Socle 0.20.0 : la connexion MQTT chiffrée garde le jeton des connexions chiffrées toute sa session et le rend quand une mise à jour le demande ; météo sans jeton ni client chiffré ; port 80 libéré pour le point d'accès de réglage ; journal lu sous verrou ; marges des piles des tâches au journal (10 min après le démarrage, puis toutes les 6 h, et dès qu'une passe sous 768 octets).

## 2.0.0 — mémoire stable en marche
- **Réponses à l'application dans un tampon fixe** (6 Ko, réservé une fois) au lieu de textes construits en mémoire à chaque requête ; l'état d'une pièce y est écrit directement (plus de ~40 petites réservations par pièce toutes les 2,5 s). Le verrou des données est relâché avant l'envoi : un téléphone lent ne bloque plus la boucle du module.
- **File d'ordres radio de taille fixe** (16 ordres) : plus de mémoire prise et rendue à chaque ordre.
- Restent volontairement dynamiques : les copies passagères le temps d'un envoi ou d'une réception radio (libérées aussitôt) et les minuteries de l'appairage (rares).

## 1.9.3
- **Mise à jour en ligne toujours sur mémoire neuve** : le module redémarre, puis installe la version 20 s après (1 à 2 min en tout). Le 17/12, chaque téléchargement lancé juste après un démarrage a réussi ; tous les autres ont échoué (mémoire morcelée, Wi-Fi perdu en plein téléchargement, plantage, « pas de place »).
- Correctif : après une première installation par redémarrage, les suivantes ne redémarraient plus (d'où « mémoire trop morcelée » sans redémarrage, le 17/12 à 20:10).
- **Journal** : réservation de mémoire refusée (taille, activité) et nouveau plus bas de mémoire sous 30 Ko, pour trouver ce qui fait tomber le minimum (5 Ko le 17/12).

## 1.9.2
- **Mémoire libre** (environ +20 Ko) : une seule tâche de fond pour la météo et le contrôle du serveur web (6 Ko au lieu de 8 + 3), tâche Home Assistant créée seulement quand il est configuré (8 Ko et son tampon de 2 Ko), journal de 120 lignes au lieu de 200.
- **Historique doublé** : 6000 relevés en flash (72 Ko), soit 7 jours avec 5 radiateurs et l'extérieur au rythme de 10 min ; les relevés existants sont repris au premier démarrage.
- **Espion actif par défaut** (50 messages, ~4 Ko) ; le choix fait dans l'application reste.

## 1.9.1
- **Mise à jour** : un téléchargement qui échouait laissait la connexion « occupée » jusqu'au redémarrage (« une autre connexion chiffrée est en cours » à chaque essai, vu le 17/12 au matin) : le verrou est maintenant toujours rendu.
- Pendant le téléchargement d'une version, le module ne répond qu'aux requêtes légères (avancement, module, connexion) ; les autres reçoivent « mise à jour en cours ». Une lecture de l'état en même temps que la connexion chiffrée avait fait tomber la mémoire à 2 Ko (plantage du 17/12 à 12:36).

## 1.9.0
- **Mémoire** : l'indicateur (Plus › État du module) suit le minimum atteint depuis le démarrage (bonne au-dessus de 30 Ko, juste de 15 à 30, basse en dessous), et non plus le plus grand bloc libre, qui ne compte plus que pour une mise à jour.
- **Optimisé pour Home Assistant** remplace le mode économe (même réglage conservé) : proposé seulement si Home Assistant est configuré, avec un conseil quand il est connecté et que le mode est éteint ; coupe l'historique, l'espion et la météo régulière du module.
- **Journal et espion dans État du module** : les 5 dernières lignes de chacun, « Tout voir » pour le reste. Le journal complet garde Copier, Exporter et les notes ; l'espion complet ses filtres, la pause et l'export.
- **Espion limité à 50 messages dans le module** (~4 Ko, tournant, au lieu de 150 / 12 Ko) ; la page garde tout ce qu'elle reçoit tant qu'elle est ouverte, sans charger le module.
- **Menu Dépannage et son code supprimés** (déjà protégé par le mot de passe depuis 1.4.0).

## 1.8.0 — stabilisation
Sur le modèle du spa, qui n'a jamais planté : presque plus de connexion chiffrée en marche, et plus de grosses réservations de mémoire prises puis rendues en continu.
- **Météo en HTTP simple** (Open-Meteo accepte les deux ; la météo n'a rien de confidentiel) : quelques Ko au lieu d'une connexion chiffrée de ~45 Ko toutes les 30 min.
- **Mises à jour** : vérifiées au démarrage puis une fois par jour (au lieu de toutes les 6 h) ; la page Mise à jour lit toujours la liste des versions depuis le téléphone. Si la mémoire est trop morcelée pour télécharger, le module redémarre puis installe la version demandée tout seul, 20 s après le démarrage.
- **Fin de la réserve de 48 Ko** (1.5.0), qui réduisait la marge au lieu d'aider.
- Tâches météo et contrôle du serveur web créées une seule fois au démarrage, puis réveillées (plus de piles de 3 à 12 Ko prises et rendues en continu).

## 1.7.1
- **Journal** : envoyé par morceaux. Construit d'un seul bloc (~35 Ko), il ne s'affichait pas quand la mémoire était morcelée, et pouvait faire planter le module (redémarrage du 17/12 vers 7 h 30).
- **Réserve mémoire perdue** : signalée dans le journal ; si plus aucun bloc ne suffit pour la météo et les mises à jour pendant 30 min, redémarrage d'entretien à toute heure (la météo s'est arrêtée le 17/12 de 5 h à 7 h 30 faute de mémoire).

## 1.7.0
- **Menu Plus réorganisé** en trois groupes : *Ma maison* (Maison, Radiateurs, Surveillance), *Application* (Affichage de l'accueil, Apparence et météo), *Module* (État, Mise à jour, Wi-Fi, Home Assistant, Sécurité, Dépannage).
- **Maison** (nouveau) : heures de « Je suis là » semaine et week-end, températures par défaut, avance de « J'arrive le… » et prix du kWh (avant dans Application).
- **Surveillance** : regroupe Alertes, Liaison avec les radiateurs et le rythme des relevés de température.
- **État allégé** : la liste des appareils entendus et leurs noms ne sont envoyés que toutes les 30 s (et sur les pages qui en ont besoin) au lieu de toutes les 2,5 s.
- Code du module découpé (programme, Home Assistant, état pour l'application) : rien ne change à l'usage.

## 1.6.0
- **Nettoyage** : suppression des restes de la mise au point radio (rejeu, consigne « en tant que télécommande », changement de réglage radio, interrupteur d'émission, récapitulatif, onglet masqué « Appareils entendus » et nommage des appareils, styles du boost).
- **Une seule interrogation** : le lien de l'encart « Sans nouvelles » et « Interroger le radiateur » font la même demande mesurée (délai, signal), dont la réponse s'affiche dans la page de la pièce.
- **Configurer le radiateur** depuis la page d'une pièce : Retour et Enregistrer reviennent à la pièce (depuis la liste des radiateurs : à la liste).
- **Page cachée** (autre onglet, téléphone verrouillé) : plus d'interrogation du module toutes les 2,5 s ; reprise dès le retour sur la page.
- « Espion » partout (au lieu de « fenêtre d'écoute »).

## 1.5.1
- Plus › Application : boutons « Enregistrer » en vert, comme partout ailleurs (ils étaient restés en bouton secondaire).
- **Changer de réseau Wi-Fi** : la recherche n'est plus déclarée ratée au bout de 6 s alors qu'elle continue (les réseaux n'apparaissaient pas, ou la liste s'effaçait) ; attente jusqu'à 15 s, liste précédente gardée pendant la recherche et en cas d'échec, « Recherche échouée, réessayez » le cas échéant. Réseaux cachés ignorés (recherche plus courte).

## 1.5.0
- **Interroger le radiateur** : dans la page de la pièce, sous « Voir l'historique » et « Configurer le radiateur » ; la réponse (délai, signal, état) s'affiche sur place.
- **Appairage dans l'ajout d'un radiateur** : étape 1 « Appairer le récepteur », puis étape 2 la fiche, avec l'identifiant rempli tout seul. « J'ai déjà l'identifiant » passe directement à la fiche ; « Remplacer le récepteur » dans la configuration d'un radiateur.
- **Onglet Tests supprimé** : identifiant radio du module et correction de fréquence en tête de l'Espion.
- **Mémoire** : réserve de 48 Ko d'un seul tenant pour les connexions chiffrées (météo, recherche et téléchargement de version), rendue juste avant chacune et reprise juste après ; réponse lue dans un tampon fixe ; textes réécrits en marche à emplacement fixe. Plus › Module indique si la réserve est prête. La mémoire libre affichée baisse d'autant (environ 48 Ko), c'est normal.

## 1.4.4
- **Mode économe** (Plus › Module), pour un module piloté par Home Assistant : plus de nouveaux relevés d'historique ni d'écoute radio, météo relevée seulement à l'ouverture de l'accueil (au plus une fois par quart d'heure). Le pilotage, le programme et l'application restent complets.
- **Fin de la version légère** : une seule version à installer ; le mode économe la remplace.
- Suppression de « Autoriser l'émission » (Tests) : reste de la mise au point, il coupait tout pilotage des radiateurs sans le signaler. Émission toujours autorisée ; un réglage « coupé » est rétabli à la mise à jour.

## 1.4.3
- **Mémoire** : une seule connexion chiffrée à la fois (météo, recherche et téléchargement de version). Deux en même temps faisaient tomber la mémoire libre à 7 Ko : plantage le 16/12 à 06:37 et, très probablement, le module muet de la nuit précédente.
- Pas d'essai de connexion chiffrée quand la mémoire est trop morcelée (l'essai échouait et la morcelait davantage) ; une seule ligne au journal tant que l'erreur ne change pas.
- **Entretien de nuit** : vers 4 h, redémarrage seulement si la mémoire est trop morcelée pour la météo et les mises à jour.
- **Après un plantage**, le journal indique ce que faisait le module juste avant et sa mémoire.
- « Copier » le journal fonctionne (le presse-papiers de l'iPhone n'est pas accessible en HTTP : copie par sélection).

## 1.4.2
- **Surveillance renforcée** : toutes les 15 min, le module vérifie aussi que son serveur web répond (requête vers lui-même) ; un contrôle impossible faute de mémoire compte comme un échec ; mémoire presque épuisée 3 min ou Wi-Fi absent 30 min : redémarrage. Chaque fois, la raison est notée dans le journal.
- **Signe de vie** toutes les 10 min en mémoire flash. Après un démarrage imprévu (débranchement, plantage), le journal indique l'heure du dernier signe de vie, la durée de fonctionnement, la mémoire et le Wi-Fi. Bilan toutes les 6 h.
- Retour de la veille Wi-Fi par défaut (sa désactivation en 1.4.1 n'accélérait pas lvi.local).

## 1.4.1
- Saisie du mot de passe : le champ ne se vide plus tout seul (la lecture des trames en fond rouvrait la connexion toutes les 2,5 s). Fenêtre de connexion en haut de l'écran, au-dessus du clavier de l'iPhone.
- Wi-Fi sans veille : lvi.local se trouve beaucoup plus vite (icône d'écran d'accueil sur iPhone) et l'application répond plus vite.

## 1.4.0
- **Accueil sans mot de passe, en lecture seule** : températures, modes, chauffe, signal et météo visibles par tous sur le réseau de la maison. Boutons et réglages grisés ; un appui (ou un autre onglet) ouvre la connexion, puis l'action reprend.
- **Connexion par appareil** : le mot de passe est tapé une fois ; le téléphone reste connecté tant qu'il sert au moins une fois tous les 10 jours (10 appareils au plus). Plus de fenêtre de connexion du navigateur ; le mot de passe ne circule plus à chaque requête.
- 5 mauvais mots de passe bloquent la connexion 1 minute. Changer le mot de passe déconnecte les autres appareils. Plus › Sécurité : « Me déconnecter » et « Déconnecter tous ».

## 1.3.0
- **J'arrive le…** (accueil, en absence ou sans programme) : chaque pièce relance le chauffage à son heure, d'après sa température et sa vitesse de chauffe, au plus tôt l'avance maximale avant l'arrivée (48 h par défaut, Plus › Application). La vitesse est apprise à chaque relance (0,5 °C/h au départ). À l'heure d'arrivée, la maison passe en « Je suis là ».
- **Week-end** : samedi et dimanche ont leurs heures de confort et d'éco (Plus › Application).
- **Exception par radiateur** (fiche) : suit la maison, toujours éco, toujours hors gel, ou hors programme.
- **Énergie** : kWh du jour et du mois par pièce, barres des 30 derniers jours, coût selon le prix du kWh (Plus › Application) ; total du jour sur l'accueil.
- **Fenêtre ouverte vue par le module** (fiche) : baisse d'1 °C en 10 min en confort ou en éco, hors gel 30 min puis retour au mode d'avant.

## 1.2.0
- **Socle 0.9** :
  - **versions signées** : la mise à jour en ligne n'installe qu'un firmware signé par la CI de ce dépôt (l'empreinte seule ne protégeait pas d'un fichier substitué) ;
  - **actions protégées** : le module refuse une action qui ne vient pas de l'application (une page piégée ouverte sur un téléphone du même Wi-Fi ne peut plus piloter, flasher ou redémarrer le module) ;
  - **surveillance du réseau** reprise du spa : redémarrage si la box ne répond plus pendant 30 min ;
  - **sauvegarde des paramètres** (Plus › État du module) : un fichier à télécharger et à restaurer, sans historique, journal, énergie ni mots de passe ;
  - réponses de l'application envoyées par morceaux (moins de mémoire prise à chaque rafraîchissement).
- **Réglages versionnés** : si un réglage change de format avec une mise à jour, il revient au défaut et le journal le dit (au lieu de revenir au défaut sans prévenir).
- **Version légère** : ni historique ni fenêtre d'écoute (Home Assistant garde l'historique) : toute la mémoire va à la connexion chiffrée.
- Interface : « Éco » partout, « Radiateurs : 3 radiateurs », bandeau du mot de passe avec « Plus tard », réglages avancés du radiateur repliables, boutons de l'espion plus grands.
- Code hérité retiré (boost, rejeu, envoi comme la télécommande, test de la sonde) ; programme de la maison et calcul de l'énergie testés sur PC.

## 1.1.3
- Accueil : « Je suis là » et « Je suis absent » en deux grands boutons avec icône, le choix en cours en couleur ; la ligne dessous dit ce qui se passe et la prochaine étape.

## 1.1.2
- Page de la pièce : le signal de réception du radiateur (barres, dBm et qualité : excellent, bon, moyen, faible).

## 1.1.1
- **Mémoire pour la mise à jour en ligne** : l'historique (3 000 relevés, 36 Ko) n'est plus gardé en mémoire vive mais directement dans un fichier de la flash ; seuls les relevés pas encore écrits restent en mémoire (écrits toutes les 30 min et avant un redémarrage). L'historique de la version précédente est repris.

## 1.1.0
- **Toute la maison : « Je suis là » et « Je suis absent »**, comme sur le spa. Je suis là : confort de 8 h à 22 h, éco le reste du temps (heures réglables dans Plus › Application). Je suis absent : hors gel partout. Toucher le bouton déjà choisi arrête le programme. Dans Home Assistant : liste « Maison » (Manuel, Je suis là, Je suis absent).
- **Températures par défaut** (Plus › Application) : confort 19 °C, éco 17 °C, hors gel 5 °C pour chaque nouveau radiateur, avec « Appliquer à tous les radiateurs ».
- **Relevés des températures** : le réglage (toutes les 10 min par défaut, le même pour toutes les pièces) passe dans Plus › Application.
- **Dépannage** : trois onglets, Journal, Espion (l'écoute radio) et Tests. Le Journal quitte le menu Plus. L'onglet Appareils disparaît. Dans l'espion, les trames portent le nom de la pièce du radiateur (« Module → Chambre rouge »).
- **Accueil** : le signal de réception du radiateur s'affiche à côté de l'icône de détection de fenêtre.
- **Fiche du radiateur** : température maximale, détection de fenêtre ouverte (non prise en charge, désactivée, activée) et limitation de puissance (non prise en charge, 55, 70, 100 %) y sont réglées ; les réglages avancés quittent la page de la pièce. Titres des réglages en gras.
- **Boost supprimé** (inutile sur un radiateur à bain d'huile), aussi dans Home Assistant.
- Fenêtre d'écoute du module désactivée par défaut (mémoire).

## 1.0.3
- **Mémoire** : la connexion chiffrée (mise à jour en ligne, météo) échouait faute de mémoire (« SSL - Memory allocation failed », 77 Ko libres).
  - Fenêtre d'écoute du module ramenée de 400 à 150 trames (12 Ko au lieu de 32), et **désactivable** dans Dépannage › Écoute, comme sur le spa.
  - L'historique s'enregistre en flash par petits morceaux : plus de copie complète de 36 Ko en mémoire toutes les 30 min.

## 1.0.2
- Socle 0.8 : quand la mise à jour en ligne ou la météo n'arrivent pas à joindre leur serveur, le message dit pourquoi (nom introuvable, connexion ou chiffrement refusé, délai dépassé) et donne la mémoire disponible. Version de diagnostic.

## 1.0.1
- **Interroger** visait le module lui-même au lieu du radiateur choisi : corrigé (le radiateur de la première fiche est choisi d'office).
- **Réception radio dans une tâche à part** : la trame est lue dès son arrivée, même quand le module répond au téléphone ou à Home Assistant. Une réponse du radiateur pouvait se perdre.
- Écart de fréquence lu après la trame, comme la version ESPHome (il valait souvent 0 kHz).

## 1.0.0
- **Nouveau firmware** sur le socle commun (`esp32-socle`), à la place de la version ESPHome (0.13.1). Mêmes radiateurs, même appairage : l'identifiant du module (D0…) est toujours tiré de sa puce, les récepteurs déjà appairés le restent.
- Application : celle de la version ESPHome (accueil, pièce, historique, pièces, affichage, liaison, alertes, dépannage avec écoute), avec les pages communes du socle : réseau Wi-Fi avec recherche, mise à jour, Home Assistant, sécurité, application, état du module, journal.
- **Météo** : température extérieure relevée par le module (Open-Meteo), sur l'accueil et dans l'historique (pointillés).
- **Home Assistant** : un **thermostat par pièce** (chauffe/arrêt, Confort, Éco, Hors gel, Boost, consigne), **en chauffe**, **puissance moyenne** (W), **énergie** (kWh, pour le tableau Énergie), bouton **boost** (30 min), température extérieure, mise à jour du firmware. Les entités existantes gardent leurs identifiants (`lvi_p<i>_temp`…).
- Le **taux de chauffe** ne reprend plus la limite de puissance envoyée par la grosse télécommande (les deux se mélangeaient).
- **Radiateurs** (Plus › Radiateurs) : une fiche par radiateur, avec sa pièce (un radiateur par pièce), sa puissance, son récepteur et ses fonctions (fenêtre ouverte, limitation de puissance, correction de la sonde de -3 à +3 °C). La notion de télécommande disparaît : le module est la seule commande des radiateurs.
- Dépannage › Tests : appairage et interrogation d'un radiateur (délai et signal de la réponse, pour la portée). Le rejeu, l'envoi « comme la télécommande » et le test de la sonde sont retirés.
- Option par radiateur : **limite appliquée au calcul d'énergie** (désactivée par défaut, à valider par un test sur place).
- Deux versions : `lvi-complet.bin` et `lvi-leger.bin` (secours : état des pièces en lecture seule, pilotage par Home Assistant). Première installation par USB : `lvi-complet-installation.bin` à l'adresse 0x0 (efface les réglages ESPHome : Wi-Fi par le point d'accès « LVI-Setup », pièces à ressaisir).
