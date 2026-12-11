# Swell Keys — rapport de tests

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
