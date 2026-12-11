# Swell Keys — rapport de tests

## Phase 5 — Reverse (11 décembre 2026, intégration des paquets A, B, C, D)

Branche d'intégration : scaffold `e7de801` + Sample Reverse (A), Tempo Reverse FX (B), Reverse Reverb (C), rack et page
Reverse (D), fusionnés sans conflit, plus les corrections d'intégration ci-dessous. Mesures sur cette machine
(MacBook Pro M4 Pro, macOS 27.2), build Release, 48 kHz et blocs de 512 sauf mention. Le travail de niveau de sortie
(limiteur, `LevelTests`) et les commits suivants de `main` ne sont **pas** dans cette branche : ils restent à fusionner.

| Vérification | Résultat |
|---|---|
| `SwellKeysTests` synthétiques (sans bibliothèque) | **968 / 968** |
| `SwellKeysTests` complet sur `Banque & preset` | **1 159 / 1 159** |
| `SwellKeysTests` sur `Banque & preset`, `--quick` | **1 092 / 1 092** |
| Build Debug AddressSanitizer, `--quick` avec la bibliothèque | 1 088 / 1 092, aucune erreur sanitizer ; les 4 échecs sont des budgets de temps, normaux en Debug+ASan (CPU reverb + delay 16 % au lieu de < 1 %, dessin de la page Reverse 12,9 ms au lieu de < 8 ms) |
| pluginval, sévérité 10, VST3 du build (non installé) | SUCCESS |
| `SwellKeysHostTest` sur le VST3 du build | **12 / 12** (AU non testé : il faudrait l'installer dans `~/Library`) |
| Captures `--screenshots` avec la bibliothèque | 23 / 23, regardées : `main-rack.png`, `rack-detail-delay.png`, `reverse-page.png`, `reverse-page-pingpong.png` |
| auval, pluginval AU, test dans FL Studio | **non faits** (pas d'installation dans `~/Library` pour cette intégration) |

### De bout en bout dans le processeur (R7, vraie bibliothèque)

Accord fortissimo de 6 notes (vélocité 127, centré sur la tessiture de l'instrument, tenu 3,9 s), preset d'instrument
(Delay et Reverb légers allumés), transport à 120 BPM qui joue. Premier instrument au lancement, puis (passe complète)
le premier de chaque catégorie. Rendu hors ligne ; sur le premier instrument aussi en temps réel cadencé (un bloc par
période de bloc, comme un DAW) : **écart 0,0000000 et 0 sous-alimentation** dans toutes les configurations.

| Instrument | Forward | Reverse | Ping-Pong | Forward + Tempo Reverse 1/4 | Reverse + Reverse Reverb | Ping-Pong + les deux | Reverse Mix 50 % + les deux |
|---|---|---|---|---|---|---|---|
| Keys/Classic Rhodes | −4,5 dBFS | −4,2 | −3,8 | −2,6 | −3,8 | −2,2 | −3,9 |
| Organ/Church | −2,3 | −2,5 | −2,5 | −2,3 | −2,5 | −1,8 | −1,3 |
| Percusive/Celeste | −2,5 | −6,7 | −4,6 | −2,1 | −6,7 | −4,7 | −5,1 |
| Piano/Cinematic | −4,1 | −4,2 | −4,2 | −4,1 | −4,4 | −4,1 | −7,3 |
| Plucks/Classic marimba | **+1,5** | −9,8 | −7,7 | **+1,7** | −9,8 | −7,7 | −1,0 |

(crêtes en dBFS). Tout est fini. Toutes les configurations restent sous −1 dBFS, sauf le marimba : son accord
fortissimo **à sec, en Forward** dépasse déjà 0 dBFS (+1,5 dBFS, défaut de niveau déjà signalé, traité sur `main` par
le limiteur de sortie qui n'est pas dans cette branche). Le Tempo Reverse y ajoute 0,2 dB de crête. Énergie pendant
l'accord par rapport à Forward : −1,0 à +5,1 dB (le Ping-Pong rejoue la fenêtre deux fois, les effets ajoutent leur
signal). Sens vérifié par la position du passage le plus fort (fenêtres de 20 ms) : Forward 0–150 ms après la note,
Reverse 1 050–2 950 ms, Ping-Pong 1 240–3 130 ms (l'attaque arrive à la fin du segment inversé, Length 3 s par
défaut) ; non jugé sur l'orgue (son tenu, pas de sens mesurable).

Bascules pendant un accord tenu (Classic Rhodes, Reverse + Loop) : Tempo Reverse on/off, Reverse Reverb on/off, Mix
du Sample Reverse 50 → 100 → 0 %. Plus grande dérivée seconde autour de chaque bascule rapportée aux 50 ms d'avant :
0,90× à 1,28× (seuil 2×), identique hors ligne et en temps réel cadencé : **aucun clic**.

Instrument en streaming (`always`, préchargement 8 192 trames, budget réduit pour garder du streaming : 1,5 s
« reverse-resident », 72 samples encore streamés) : version reverse-resident demandée et livrée ; Reverse, Ping-Pong et
Reverse Mix 50 % avec les deux effets inversés : **hors ligne = temps réel cadencé (écart 0), 0 sous-alimentation** ;
Mix 100 % ne prend aucun canal disque, Mix 50 % en prend 6 (la tête Forward streame). Crêtes −3,7 / −3,4 / −2,0 dBFS.

### Mesures des paquets (Release)

- **Sample Reverse (A)** : lecture inversée exacte (erreur 0 sur rampe et bruit, int16 et float ; ±12 / −7 demi-tons
  égaux à une lecture Hermite de référence) ; Ping-Pong = inversé puis à l'endroit, demi-tour continu ; seams de Loop à
  ±0,16 dB ; synchro 1/2 à 120 BPM : la tête atteint l'attaque à 1 000,0–1 000,1 ms (0, +7, −5 demi-tons). CPU
  128 voix : Forward 259 µs, Reverse 250 µs (×0,97), Ping-Pong + Loop 246 µs, Mix 50 % 448 µs (×1,73) par bloc de 512.
  Bibliothèque réelle : fin utile trouvée sur chaque sample (fenêtre inversible moyenne 3,9–5,1 s) ; version
  reverse-resident en streaming = RAM (écart 0) ; aucun sample de la bibliothèque ne dépasse 8 s, donc cette version
  charge tout l'instrument en RAM (54–97 Mo).
- **Tempo Reverse FX (B)** : frontières de la grille à 0 échantillon près (PPQ de départ 0,37), ordre inversé exact ;
  identique pour des blocs de 32, 77, 512, 1 024 et de 44,1 à 192 kHz ; Grid Align : latence 24 000 à 120 BPM, 29 691 à
  97 BPM, 0 au-delà de 4 s ; Fade In / Fade Out −18,8 / −18,7 dB ; crossfade 8 ms : pas de clic (pas 0,041 contre 0,029
  pour un sinus seul). Mémoire par instance 13,9 Mo à 48 kHz (55,5 Mo à 192 kHz). CPU 4,1 µs par bloc (0,04 %).
- **Reverse Reverb (C)** : latence 0 ; corrélation G/D −0,018 ; Tone 0 → 100 % : centroïde ×2,9 ; niveau sur bruit
  blanc −6,0 dB ; changement de Length pendant le son : remplacement en 45 ms, pas de clic, la montée continue (±0,4 dB) ;
  synchro 1/2 à 120 BPM : fin à 1 100,7 ms pour 1 100 attendues. CPU : 55 µs (2 s, 48 kHz), 95 µs (8 s, 48 kHz), 110 µs
  (8 s, 192 kHz) par 512 échantillons ; pire sous-bloc pendant un remplacement 0,44 ms. Sur le vrai Rhodes à Mix 100 % :
  −74,7 dBFS les 200 premières ms, −25 dBFS à 1,6–2 s, crête −13 dBFS.
- **Interface (D)** : rack = exactement Reverse, Delay, Reverse Reverb, Reverb (aucun effet non fait) ; défilement et
  points seulement en cas de débordement (module factice de test) ; page Reverse : 69 composants, 0 hors cadre, 0
  chevauchement, 0 cible < 22 px, 0 texte coupé ; superpositions = trames de `computeSegment` à ±1 px (vrai segment
  après la fusion de A) ; dessin 5,9 ms (couche des crêtes en cache), 6,8 ms quand elle est redessinée.

### Corrections d'intégration

- Forme d'onde de la page Reverse : les colonnes (2 par pixel) étaient plus courtes qu'une période sur une note
  médium, et le min/max dessinait un faux battement sur une note tenue (vu sur la capture du Rhodes). Chaque colonne
  couvre maintenant au moins 20 ms.
- `EffectsChain` : les réglages de la Reverse Reverb sont transmis à chaque bloc, même quand tous les effets sont
  éteints (demande du paquet C : un changement fait effets éteints est prêt dès l'allumage). Sortie toujours identique
  bit à bit quand tout est éteint (R4).
- Test C7b (paquet C) : il attendait 400 ms d'horloge que la nouvelle IR soit seule en place ; il a échoué une fois sur
  une machine chargée (moyenne de charge 8,7). Il continue maintenant à alimenter le moteur jusqu'à 3 s de plus, avec
  les mêmes contrôles (aucune reconstruction en trop).
- R7 ajouté (ci-dessus) ; `SwellKeysRender --reverse` pour écouter les variantes.

### Limites connues de la phase 5

- Non faits ici : auval, pluginval sur l'AU, `SwellKeysHostTest` sur l'AU, test dans un DAW (FL Studio non touché),
  écoute à l'oreille (rendus produits par `SwellKeysRender --reverse`, jugés seulement par mesures).
- Avec Length 3 s (défaut), une note longue qui décroît lentement (Rhodes) commence son inversion dans une partie
  calme : premier échantillon au-dessus de −60 dBFS jusqu'à 1,2 s après la note. Full ou une Length plus courte
  change cela ; c'est un choix de réglage par défaut.
- Tempo Reverse : si un DAW donne une position PPQ sans tempo, le processeur suppose 120 BPM et la détection de saut
  peut se déclencher à chaque bloc ; groupes de 2 / 4 mesures alignés sur le compteur de mesures du DAW (non vérifié
  avec un DAW qui compte à partir de 1). Grid Align : le jeu en direct est en retard d'un segment (inhérent).
- Reverse Reverb : jusqu'à environ 100 Mo par instance à 192 kHz avec une IR de 8,5 s ; en bounce hors ligne, un
  changement automatisé de Length / Tone / Fade / Pre-delay prend effet après la reconstruction (5 à 100 ms d'horloge).
- Pas de compensation de niveau entre Forward et Reverse ; le marimba dépasse 0 dBFS à sec en fortissimo (limiteur sur
  `main`, pas ici).

## Niveaux de sortie : corrections après relecture du limiteur (11 décembre 2026)

`SwellKeysTests` : **742 / 742** synthétiques, **907 / 907** sur `Banque & preset` (**848 / 848** en `--quick`) ; `SwellKeysHostTest` sur le VST3 compilé : 14 / 14. Les corrections du code (`OutputLimiter.h`, `PluginProcessor.cpp`, tests) sont arrivées en partie dans le commit 8326bf3, qui les a emportées pendant leur écriture ; ce commit-ci les complète.

Défauts relevés par la relecture de 0fb0275, vérifiés un par un, corrigés avec un test de régression chacun (chaque
test échoue sur l'ancien code, vérifié) :

1. **Le relâchement lent (400 ms) ne s'enclenchait presque jamais, et dépendait de la fréquence
   d'échantillonnage.** L'enveloppe lente monte de `held × chargeCoef` par échantillon (≈ 2,1e-5 × la réduction à
   48 kHz, 1,04e-5 à 96 kHz) et était remise à 0 dès qu'elle passait sous 1e-5, y compris pendant sa charge : elle
   ne pouvait se charger qu'au-delà d'environ 5,7 dB de réduction à 44,1 / 48 kHz et 28 dB à 96 kHz. Le test de
   l'époque passait parce qu'il dépassait de 6 dB. Correction : la remise à 0 n'a lieu que pendant la décroissance.
   Mesures (dépassement de 4 dB, réduction 100 / 400 ms après sa fin) :

   | | 5 ms, avant | 1 s, avant | 5 ms, après | 1 s, après |
   |---|---|---|---|---|
   | 44,1 / 48 / 96 kHz | 0,66 / 0,002 dB | 0,66 / 0,00 dB | 0,66 / 0,031 dB | **1,86 / 0,83 dB** (identique aux trois fréquences) |

   1 s à 12 dB au-dessus, 96 kHz : avant 1,41 / 0,00 dB (relâché en 50 ms), après 4,33 / 1,78 dB. Test : « slow
   release charges at any depth, the same at 44.1, 48 and 96 kHz ».
   Conséquence sur la bibliothèque : réductions maximales inchangées, mais elles durent plus longtemps — plus longue
   durée au-dessus de 0,1 dB : (a) 1,1 → 1,6 s, (b) 1,1 → 1,3 s, (c) 2,2 → 3,0 s, (e) 1,6 → 2,4 s (toutes sur Uzi) ;
   retour exact à l'unité (sortie de nouveau bit-exacte) 1,2 à 5,8 s après une réduction, 6,1 s au plus sur un geste
   tenu 3 s (avant : 2,6 s au plus). Un dépassement bref laisse quelques centièmes de dB pendant ce temps (0,03 dB
   400 ms après un dépassement de 5 ms à 4 dB).
2. **Un dépassement de moins de 1e-5 (0,0001 dB) passait sans réduction** (la réduction requise était aussi remise
   à 0 sous ce seuil) : des échantillons à plafond × (1 + 5e-6) sortaient à −0,99996 dBFS, et un dépassement d'un
   ulp pouvait arrondir `1 − plafond / crête` à 0. Correction : la réduction requise n'est jamais remise à 0 tant
   qu'elle est maintenue, et vaut au moins un epsilon float sur tout dépassement (la garde d'arrondi joue alors).
   Test « tiny overs … never pass » : 40 / 40 échantillons au-dessus du plafond avant, 0 / 40 après (5e-6, 1 et
   2 ulps). Inaudible, mais la garantie « aucun échantillon au-dessus du plafond » du code est maintenant vraie.
3. **« −1 dBFS en crête vraie » était exagéré.** C'est un plafond en crête échantillon, avec une détection 4× qui
   limite la plupart des crêtes inter-échantillons : sortie de la bibliothèque −0,92 dBTP au plus (Uzi, 0,08 dB
   au-dessus de −1) ; synthétique 12 dB au-dessus du plafond : sinus près de Nyquist (0,40 à 0,48 fs, 44,1 / 48 /
   96 kHz) −1,00 dBTP, mais bruit blanc pleine bande continu **+0,57 dBTP** (48 kHz ; +0,50 à 44,1, +0,41 à 96).
   Commentaires du code, README et `LoadOptions` corrigés ; test « near-Nyquist sines and full-band noise … true
   peak not guaranteed » qui affiche ces valeurs (échantillon ≤ −1 dBFS vérifié).
4. **Statistique de réduction maximale du processeur** (`limiterMinGain`) : lecture puis écriture séparées sur le
   fil audio, contre un `exchange` d'un autre fil : un minimum pouvait se perdre. Remplacé par
   `fx::lowerAtomicTo` (compare-exchange, sans verrou). Test de stress (3 fils qui abaissent, 1 qui échange,
   8 tours) : 4 / 8 tours exacts avec l'ancien schéma, 8 / 8 après. Ne sert qu'aux tests.
5. **Les chiffres annoncés sous-estimaient la limitation quand les accords sont tenus plus de 1,5 s.** Nouveaux
   gestes mesurés sur les 34 instruments, tenus jusqu'à la fin de la fenêtre de 3 s, chacun joué 4 fois de suite
   (les round robins changent) en gardant le pire : (f) accord 10 notes v127 tenu 3 s : **3,80 dB** (Uzi, entrée
   +2,8 dBFS ; relâché à 1,5 s : 3,1 dB, +1,9), 20 / 34 instruments réduits ; (g) arpège à la pédale v127, pédale
   tenue 3 s : **5,10 dB** (Uzi, entrée **+4,0 dBFS**, au-dessus du plafond de +3,5 dBFS que l'estimation
   suppose : l'estimation suit chaque geste 1,25 s), 18 / 34 ; (h) accord 10 notes v100 tenu 3 s : 0,28 dB au plus
   (Phonia ; Uzi 0,3 dB arrondi ; Good vibes < 0,05 dB), **3 / 34** instruments (2 relâché à 1,5 s). La relecture
   mesurait 3,86 / 5,08 / 0,83 dB sur Uzi : les deux premiers sont reproduits, pas le 0,83 dB à v100 (0,3 dB au
   pire sur nos 4 répétitions ; la crête d'un accord tenu dépend des round robins joués). Tests : (f) et (g)
   ≤ 5,5 dB, (h) ≤ 1 dB. La justification du +3,5 dBFS (« accord v100 presque intact ») reste vraie tenu 3 s dans
   nos mesures, mais le fortissimo tenu perd jusqu'à 5,1 dB et non 4.

**Non corrigé (choix ou limites, chiffres réels)** :

- **Égalisation des volumes incomplète** (reconnu dans 0fb0275) : volume apparié 7,7 dB d'écart (−30,7 à −23,0) ;
  note seule C4 rendue avec effets, 400 ms d'attaque : **15,8 dB** d'écart (−33,7 Energy à −17,9), 5,5 dB sur les
  80 % centraux. La relecture mesure 9,2 dB « tel qu'entendu » (effets actifs, autre mesure, non reproduite ici)
  contre 5,9 dB à cfdce9f (qui saturait jusqu'à +6,3 dBFS) et 10,5 dB à bd412c7 ; les quatre instruments les plus
  percussifs restent 2,8 à 6,3 dB plus bas qu'à cfdce9f. Le réglage reste le choix +3,5 dBFS (tableau du choix
  ci-dessous) : resserrer l'écart demande de laisser le limiteur agir en jeu normal.
- L'estimation des gestes au chargement suit chaque geste 1,25 s : un accord ou un arpège tenu plus longtemps peut
  entrer dans le limiteur au-dessus du plafond de +3,5 dBFS (+4,0 dBFS mesuré, point 5). Non recalibré ici (cela
  changerait le niveau de tous les instruments) ; le limiteur le prend.
- Contenu sous 25 Hz au-dessus du plafond : le maintien de 20 ms ne couvre plus une période, le gain ondule
  (THD+N −48 dB à 20 Hz selon la relecture), conforme au « jusqu'à 25 Hz » documenté.
- Échantillon non fini : il ressort une latence plus tard et la garde non-finie du processeur efface le bloc et
  remet le limiteur à zéro (état récupéré).
- Rien d'alloué, verrouillé ni journalisé dans `process()` (vérifié par la relecture) ; `prepare()` réalloue
  correctement à chaque fréquence.

## Niveaux de sortie : plus fort, limiteur à anticipation (11 décembre 2026)

`SwellKeysTests` : **738 / 738** synthétiques, **900 / 900** sur `Banque & preset` (**841 / 841** en `--quick`) ;
`SwellKeysHostTest` sur le VST3 compilé : 14 / 14 (dont la latence annoncée à l'hôte une fois préparé : 66
échantillons à 44,1 kHz, 144 à 96 kHz) ; pluginval sévérité 10 sur le VST3 compilé (non installé) : SUCCESS (sa
fiche « Reported latency: 0 » est lue avant toute préparation, côté hôte VST3, malgré `setLatencySamples` dans le
constructeur).

Demande du propriétaire : le volume global est un peu faible, le monter légèrement, **surtout sans saturer**.

**Avant** (bd412c7, mesuré avec les réglages actuels) : volume apparié médian **−28,8 dB RMS** (−25 à la phase des
effets légers), écart **10,9 dB** entre instruments (−36,2 à −25,3) ; les 34 instruments étaient plafonnés pour que
leurs gestes fortissimo estimés restent à −2 dBFS, ce qui coûtait jusqu'à 11,2 dB aux instruments à forte crête
(Classic marimba, Energy, Phonia, Cliquer) ; le limiteur de sécurité (latence 0, plafond −0,3 dBFS) n'agissait jamais.

**Principe** : remonter la cible et laisser un vrai limiteur de crête prendre les quelques dB des attaques
synchrones (10 notes frappées ensemble) au lieu de baisser tout l'instrument.

1. **Limiteur à anticipation** (`Engine/Effects/OutputLimiter.h`, remplace le limiteur de sécurité) : plafond
   **−1 dBFS en crête vraie** ; détection sur les échantillons et 3 points entre chaque paire (4×, interpolation
   sinc fenêtrée de 16 points) ; **anticipation 1,5 ms** (72 échantillons à 48 kHz, 66 à 44,1, 144 à 96 ; annoncée
   par `setLatencySamples` dès la construction puis à chaque `prepareToPlay`, l'hôte la compense) ; le gain descend
   en rampe droite sur 1,4 ms avant la crête (maximum glissant puis moyenne glissante : le gain appliqué n'est jamais
   au-dessus de ce que la crête exige, démontré dans le code et testé) ; **maintien 20 ms** (pas d'ondulation du
   gain sur une basse jusqu'à 25 Hz) ; **relâchement adapté au programme** : 50 ms après une attaque brève, 400 ms
   quand la réduction dure (une enveloppe lente qui ne se charge, constante 1 s, que pendant les réductions
   prolongées) ; stéréo lié ; garde finale qui rattrape l'arrondi float du produit (4 à 9 échantillons sur 384 000
   dans les tests de torture) ; aucune allocation, verrou, disque ni
   journal dans `process` (tout est alloué dans `prepare`). **Bit-exact sous le plafond** : il ne multiplie pas, la
   sortie est l'entrée retardée. CPU : 18 µs par bloc de 512 en limitation permanente (0,17 % du temps réel à 48 kHz).
2. **Calibrage** (`LoadOptions`) : cible **−23 dB RMS** (au lieu de −25), note la plus forte à −3 dBFS au plus (au
   lieu de −6 : une note seule n'atteint jamais le limiteur), gestes fortissimo estimés plafonnés à **+3,5 dBFS avant
   le limiteur** (au lieu de −2 dBFS). Aucun nom d'instrument.

**Choix du plafond, par la mesure** (cible −23, 34 instruments, effets par défaut ; réduction maximale du limiteur
sur l'ensemble de la bibliothèque) :

| Plafond des gestes estimés | Volume apparié médian | Écart entre instruments | (a)–(c) v127 | (d) accord v100 | (e) glissando v127 |
|---|---|---|---|---|---|
| +2 dBFS (exemple de la demande) | −24,8 | 9,2 dB | 3,0 dB | 0 | 3,9 dB |
| +3 dBFS | −23,9 | 8,2 dB | 3,6 dB | 0 | 4,9 dB |
| **+3,5 dBFS (retenu)** | **−23,4** | **7,7 dB** | **4,1 dB** | **0,3 dB (2 instr.)** | **5,1 dB** |
| +4 dBFS | −23,0 | 7,2 dB | 4,6 dB | 0,8 dB (3 instr.) | 5,6 dB |
| +6 dBFS | −23,0 | 5,2 dB | 6,3 dB | 2,8 dB (6 instr.) | 6,6 dB |
| +8 dBFS | −23,0 | 3,2 dB | 8,3 dB | 4,8 dB (8 instr.) | 6,6 dB |

Les trois objectifs se contredisent pour les instruments à très forte crête : ramener l'écart à 4–5 dB demande
+6 dBFS ou plus, et alors le limiteur agit en jeu normal (accord de 10 notes à vélocité 100 : jusqu'à 2,8 dB sur
Phonia) et prend plus de 6 dB sur le fortissimo. Priorité « surtout sans saturer » : +3,5 dBFS, le dernier réglage où
l'accord à vélocité 100 n'est presque pas touché (0,3 dB au plus, sur 2 instruments, 73 ms au-dessus de 0,1 dB) et où
le fortissimo à 10 notes perd au plus 4 dB. Le réglage unique reste `maxLoudPlayingPeakDb`.

**Résultats** (processeur, 34 instruments, réglages par défaut actuels — Reverb Ambient 25 %, Delay 1/4 ping-pong
10 %, enveloppe Linéaire —, deux processeurs identiques, l'un avec le limiteur, l'autre sans, mêmes événements) :

- **Volume** : médiane **−23,4 dB RMS** (+5,4 dB par rapport à bd412c7, +1,6 dB par rapport à la phase des effets
  légers), écart **7,7 dB** (au lieu de 10,9 ; 80 % central dans 4,9 dB) ; 14 instruments exactement à la cible,
  Felt à −24,4 (gain au maximum, +12 dB), 19 plafonnés (tous exactement au plafond, testé). Les quatre instruments
  à forte crête montent de 5,5 dB mais
  restent les plus bas : Classic marimba −30,7, Phonia −29,3, Energy −28,5, Cliquer −27,9 dB RMS (écart non ramené à
  4–5 dB, voir le choix ci-dessus). Note seule C4 mesurée au rendu avec effets : médiane −24,0 dB RMS (−27,9 avant,
  à sec).
- **Sortie** : sur les 5 gestes et une note seule, pour les 34 instruments, crête échantillon **≤ −1,00 dBFS** et
  crête vraie (4×, interpolateur de 96 points du test) **≤ −0,94 dBTP**. Cas extrême (20 notes fortissimo, master
  +6 dB, effets) : −1,00 dBFS, −0,92 dBTP, réduction jusqu'à 12,6 dB (sans limiteur : +5,7 à +11,6 dBFS).
- **Travail du limiteur** (réduction max, instruments touchés, plus longue durée au-dessus de 0,1 dB) :
  (a) accord 10 notes v127 : **3,75 dB** (Phonia), 20 / 34, 1,1 s (Uzi) ; (b) cluster 10 touches v127 : **3,54 dB**
  (Old Marimba), 21 / 34, 1,1 s ; (c) arpège pédale 16 notes v127 : **4,05 dB** (Uzi), 15 / 34, 2,2 s (Uzi : réduction
  qui dure, relâchement lent, voulu) ; (d) même accord à v100 : **0,28 dB** (Phonia ; Good vibes < 0,05 dB), 2 / 34,
  73 ms ; (e) glissando 20 notes v127 : **5,13 dB** (Uzi), 25 / 34, 1,6 s ; note seule v127 : **jamais** (0 / 34).
- **Distorsion** : sinus maintenus 3 dB au-dessus du plafond (50 Hz à 5 kHz, régime établi) : THD+N ≤ −145 dB (le
  maintien de 20 ms garde le gain immobile ; l'ancien relâchement sans maintien donnait −36 dB à 50 Hz). Comparaison
  limité / non limité sur l'instrument le plus réduit (Uzi, glissando, 5,1 dB) : par bande d'octave, le limité perd
  1,7 à 2,1 dB de 125 Hz à 16 kHz (la réduction elle-même), sans bande qui monte sauf 62,5 Hz (+16 dB, mais à
  −43 dB de la bande la plus forte : bandes latérales d'un changement de gain en 1,4 ms sur des notes graves) ; résidu
  après mise à l'échelle −17,4 dB, qui est le changement de dynamique, pas de la distorsion. Sur toute la
  bibliothèque, l'énergie créée dans une bande reste à −34,9 dB au plus de la bande la plus forte (non pondéré,
  Energy, octave 31 Hz) et à −57,3 dB au plus en pondération A (Steamy) ; critère testé : −40 dB pondéré A, −30 dB
  non pondéré.

**Avant / après** (« avant » = bd412c7 avec les réglages actuels ; le limiteur n'agissait jamais avant) :

| Instrument | Gain (dB) | Volume apparié (dB RMS) | Coupe par l'estimation (dB) | Pire (a–c) avec effets, avant (dBFS) | Note seule C4 avec effets, après (dB RMS) |
|---|---|---|---|---|---|
| Keys/Classic Rhodes | −4,3 → +0,4 | −27,6 → **−23,0** | 2,6 → 0,0 | −2,5 | −23,7 |
| Keys/Duo | −9,1 → −3,6 | −29,6 → **−24,1** | 4,6 → 1,1 | −3,3 | −22,3 |
| Keys/Energy | −0,1 → +5,4 | −34,0 → **−28,5** | 8,8 → 5,5 | −3,9 | −33,7 |
| Keys/Good vibes | −1,4 → +3,7 | −28,1 → **−23,0** | 3,1 → 0,0 | −2,6 | −22,9 |
| Keys/Guitaret | −4,1 → +1,4 | −29,0 → **−23,5** | 4,0 → 0,5 | −4,2 | −25,6 |
| Keys/Lizard Keys | −4,7 → +0,8 | −32,0 → **−26,5** | 3,0 → 0,5 | −5,3 | −26,6 |
| Keys/Motioned | +1,5 → +7,0 | −28,8 → **−23,3** | 3,8 → 0,3 | −5,3 | −22,8 |
| Keys/Retrospective | −5,3 → +0,2 | −28,8 → **−23,3** | 3,8 → 0,3 | −4,5 | −26,1 |
| Keys/Sky Rhodes | −2,1 → +0,6 | −25,7 → **−23,0** | 0,7 → 0,0 | −3,9 | −24,7 |
| Keys/Steamy | −6,3 → −1,4 | −28,0 → **−23,0** | 3,0 → 0,0 | −4,6 | −25,0 |
| Organ/Church | −4,4 → −0,3 | −27,1 → **−23,0** | 2,1 → 0,0 | −2,4 | −23,9 |
| Organ/Organic | −9,1 → −5,2 | −26,9 → **−23,0** | 1,9 → 0,0 | −1,9 | −22,7 |
| Organ/The Good One | −10,4 → −4,9 | −29,8 → **−24,3** | 4,8 → 1,3 | −3,7 | −21,8 |
| Percusive/Celeste | −6,8 → −1,3 | −29,6 → **−24,1** | 4,6 → 1,1 | −5,1 | −19,2 |
| Percusive/Celestial | −1,4 → +3,7 | −28,1 → **−23,0** | 3,1 → 0,0 | −4,1 | −18,3 |
| Percusive/Clavinet | −8,5 → −3,0 | −29,6 → **−24,1** | 4,6 → 1,1 | −6,0 | −24,9 |
| Percusive/Long Notes | −3,1 → −0,9 | −25,3 → **−23,0** | 0,3 → 0,0 | −1,2 | −23,7 |
| Percusive/Old Marimba | −9,2 → −3,7 | −32,5 → **−27,0** | 4,1 → 1,6 | −3,0 | −26,0 |
| Percusive/Uzi | +1,1 → +6,6 | −29,9 → **−24,4** | 4,9 → 1,4 | −2,6 | −25,5 |
| Piano/Cinematic | −5,5 → 0,0 | −29,1 → **−23,6** | 4,1 → 0,6 | −4,8 | −27,2 |
| Piano/Damped | −0,1 → +4,8 | −27,9 → **−23,0** | 2,9 → 0,0 | −4,2 | −23,8 |
| Piano/Dreams | −6,4 → −0,9 | −28,9 → **−23,4** | 3,9 → 0,4 | −6,0 | −24,6 |
| Piano/Eternal | −5,4 → −0,9 | −27,5 → **−23,0** | 2,5 → 0,0 | −4,3 | −21,8 |
| Piano/Felt | +9,3 → +12,0 | −27,1 → **−24,4** | 2,1 → 0,0 | −4,8 | −24,0 |
| Piano/Old School | −7,8 → −2,3 | −29,2 → **−23,7** | 4,2 → 0,7 | −3,6 | −24,0 |
| Piano/Purify | +4,0 → +8,7 | −27,7 → **−23,0** | 2,7 → 0,0 | −3,4 | −22,4 |
| Piano/Space | −8,1 → −5,2 | −25,9 → **−23,0** | 0,9 → 0,0 | −4,0 | −24,0 |
| Piano/Undistingurshed | −6,1 → −2,4 | −26,7 → **−23,0** | 1,7 → 0,0 | −3,3 | −22,5 |
| Plucks/Classic marimba | −10,7 → −5,2 | −36,2 → **−30,7** | 11,2 → 7,7 | −5,1 | −32,1 |
| Plucks/Cliquer | −12,1 → −6,6 | −33,4 → **−27,9** | 8,4 → 4,9 | −5,7 | −26,7 |
| Plucks/Dirt | −11,7 → −8,2 | −26,5 → **−23,0** | 1,5 → 0,0 | −3,2 | −23,6 |
| Plucks/Marimba | −10,8 → −5,3 | −31,0 → **−25,5** | 6,0 → 2,5 | −3,6 | −22,8 |
| Plucks/Metal | −13,7 → −8,2 | −31,8 → **−26,3** | 6,8 → 3,3 | −5,3 | −25,7 |
| Plucks/Phonia | −13,3 → −7,8 | −34,8 → **−29,3** | 8,4 → 5,9 | −2,8 | −27,5 |

Gestes après correction, avec effets : crête à l'entrée du limiteur (dBFS) · réduction max / durée au-dessus de
0,1 dB ; « — » : le limiteur ne fait rien. En sortie, toujours ≤ −1,00 dBFS et ≤ −0,94 dBTP.

| Instrument | (a) accord 10 notes v127 | (b) cluster 10 touches v127 | (c) arpège pédale 16 notes v127 | (d) accord 10 notes v100 | (e) glissando 20 notes v127 |
|---|---|---|---|---|---|
| Keys/Classic Rhodes | −1,2 · — | +0,2 · **1,2** dB / 407 ms | +2,1 · **3,1** dB / 521 ms | −4,5 · — | +1,4 · **2,4** dB / 782 ms |
| Keys/Duo | −1,2 · — | +2,2 · **3,2** dB / 192 ms | −1,4 · — | −4,6 · — | −0,5 · **0,5** dB / 117 ms |
| Keys/Energy | +1,6 · **2,6** dB / 208 ms | −6,8 · — | −5,2 · — | −1,8 · — | −5,6 · — |
| Keys/Good vibes | +2,5 · **3,5** dB / 273 ms | −2,1 · — | −1,9 · — | −1,0 · **0,0** dB / 0 ms | −0,8 · **0,2** dB / 77 ms |
| Keys/Guitaret | +1,1 · **2,1** dB / 457 ms | −2,5 · — | +1,3 · **2,3** dB / 636 ms | −2,3 · — | +2,7 · **3,7** dB / 720 ms |
| Keys/Lizard Keys | −0,8 · **0,2** dB / 42 ms | −4,4 · — | +0,2 · **1,2** dB / 600 ms | −4,6 · — | −2,0 · — |
| Keys/Motioned | +0,2 · **1,2** dB / 303 ms | −0,1 · **0,9** dB / 131 ms | −0,6 · **0,4** dB / 91 ms | −3,1 · — | +0,6 · **1,6** dB / 287 ms |
| Keys/Retrospective | −0,7 · **0,3** dB / 97 ms | +1,0 · **2,0** dB / 167 ms | −2,4 · — | −4,2 · — | −1,0 · **0,0** dB / 0 ms |
| Keys/Sky Rhodes | −2,2 · — | −1,5 · — | −1,1 · — | −5,3 · — | −0,7 · **0,3** dB / 103 ms |
| Keys/Steamy | −0,5 · **0,5** dB / 102 ms | +0,4 · **1,4** dB / 151 ms | −2,3 · — | −4,0 · — | +0,3 · **1,3** dB / 179 ms |
| Organ/Church | −0,7 · **0,3** dB / 83 ms | +0,4 · **1,4** dB / 839 ms | +1,7 · **2,7** dB / 1424 ms | −4,7 · — | +2,7 · **3,7** dB / 1593 ms |
| Organ/Organic | −1,2 · — | −0,2 · **0,8** dB / 224 ms | +2,0 · **3,0** dB / 311 ms | −4,6 · — | +2,8 · **3,8** dB / 897 ms |
| Organ/The Good One | −3,9 · — | −2,2 · — | +1,8 · **2,8** dB / 1436 ms | −6,6 · — | +1,2 · **2,2** dB / 1374 ms |
| Percusive/Celeste | −0,6 · **0,4** dB / 110 ms | −0,6 · **0,4** dB / 89 ms | +0,4 · **1,4** dB / 180 ms | −3,7 · — | +2,8 · **3,8** dB / 676 ms |
| Percusive/Celestial | −0,6 · **0,4** dB / 228 ms | +1,0 · **2,1** dB / 247 ms | +0,9 · **2,0** dB / 356 ms | −4,0 · — | +3,9 · **5,0** dB / 814 ms |
| Percusive/Clavinet | −0,5 · **0,6** dB / 108 ms | −0,6 · **0,4** dB / 88 ms | −0,7 · **0,3** dB / 76 ms | −3,9 · — | +0,8 · **1,8** dB / 213 ms |
| Percusive/Long Notes | −3,3 · — | −1,8 · — | +1,1 · **2,1** dB / 315 ms | −5,8 · — | +0,9 · **1,9** dB / 919 ms |
| Percusive/Old Marimba | −1,2 · — | +2,5 · **3,5** dB / 191 ms | −3,9 · — | −4,6 · — | −3,0 · — |
| Percusive/Uzi | +1,9 · **3,1** dB / 1105 ms | +1,3 · **2,4** dB / 1059 ms | +2,9 · **4,0** dB / 2202 ms | −1,8 · — | +4,1 · **5,1** dB / 1605 ms |
| Piano/Cinematic | −1,6 · — | +0,7 · **1,8** dB / 161 ms | −2,4 · — | −5,0 · — | −0,9 · **0,1** dB / 73 ms |
| Piano/Damped | −0,9 · **0,1** dB / 24 ms | +0,7 · **1,7** dB / 238 ms | −0,8 · **0,2** dB / 43 ms | −4,3 · — | +1,1 · **2,1** dB / 354 ms |
| Piano/Dreams | −3,3 · — | −1,5 · — | −0,5 · **0,5** dB / 118 ms | −6,6 · — | +1,8 · **2,8** dB / 289 ms |
| Piano/Eternal | −0,9 · **0,1** dB / 0 ms | −2,1 · — | +0,2 · **1,2** dB / 636 ms | −4,3 · — | +0,9 · **1,9** dB / 548 ms |
| Piano/Felt | −2,9 · — | −3,2 · — | −2,1 · — | −6,3 · — | −0,8 · **0,2** dB / 54 ms |
| Piano/Old School | +1,9 · **2,9** dB / 183 ms | 0,0 · **1,0** dB / 140 ms | −2,0 · — | −1,5 · — | −0,1 · **0,9** dB / 132 ms |
| Piano/Purify | +0,6 · **1,6** dB / 198 ms | +1,2 · **2,3** dB / 172 ms | −1,1 · — | −2,9 · — | +1,2 · **2,2** dB / 358 ms |
| Piano/Space | −1,1 · — | −1,5 · — | −2,6 · — | −4,6 · — | −1,2 · — |
| Piano/Undistingurshed | −2,6 · — | +0,4 · **1,4** dB / 238 ms | −1,6 · — | −6,0 · — | +2,3 · **3,3** dB / 324 ms |
| Plucks/Classic marimba | −1,8 · — | +0,4 · **1,4** dB / 150 ms | −8,9 · — | −5,2 · — | −8,1 · — |
| Plucks/Cliquer | −0,2 · **0,8** dB / 125 ms | −3,9 · — | −5,9 · — | −3,6 · — | −4,3 · — |
| Plucks/Dirt | +0,3 · **1,3** dB / 147 ms | −1,7 · — | −1,7 · — | −3,2 · — | −0,5 · **0,5** dB / 222 ms |
| Plucks/Marimba | −2,3 · — | +1,9 · **2,9** dB / 183 ms | −3,2 · — | −5,8 · — | −2,2 · — |
| Plucks/Metal | +0,2 · **1,2** dB / 143 ms | −0,2 · **0,8** dB / 123 ms | −5,3 · — | −3,3 · — | −3,7 · — |
| Plucks/Phonia | +2,7 · **3,7** dB / 201 ms | −0,5 · **0,5** dB / 100 ms | −5,8 · — | −0,7 · **0,3** dB / 73 ms | −4,4 · — |

**Limites connues, chiffres réels** :

- Écart de volume apparié 7,7 dB (objectif 4–5 dB non atteint) : c'est le prix de ne pas faire agir le limiteur en
  jeu normal (tableau du choix ci-dessus).
- Latence de 1,5 ms : compensée par l'hôte en lecture, mais ajoutée au jeu en direct. Le test d'attaque (« moins de
  4 ms ») retire maintenant la latence annoncée et l'affiche (3,98 ms + 1,50 ms).
- Bandes latérales graves d'un changement de gain rapide (anticipation courte) : jusqu'à −34,9 dB de la bande la plus
  forte, dans l'octave 22–44 Hz (Energy, accord fortissimo), là où l'oreille est la moins sensible.
- Bruit blanc pleine bande +12 dBFS (torture, énergie jusqu'à Nyquist) : crête vraie −0,34 dBTP, car un
  interpolateur de 16 points sous-estime près de Nyquist ; limité à 18 kHz : −0,96 dBTP. Les instruments réels :
  ≤ −0,94 dBTP.
- Après une réduction qui dure (arpège pédale, glissando), le retour complet à l'unité prend jusqu'à 2,6 s
  (au-dessus de 0,1 dB : 2,2 s au plus) : c'est le relâchement lent voulu, qui évite le pompage.
- La gamme de réduction mesurée vaut pour la sensibilité de vélocité par défaut (85 %) ; à 0 % chaque note est à
  pleine vélocité et un accord « v100 » sonne comme un v127.
- AU : non revalidé (auval exige l'installation dans `~/Library`, exclue ici) ; même code que le VST3.

Tests ajoutés ou changés (`Tests/LevelTests.cpp`, `Tests/EngineTests.cpp`, `Tests/HostTest.cpp`) : latence ≤ 1,5 ms
à 7 fréquences et annoncée par le processeur et par le VST3 ; délai bit-exact sous le plafond (blocs aléatoires) ;
crêtes inter-échantillons (sinus fs/4 à −1,5 dBFS échantillon, +1,5 dBTP → −1,00 dBTP) ; torture jusqu'à +12 dBFS
(échantillon ≤ −1 dBFS, crête vraie) ; rampe d'attaque avant la crête ; relâchement adapté au programme ; THD+N ;
mono, non-fini, inactif ; CPU ; sur la vraie bibliothèque : volume apparié (médiane à la cible ±0,5 dB, écart
≤ 8 dB), sortie ≤ −1 dBFS / ≤ −0,5 dBTP par instrument, réduction : jamais sur une note seule, ≤ 0,5 dB sur l'accord
v100, ≤ 5,5 dB sur (a)–(c), ≤ 7,5 dB sur (e), cas extrême, distorsion ; queue de `getTailLengthSeconds` + 1,5 ms.

## Niveaux de sortie : revue (11 décembre 2026)

`SwellKeysTests` : **721 / 721** synthétiques, **875 / 875** sur `Banque & preset` (**817 / 817** en `--quick`).

Corrigé, avec un test de régression chacun :

- **Limiteur : dépassement du plafond de quelques ulps.** Le gain était calculé comme `1 − (1 − c / a)` : le produit
  arrondi pouvait finir au-dessus du plafond (0,96605104 pour 0,96605086), et un échantillon moins de 0,0001 dB
  au-dessus du plafond n'était pas limité du tout (sa réduction retombait à zéro). Le gain est maintenant pris sur
  le plafond, puis descendu d'un ulp tant que le produit arrondi le dépasse. Test : les 2 000 floats juste au-dessus
  du plafond puis 400 000 niveaux aléatoires jusqu'à +24 dBFS, limiteur au repos et en plein retour : avant,
  68 610 dépassements (jusqu'à 0,96606046) ; après, 0. Un échantillon infini n'est pas limité (le processeur vide
  déjà un tel bloc, inchangé).
- **`OutputLimiter.h` n'incluait que `juce_core`** alors qu'il utilise `juce::Decibels` (`juce_audio_basics`) : il ne
  compilait que placé après les en-têtes audio. Test : `Tests/StandaloneHeaders.cpp`, où il est le premier include
  (la compilation des tests échouait avant la correction).
- **Validation estimation / moteur : l'affirmation « à 0,1 dB près » n'était pas testée.** Le chargeur expose
  maintenant ses gestes (`loudPlayingGestures`, `estimateGesturePeakDb`). Sur l'accord et le cluster exacts des
  tests, à 48 kHz, le plugin ne dépasse jamais l'estimation (au plus +0,00 dB) ; l'écart dans l'autre sens va
  jusqu'à 0,43 dB (Uzi : l'estimation prend la pire rotation de round robin). L'estimation interpole linéairement
  à 48 kHz, le moteur en Hermite à la fréquence de l'hôte : les mêmes gestes rendus à 44,1, 48 et 96 kHz ont la
  même crête à 0,04 dB près (testé, 34 instruments).
- **Chemin streamé de l'estimation jamais exercé sur la vraie bibliothèque** (en mode automatique aucun instrument
  ne streame) : chaque instrument est maintenant aussi chargé en streaming forcé (préchargement 4 096 trames),
  sans puis avec l'analyse en cache : estimation et gain identiques à la RAM pour les 34.

Précisé (documentation corrigée, pas de changement de niveau) :

- **−2 dBFS ne vaut que pour les gestes estimés** (accords à deux mains, clusters de 10 touches, arpèges à la
  pédale). Hors de cet ensemble on peut monter plus haut : glissando de 20 touches blanches toutes les 30 ms (toutes
  tenues) et cluster de 12 touches, à sec, limiteur coupé : jusqu'à −0,7 dBFS (Organic), 5 instruments sur 34
  au-dessus de −2 dBFS ; la revue a mesuré jusqu'à −0,4 dBFS (Guitaret) sur son propre glissando. Toujours sous
  0 dBFS (testé) ; le limiteur (−0,3 dBFS) reste le filet. Étendre les gestes estimés baisserait encore le niveau
  des instruments concernés.
- **Les 34 instruments sont plafonnés**, pas 33 : le moins touché, Long Notes, perd 0,29 dB (Sky Rhodes 0,73,
  Piano/Space 0,88) ; tous sont exactement à −2,00 dBFS estimés.

Non changé (décision produit) : **l'égalisation de volume est nettement moins bonne** (chiffres ci-dessous,
confirmés par la revue : note seule C4 de 10,0 à 15,6 dB d'écart, médiane 3 à 4 dB plus bas ; Energy, Classic
marimba, Phonia et Cliquer loin sous les autres). C'est le prix d'aucune saturation sur les gestes estimés ; le seul
réglage est `LoadOptions::maxLoudPlayingPeakDb` (−2 dBFS). Le relever (le limiteur rattrape les extrêmes) ou
limiter la baisse par instrument est un choix du propriétaire.

## Niveaux de sortie : plus aucune saturation en jeu fort (11 décembre 2026)

`SwellKeysTests` : **719 / 719** synthétiques, **869 / 869** sur `Banque & preset` (**811 / 811** en `--quick`).
Nouveau fichier `Tests/LevelTests.cpp` (`SwellKeysTests <bibliothèque> --level-only` le lance seul).

**Mesure avant correction** (processeur, paramètres par défaut, vélocité 127, sensibilité par défaut, chaque
instrument de la bibliothèque, sec puis avec ses effets légers) : 21 instruments sur 34 atteignaient −1 dBFS ou plus,
pas seulement le marimba. Le pire : Classic marimba **+6,1 dBFS** sur un cluster, Phonia +5,6, Energy +4,8 sur
l'accord. Cause : l'égalisation de volume amène la note seule à −25 dB RMS et ne limitait que la crête de la note
la plus forte (−6 dBFS) ; dix attaques simultanées s'additionnent (presque en phase pour les maillets et les plucks).

**Correction** (`InstrumentLoader`, sans aucun nom d'instrument) : au chargement, `estimateLoudPlayingPeakDb` rend
brièvement, à partir des samples eux-mêmes, ce qu'un pianiste joue fort : accords à deux mains majeurs et mineurs
sur toutes les fondamentales de deux octaves, clusters de 10 touches partout dans le médium, arpèges de 16 notes
à la pédale (un toutes les 40 ms), 1,25 s chacun, à vélocité 127, par le key map (couches, round robins) avec
l'attaque minimale de l'enveloppe. Le gain de l'instrument est plafonné pour que ce pic estimé reste à −2 dBFS
(`LoadOptions::maxLoudPlayingPeakDb`). Validation : sur les gestes exacts des tests, le rendu du plugin ne dépasse
jamais l'estimation de plus de 0,1 dB (au plus 0,00 ; jusqu'à 0,43 dB sous elle avec des round robins) pour les 34
instruments, et ne change pas entre 44,1, 48 et 96 kHz (revue ci-dessus). Déterministe, 81 ms en moyenne par instrument (133 ms au plus),
aucune nouvelle valeur dans l'index : l'estimation lit les samples décodés (et, pour un sample streamé, la suite
de son fichier sur le thread de chargement), donc le format de `LibraryIndex.json` ne change pas et le résultat
est identique en RAM, en streaming (quel que soit le préchargement) et avec l'analyse en cache (testé).

Gestes mesurés : (a) accord de 10 notes à deux mains (celui de `FxTests`), (b) cluster C4–A4, (c) arpège de 16
notes, une toutes les 50 ms, pédale tenue, (d) une note seule (C4). Crêtes en dBFS, **en gras : −1 dBFS ou plus**.
« Volume apparié » = RMS d'attaque médiane des notes du médium après le gain (ce que l'égalisation règle).

| Instrument | Gain (dB) | Volume apparié (dB RMS) | (a) accord 10 notes | (b) cluster 10 touches | (c) arpège pédale 16 notes | (d) note seule | pire (a–c) avec effets |
|---|---|---|---|---|---|---|---|
| Keys/Classic Rhodes | −1,6 → −4,3 | −25,0 → −27,6 | −3,6 → −6,3 | −1,8 → −4,5 | −1,3 → −3,9 | −15,9 → −18,6 | **−0,7** → −3,5 |
| Keys/Duo | −4,6 → −9,1 | −25,0 → −29,6 | −1,9 → −6,5 | **1,2** → −3,3 | −3,0 → −7,5 | −13,1 → −17,6 | **1,2** → −3,3 |
| Keys/Energy | 8,7 → −0,1 | −25,3 → −34,0 | **4,8** → −3,9 | −3,6 → −12,4 | −2,4 → −11,1 | −19,2 → −28,0 | **4,8** → −3,9 |
| Keys/Good vibes | 1,7 → −1,4 | −25,0 → −28,1 | **0,5** → −2,7 | −4,3 → −7,4 | −3,8 → −7,0 | −16,7 → −19,8 | **0,5** → −2,7 |
| Keys/Guitaret | −0,1 → −4,1 | −25,0 → −29,0 | **−0,1** → −4,1 | −3,9 → −7,9 | **−0,2** → −4,2 | −16,1 → −20,1 | **0,5** → −3,5 |
| Keys/Lizard Keys | −1,7 → −4,7 | −29,0 → −32,0 | −3,9 → −6,9 | −7,8 → −10,9 | −2,0 → −5,0 | −21,7 → −24,7 | −2,1 → −5,0 |
| Keys/Motioned | 5,3 → 1,5 | −25,0 → −28,8 | −1,6 → −5,4 | −1,7 → −5,4 | −1,9 → −5,6 | −14,8 → −18,6 | −1,5 → −5,3 |
| Keys/Retrospective | −1,5 → −5,3 | −25,0 → −28,8 | −2,4 → −6,2 | **−0,0** → −3,8 | −3,8 → −7,6 | −17,1 → −20,9 | **−0,0** → −3,8 |
| Keys/Sky Rhodes | −1,4 → −2,1 | −25,0 → −25,7 | −4,1 → −4,8 | −3,8 → −4,5 | −2,4 → −3,1 | −19,2 → −19,9 | −2,4 → −3,2 |
| Keys/Steamy | −3,4 → −6,3 | −25,0 → −28,0 | −2,4 → −5,4 | −1,7 → −4,7 | −4,4 → −7,4 | −18,9 → −21,8 | −1,6 → −4,6 |
| Organ/Church | −2,3 → −4,4 | −25,0 → −27,1 | −3,2 → −5,3 | −2,0 → −4,1 | **−0,9** → −3,0 | −15,0 → −17,1 | **−1,0** → −3,0 |
| Organ/Organic | −7,2 → −9,1 | −25,0 → −26,9 | −3,2 → −5,1 | −2,0 → −3,9 | −1,3 → −3,3 | −13,7 → −15,6 | −1,4 → −3,2 |
| Organ/The Good One | −5,6 → −10,4 | −25,0 → −29,8 | −5,0 → −9,8 | −2,5 → −7,3 | **0,4** → −4,4 | −16,2 → −21,0 | **0,4** → −4,3 |
| Percusive/Celeste | −2,1 → −6,8 | −25,0 → −29,6 | −1,8 → −6,4 | −1,6 → −6,2 | **−0,6** → −5,3 | −12,3 → −17,0 | **−0,7** → −5,6 |
| Percusive/Celestial | 1,7 → −1,4 | −25,0 → −28,1 | −2,7 → −5,8 | **−1,0** → −4,1 | −1,1 → −4,2 | −13,2 → −16,3 | **−0,9** → −4,0 |
| Percusive/Clavinet | −3,9 → −8,5 | −25,0 → −29,6 | −1,3 → −6,0 | −1,5 → −6,1 | −2,1 → −6,7 | −15,1 → −19,7 | −1,3 → −6,0 |
| Percusive/Long Notes | −2,9 → −3,1 | −25,0 → −25,3 | −5,3 → −5,5 | −5,1 → −5,4 | −1,7 → −2,0 | −18,3 → −18,6 | −1,6 → −1,9 |
| Percusive/Old Marimba | −5,1 → −9,2 | −28,3 → −32,5 | −2,5 → −6,7 | **1,2** → −3,0 | −6,0 → −10,1 | −12,2 → −16,3 | **1,2** → −3,0 |
| Percusive/Uzi | 6,1 → 1,1 | −25,0 → −29,9 | **1,0** → −3,9 | **0,9** → −4,1 | **2,1** → −2,8 | −12,2 → −17,2 | **2,3** → −2,6 |
| Piano/Cinematic | −1,3 → −5,5 | −25,0 → −29,1 | −2,8 → −7,0 | **−0,7** → −4,8 | −3,2 → −7,4 | −15,5 → −19,7 | **−0,4** → −4,5 |
| Piano/Damped | 2,8 → −0,1 | −25,0 → −27,9 | −3,0 → −5,9 | −1,2 → −4,1 | −3,1 → −6,0 | −15,1 → −18,0 | −1,5 → −4,4 |
| Piano/Dreams | −2,5 → −6,4 | −25,0 → −28,9 | −4,4 → −8,4 | −3,1 → −7,0 | −1,9 → −5,8 | −15,8 → −19,7 | −1,8 → −5,6 |
| Piano/Eternal | −2,9 → −5,4 | −25,0 → −27,5 | −2,4 → −5,0 | −3,9 → −6,4 | **−0,9** → −3,4 | −13,9 → −16,4 | **−1,0** → −3,8 |
| Piano/Felt | 11,4 → 9,3 | −25,0 → −27,1 | −3,5 → −5,6 | −3,7 → −5,7 | −2,8 → −4,9 | −15,9 → −18,0 | −2,5 → −4,6 |
| Piano/Old School | −3,7 → −7,8 | −25,0 → −29,2 | **0,7** → −3,4 | −1,3 → −5,4 | −3,0 → −7,1 | −12,6 → −16,8 | **0,5** → −3,6 |
| Piano/Purify | 6,7 → 4,0 | −25,0 → −27,7 | −1,4 → −4,1 | **−0,8** → −3,4 | −3,5 → −6,2 | −14,4 → −17,1 | **−0,8** → −3,4 |
| Piano/Space | −7,2 → −8,1 | −25,0 → −25,9 | −3,2 → −4,0 | −3,8 → −4,7 | −4,8 → −5,7 | −16,7 → −17,5 | −3,2 → −4,0 |
| Piano/Undistingurshed | −4,4 → −6,1 | −25,0 → −26,7 | −4,7 → −6,4 | −2,2 → −3,9 | −3,5 → −5,2 | −16,1 → −17,7 | −2,5 → −4,2 |
| Plucks/Classic marimba | 0,5 → −10,7 | −25,0 → −36,2 | **3,9** → −7,3 | **6,1** → −5,1 | −3,2 → −14,3 | −12,4 → −23,6 | **6,1** → −5,1 |
| Plucks/Cliquer | −3,7 → −12,1 | −25,0 → −33,4 | **2,7** → −5,7 | **−1,0** → −9,4 | −2,7 → −11,1 | −10,7 → −19,1 | **2,7** → −5,7 |
| Plucks/Dirt | −10,2 → −11,7 | −25,0 → −26,5 | −1,8 → −3,2 | −3,9 → −5,4 | −4,4 → −5,9 | −19,8 → −21,3 | −1,8 → −3,2 |
| Plucks/Marimba | −4,8 → −10,8 | −25,0 → −31,0 | −1,8 → −7,8 | **2,5** → −3,6 | −2,8 → −8,8 | −11,2 → −17,2 | **2,5** → −3,6 |
| Plucks/Metal | −6,9 → −13,7 | −25,0 → −31,8 | **1,5** → −5,3 | **0,8** → −6,0 | −4,1 → −10,9 | −11,3 → −18,1 | **1,5** → −5,3 |
| Plucks/Phonia | −4,9 → −13,3 | −26,4 → −34,8 | **5,6** → −2,8 | **2,4** → −6,0 | −3,3 → −11,7 | −7,6 → −16,0 | **5,6** → −2,8 |

Après correction, la crête la plus haute de toute la bibliothèque est −1,9 dBFS (Long Notes, arpège avec effets).
Les effets légers ajoutent au plus +1,0 dB de crête (Felt, accord). Le limiteur de sortie n'agit dans aucun de ces
gestes (0 échantillon limité, testé).

**Prix de la correction : l'égalisation de volume.** Ne pas saturer sur 10 notes fortissimo coûte du niveau aux
34 instruments (le moins touché, Long Notes, 0,3 dB ; le cas « instrument qui a de la
marge » est testé sur un instrument synthétique, gain inchangé). Volume apparié : avant **−29,0 à −25,0 dB RMS**
(4,0 dB d'écart, médiane −25,0), après **−36,2 à −25,3 dB RMS** (10,9 dB d'écart, médiane −28,8, 80 % central dans
6,9 dB). Note seule C4 mesurée au rendu : avant −29,7 à −19,7 dB RMS (10,0 dB), après −38,4 à −22,8 (15,6 dB). Chaque
instrument plafonné est exactement à la limite de −2 dBFS : il est aussi fort qu'il peut l'être sans saturer. Les
instruments à forte crête paient le plus (Classic marimba −11,2 dB, Energy −8,8, Cliquer et Phonia −8,4). Réglage
unique si le propriétaire préfère un autre compromis : `maxLoudPlayingPeakDb` (−2 dBFS) ou les gestes estimés.

**Limiteur de sécurité en sortie** (`Engine/Effects/OutputLimiter.h`, tout à la fin, après le volume master) :
ajouté parce qu'il aide réellement dans les cas extrêmes et ne change rien au jeu normal. 20 notes fortissimo,
volume master +6 dB, effets allumés : sans lui, les 34 instruments dépassent 0 dBFS (+0,1 à +6,6 dBFS) ; avec lui,
jamais au-dessus de −0,3 dBFS (à l'ulp près depuis la revue ci-dessus). Latence 0 (un instrument ne doit pas retarder le clavier), gain stéréo lié, attaque
instantanée, retour exponentiel (0,15 s), aucune allocation ni verrou. Au repos il ne multiplie même pas :
**bit-exact** sous −0,3 dBFS (testé sur du bruit à −0,31 dBFS avec des blocs aléatoires, et sur les 34 instruments
réels : 0 échantillon limité). Limites assumées : sans anticipation, les quelques échantillons qui montent au-dessus
du plafond avant que le gain soit posé sont tenus au plafond ; crêtes inter-échantillons non mesurées (pas de
suréchantillonnage), d'où le plafond à −0,3 dBFS. Un défaut trouvé par les tests en l'écrivant : un retour calculé
comme `1 − (1 − g) × coef` en float se bloquait à quelques ulps sous 1 (plus jamais bit-exact) ; le gain est
maintenant gardé sous forme de réduction.

## Réglages par défaut du propriétaire (11 décembre 2026, branche worktree-wf_aef4541f-539-1)

`SwellKeysTests` : **708 / 708** synthétiques, **819 / 819** sur `Banque & preset`, **788 / 788** en `--quick`,
captures **19 / 19** (avant : 702 / 812). La capture principale (`main-library.png`) montre exactement les valeurs
du propriétaire sur chaque bouton (vérifiée à l'œil).

### Effets par défaut (réglages du propriétaire)

Demande du propriétaire (réglé à l'oreille dans FL Studio) : garder ses réglages de delay, de reverb et d'enveloppe
comme défauts ; la reverb légère était trop douce, il veut quelque chose de plus moderne, tous les presets dans le
même registre ; l'utilisateur baissera lui-même. Ils remplacent les « effets légers » (Reverb Hall 16 %, 1,8 s,
taille 55 % ; Delay 1/8D, mix 9 % ; courbe Exponentielle).

Valeurs (`params::defaults`) : Delay allumé, Ping-Pong, synchro 1/4 (484 ms à 124 BPM, testé ; 375 ms hors
synchro), mix 10 %, feedback 20 %, largeur 80 %, coupe-bas 250 Hz, coupe-haut 4,50 kHz ; Reverb allumée, Ambient, HQ,
mix 25 %, longueur 3,27 s, taille 70 %, pré-delay 15 ms, tone 60 %, damping 50 %, largeur 100 % ; Amp Envelope
attaque 0 ms, decay 2,00 s, sustain 100 %, release 450 ms, courbe **Linéaire** (avant : Exponentielle ; les autres
valeurs d'enveloppe et de jeu — vélocité 85 %, transposition 0, fine 0, bend 2, 128 voix — étaient déjà celles-là).
CPU des deux effets à ces valeurs : 78 à 80 µs par bloc de 512 à 48 kHz (0,73 à 0,75 % du temps réel ; avant 72 µs,
0,68 %), HQ gardé car < 1 %.

Mesure : accord de 4 notes vélocité 100 tenu 2 s, rendu avec les effets moins rendu sec (même instrument,
processeurs neufs) = ce que les effets ajoutent ; puis accord fortissimo de 10 notes pour la crête. Entre
parenthèses dans la 1re colonne : reverb seule / delay seul ; « avant » = effets légers précédents.

| Instrument | Ajout pendant la note | Ajout dans la 1 s après note-off (vs sec à ce moment) | Crête ff 10 notes sec → effets |
|---|---|---|---|
| Keys/Classic Rhodes (1er lancement) | −9,0 dB (−9,0 / −24,8) ; avant −14,8 | −16,6 dB (−2,5 dB) ; avant −28,9 | −3,6 → −3,0 dBFS |
| Piano/Cinematic (1er piano) | −8,8 dB (−8,9 / −21,4) ; avant −14,1 | −23,9 dB (+0,5 dB) ; avant −34,6 | −2,8 → −3,0 dBFS |
| Organ/Church | −10,2 dB (−10,3 / −20,8) ; avant −13,7 | −15,4 dB (−4,0 dB) ; avant −25,0 | −3,2 → −3,7 dBFS |
| Percusive/Celeste | −9,2 dB (−9,8 / −22,2) ; avant −13,7 | −32,7 dB (+11,5 dB) ; avant −46,3 | −1,8 → −1,9 dBFS |
| Plucks/Classic marimba | −9,6 dB (−9,8 / −23,2) ; avant −14,3 | −40,6 dB (+18,9 dB) ; avant −62,5 | **+3,9 → +3,9 dBFS** |
| Keys/Tone (synthétique) | −9,4 dB (−9,3 / −22,4) ; avant −14,1 | −18,5 dB (+29,4 dB) ; avant −29,2 | −3,2 → −3,1 dBFS |

Les dB sont des rapports d'énergie à l'énergie sèche de la note. L'espace ajouté monte d'environ 5 dB (−9 à −10 dB
au lieu de −14 dB), presque tout par la reverb ; l'instrument sec reste devant. Même registre partout : 1,4 dB
d'écart entre les instruments mesurés (testé : < 3 dB). La queue après note-off monte de 9,6 à 21,9 dB par rapport
aux effets légers (reverb plus longue et plus forte) : sur Rhodes et Organ elle reste à −16 / −15 dB de la note,
presque au niveau du son sec à ce moment (−2,5 / −4,0 dB) — c'est le registre demandé, pas un défaut caché.
Crête : les effets ajoutent au plus 0,6 dB (Rhodes, −3,6 → −3,0 dBFS, toujours sous −1 dBFS) ; avant 0,3 dB. Le
marimba sature **déjà à sec** sur 10 notes fortissimo (+3,9 dBFS) : niveau de l'instrument, pas des effets (défaut
signalé, non corrigé ici).

Critère testé (« registre par défaut ») : ajout pendant la note entre −13 et −4 dB (plus présent que l'ancien
réglage léger, sec toujours devant), queue après note-off sous −12 dB de la note, crête < −1 dBFS sur l'instrument du
premier lancement (sinon au plus +0,5 dB sur un sec déjà saturé), écart entre instruments < 3 dB.

Règles testées : preset d'instrument, `.skpreset` de bibliothèque sans ces valeurs, preset utilisateur antérieur aux
effets → effets et courbe Linéaire par défaut ; `.skpreset` avec sa section d'effets et sa courbe, preset utilisateur
aux effets réglés → exactement ses valeurs ; preset utilisateur enregistré effets éteints → reste éteint (Reset
aussi) ; nouvelle instance → toutes les valeurs du propriétaire (valeur et texte affiché) ; pas « EDITED » juste
après chargement, Reset Preset revient aux valeurs du propriétaire ; projet avec effets → exact ; projet sans
`rev*` / `dly*` (v2 et v1) → effets éteints, courbe Exponentielle gardée, pas « EDITED », Reset garde les deux.
Courbe des anciens projets : chaque état enregistré contient tous les paramètres (`envCurve` existe depuis 0.1.0),
donc un ancien projet garde sa courbe telle qu'enregistrée ; l'instantané d'un projet v1 (qui n'en a pas) prend
l'ancien défaut Exponentiel (`params::legacyDefaults`), pour ne pas paraître « EDITED » ni être changé par Reset ;
un état sans `envCurve` (aucune version n'en écrit) restaure Exponentielle (testé).

## Illustrations + effets légers par défaut (11 décembre 2026, commit 324c0c4)

Validation finale sur main : `SwellKeysTests` **702 / 702** synthétiques, **812 / 812** sur `Banque & preset` ;
auval AU VALIDATION SUCCEEDED ; pluginval sévérité 10 SUCCESS en VST3 et en AU installés ; `SwellKeysHostTest`
**24 / 24**. Relecture des deux nouveautés : 4 défauts confirmés et corrigés avec tests (image illisible relue à
chaque affichage, images préparées sans l'échelle de l'écran, cache d'images trop petit, ancien projet vu « EDITED »).
Illustrations : 9 JPEG intégrés (1,8 Mo), une image par catégorie et 4 instruments avec la leur ; dossier
`~/Music/Swell Audio/Swell Keys/Illustrations/` pour en ajouter sans recompiler.

### Effets légers (remplacés)

Demande du propriétaire : Reverb et Delay allumés, en léger, sur tous les presets cliqués (sinon le son est plat et
sec). `SwellKeysTests` : **648 / 648** synthétiques, **756 / 756** sur `Banque & preset` (726 / 726 en `--quick`).

Valeurs (`params::defaults`) : Reverb Hall, HQ, mix 16 %, longueur 1,8 s, pré-delay 15 ms, taille 55 %, tone 60 %,
damping 50 %, largeur 100 % ; Delay synchro 1/8D, feedback 20 %, mix 9 %, coupe-bas 250 Hz, coupe-haut 4,5 kHz,
Ping-Pong, largeur 80 %. CPU des deux effets à ces valeurs : 72 µs par bloc de 512 à 48 kHz (0,68 % du temps réel,
HQ gardé car < 1 %).

Mesure « léger » : accord de 4 notes vélocité 100 tenu 2 s, rendu avec les effets moins rendu sec (même instrument,
processeurs neufs) = ce que les effets ajoutent ; puis accord fortissimo de 10 notes pour la crête.

| Instrument | Ajout pendant la note (reverb seule / delay seul) | Ajout dans la 1 s après note-off (vs sec à ce moment) | Crête ff 10 notes sec → effets |
|---|---|---|---|
| Keys/Classic Rhodes (1er lancement) | −14,8 dB (−15,0 / −25,6) | −28,9 dB (−7,0 dB) | −6,3 → −6,4 dBFS |
| Piano/Cinematic (1er piano) | −14,1 dB (−14,5 / −22,2) | −34,6 dB (−3,1 dB) | −7,0 → −6,9 dBFS |
| Organ/Church | −13,7 dB (−14,4 / −21,4) | −25,0 dB (−5,1 dB) | −5,3 → −5,0 dBFS |
| Percusive/Celeste | −13,7 dB (−14,8 / −23,1) | −46,3 dB (+3,7 dB) | −6,4 → −6,4 dBFS |
| Plucks/Classic marimba | −14,3 dB (−14,5 / −24,1) | −62,5 dB (+1,7 dB) | −7,3 → −7,3 dBFS |
| Keys/Tone (synthétique) | −14,1 dB (−14,5 / −23,1) | −29,2 dB | −5,1 → −5,1 dBFS |

Les dB sont des rapports d'énergie à l'énergie sèche de la note. L'espace s'entend (environ −14 dB) sans couvrir
l'instrument ; après note-off la queue reste à −25 dB ou moins de la note. Les effets n'ajoutent jamais plus de
0,3 dB de crête. Crêtes de la dernière colonne mesurées après la correction des niveaux (section précédente) :
le marimba, qui saturait déjà à sec (+3,9 dBFS), est maintenant à −7,3 dBFS.

Règles testées : preset d'instrument, `.skpreset` de bibliothèque sans effets, preset utilisateur antérieur aux effets
→ effets légers ; `.skpreset` avec sa section d'effets et preset utilisateur aux effets réglés → exactement ses
valeurs ; preset utilisateur enregistré effets éteints → reste éteint (Reset aussi) ; nouvelle instance → effets
légers ; pas « EDITED » juste après chargement, Reset Preset revient aux effets légers ; projet avec effets → exact ;
projet sans `rev*` / `dly*` (v2 et v1) → effets éteints, pas « EDITED », Reset les laisse éteints.

Les effets légers de cette validation (Reverb Hall 16 %, 1,8 s ; Delay 1/8D, mix 9 %) sont remplacés par les
réglages du propriétaire : mesures et règles dans « Effets par défaut (réglages du propriétaire) » ci-dessus.

## Phase 3 + Delay/Reverb (11 décembre 2026, version 0.2.0, commit 8cc4112)

Mesures sur cette machine (MacBook Pro M4 Pro, macOS 27.2). Journaux : `Tests/out/final-*.txt` (non versionnés).

| Vérification | Résultat |
|---|---|
| `SwellKeysTests` synthétiques (sans bibliothèque) | **627 / 627** |
| `SwellKeysTests` complet sur `Banque & preset` (34 instruments, 2 448 samples, 34 presets) | **730 / 730** |
| Build Debug AddressSanitizer + UBSan, synthétique | 626 / 627, aucune erreur sanitizer (l'échec est le budget CPU, normal en Debug+ASan) |
| `auval -v aumu Skys Swel` | AU VALIDATION SUCCEEDED |
| pluginval, sévérité 10, VST3 installé | SUCCESS |
| pluginval, sévérité 10, AU installé | SUCCESS (1 avertissement « Current program is -1 », pas un échec) |
| `SwellKeysHostTest` (VST3 + AU installés) | **24 / 24** |

Phase 3 couverte : presets d'instrument, de bibliothèque et utilisateur (Save, Save As, Rename, Delete vers la
Corbeille, Import, Reset, EDITED), favoris, récents, tags, recherche sans accents ni casse, filtres, compteur réel,
aléatoire, précédent/suivant ; état DAW v2 et migration v1 ; plusieurs bibliothèques (Import, Remove, Relocate,
Rescan), samples manquants signalés et oubliés ; cache LRU ; streaming disque (sortie identique bit à bit à la RAM,
0 sous-alimentation avec des buffers de 8 192 à +25 demi-tons) ; navigateur et page Library & Settings.

Delay/Reverb couverts : effet éteint = signal sec identique bit à bit ; RT60 de la reverb à ±25 % de Length
(bande 1 kHz) ; 5 algorithmes mesurablement différents ; pré-delay à l'échantillon près ; premier écho à 0,5 ms près
(ms et synchro 1/4, 1/8D, 1/8T à 90 et 120 BPM) ; ping-pong ; filtres dans la boucle ; feedback max 60 s stable ;
allumage/extinction sans clic ; automation aléatoire finie ; 44,1 à 192 kHz ; état et presets. CPU par bloc de 512 à
48 kHz : delay 8,8 µs, reverb 33 µs, reverb HQ 64 µs, les deux 73 µs (0,68 % du temps réel), 0 quand ils sont éteints.

### Défauts trouvés par les relectures et corrigés

Relecture de la phase 3 (5 relecteurs, chaque défaut vérifié par 2 sceptiques) : 13 défauts confirmés, tous
corrigés avec un test de régression (commit 6b5899d). Parmi eux : coupures en streaming avec de grands buffers et un
pitch élevé (anneau doublé à 65 536 trames, 128 Mo alloués seulement si un instrument est streamé) ; preset par
défaut appliqué par-dessus un projet restauré ; clé d'un preset dupliqué passée à la copie (Save écrasait la copie) ;
presets d'une bibliothèque importée qui chargeaient l'instrument d'une autre ; index de bibliothèque écrasé par un
second DAW (corrige le défaut connu de la phase 2) ; dialogue d'une instance qui bloquait les autres fenêtres ;
Suivant dans Recent qui alternait entre deux presets ; queue de release coupée au bounce.

Relecture des effets (3 relecteurs + enquête ASan) : 4 défauts confirmés, corrigés avec tests (commit 8cc4112) :
saut de pré-delay qui jouait l'entrée à l'envers (vitesse maintenant limitée) ; glissement du temps de delay qui
s'arrêtait jusqu'à 2,5 ms à côté de la cible (calcul en double) ; changement d'algorithme ou HQ pendant le silence
qui perdait l'attaque de la note suivante ; tests de streaming qui plantaient si la bibliothèque disparaissait
(dossiers temporaires maintenant uniques par processus).

Limites connues : la fenêtre de tags (CallOutBox) bloque toutes les fenêtres tant qu'elle est ouverte ; la queue
annoncée au DAW n'inclut pas un pitch bend vers le bas ; le silence sous licence verrouillée avec effets n'a pas de
test automatique (le code sort avant les effets) ; le son des effets n'a été jugé que par mesures, pas à l'oreille.

## Phases 1–2 (11 décembre 2026, version 0.1.0)

Tous les chiffres ci-dessous sont des mesures sur cette machine (MacBook Pro M4 Pro, macOS 27.2), version 0.1.0.
Les journaux complets sont dans `Tests/out/` (non versionné).

## Résultats

| Vérification | Résultat |
|---|---|
| `SwellKeysTests` synthétiques (sans bibliothèque) | **61 / 61** |
| `SwellKeysTests` complet sur `Banque & preset` (34 instruments, 2 448 samples) | **124 / 124** |
| Build Debug AddressSanitizer + UBSan, mode `--quick` sur la vraie bibliothèque | **104 / 104**, aucune erreur sanitizer |
| `auval -v aumu Skys Swel` | AU VALIDATION SUCCEEDED |
| pluginval, sévérité 10, VST3 installé | SUCCESS |
| pluginval, sévérité 10, AU installé | SUCCESS |
| `SwellKeysHostTest` (VST3 + AU installés, chargés comme dans un DAW) | **24 / 24** |
| `SwellKeysRender` : phrase jouée sur chacun des 34 instruments | 34 WAV, crêtes −3,3 à −13,8 dBFS |

Ce qui est couvert : scan sans nom codé en dur, cache d'index (rescan 109 ms contre 2,5 s à froid), dossier ajouté,
fichiers `._*` ignorés, fichier manquant, bibliothèque déplacée, chargement des 34 instruments (≤ 97 Mo, ≤ 394 ms
chacun), égalisation de volume (−25,9 à −24,0 dB RMS), accords à 44,1 / 48 / 88,2 / 96 / 192 kHz avec des blocs de
32 à 1 024 échantillons, attaque sous 4 ms (silence de début sauté), marge (accord de 10 notes vélocité 127 :
−2,8 dBFS), changement d'instrument sans clic, changements rapides, CC64, pitch bend, automation, état sauvegardé /
restauré, instrument manquant dans un projet.

## Défauts trouvés par la revue de code et corrigés

Une revue indépendante (6 relecteurs : temps réel/threads, DSP/voix, bibliothèque/état) a confirmé 25 défauts. Ils
sont corrigés et chacun de ceux qui se testent hors DAW a maintenant un test de régression (section
« Regressions from the code review » des tests).

Temps réel / threads
- Instruments en attente de libération perdus quand une instance se ferme → la file est vidée par le destructeur du client.
- Le scan tenait le verrou du cache pendant toute sa durée et l'interface le prenait à chaque rafraîchissement
  (gel possible de l'UI sur un disque lent) → verrou d'index séparé, taille du cache lue sans verrou.
- Instrument par défaut choisi dans le constructeur, avant la restauration du projet ; le rendu hors ligne pouvait
  partir avec ce mauvais instrument → choix différé sur le thread principal, attente hors ligne de la dernière demande.
- Indicateur « chargement » qui pouvait s'effacer pour une demande plus récente → mis à jour sous le même verrou.
- Lecture de l'état « index modifié » sans verrou → lu sous le verrou d'index.

DSP / voix
- **Grave** : `killSlot` appelé à chaque bloc relançait le fondu ; avec des sons bouclés, les voix ne s'éteignaient
  jamais et le nouvel instrument ne pouvait pas se charger → arrêt idempotent.
- Zones de release sans vélocité limitées à la couche la plus basse → plage 1–127, couches de release indépendantes.
- Release triggers perdus sous la pédale de sustain → déclenchés au relâchement de la pédale.
- Boucle très courte jouée très aiguë : la position pouvait sortir de la boucle → repli par `fmod`.
- Volume maître à −∞ au démarrage → NaN du lisseur multiplicatif → plancher à 0,0001, contrôle NaN par échantillon.
- Release trigger calculé avec l'instrument et la transposition du moment du note-off → valeurs mémorisées au note-on.
- Baisser la polyphonie n'enlevait qu'une voix par nouvelle note → la limite est appliquée entièrement.
- Interpolation Hermite : point précédent mal pris juste après le raccord de boucle → corrigé.

Bibliothèque / état
- Index JSON corrompu ou modifié à la main → plantage possible → entrées invalides ignorées.
- Chunks `smpl` / `MARK` à taille aberrante → allocation énorme ou lecture de mémoire non initialisée → tampons bornés et
  remis à zéro, lectures vérifiées, `MARK` limité à 64 Ko.
- Écriture des réglages et de l'index non atomique → nom temporaire unique + remplacement atomique.
- Octaves négatives (`A-1`) jamais reconnues → reconnues (un tiret suivi de deux chiffres reste un séparateur).
- Instrument manquant choisi après un instrument chargé : l'ancien son continuait → silence + erreur affichée.
- RF64 : lecture arrêtée au chunk `data` → taille lue dans `ds64`, chunks suivants lus.
- Chemins relatifs découpés avec le séparateur du système (problème Windows) → découpe sur `/`.
- Liens symboliques en boucle suivis indéfiniment par le scan → `FollowSymlinks::noCycles`.
- Boucles ping-pong lues comme des boucles avant → désactivées tant que le mode n'est pas implémenté.

Défaut connu non corrigé (faible) : deux DAW ouverts en même temps qui modifient chacun une correction manuelle de
note racine peuvent s'écraser mutuellement dans `LibraryIndex.json` (le dernier qui enregistre gagne ; le fichier
reste toujours valide). Aucune interface ne permet encore ces corrections.

## Non vérifié

- Écoute humaine des 34 instruments (les rendus sont dans `Tests/out/renders/`), en particulier les samples signalés
  dans `MAPPING_REPORT.md` (sons inharmoniques où le détecteur de hauteur hésite).
- Tests dans FL Studio, Logic, Ableton : seuls pluginval, auval et l'hôte de test ont chargé les plugins.
- Lecture avec une vraie licence : deux clés `swell-keys` existent sur swell-audio.fr (activation testée sur le serveur,
  pas encore dans un DAW) ; il n'y a pas encore de produit en boutique. Les tests utilisent le déverrouillage de test.
- Windows, Universal Binary, signature et notarisation : non faits.
