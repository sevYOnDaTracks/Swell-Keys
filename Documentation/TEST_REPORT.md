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

## Illustrations + effets légers par défaut (11 décembre 2026, commit 324c0c4)

Validation finale sur main : `SwellKeysTests` **702 / 702** synthétiques, **812 / 812** sur `Banque & preset` ;
auval AU VALIDATION SUCCEEDED ; pluginval sévérité 10 SUCCESS en VST3 et en AU installés ; `SwellKeysHostTest`
**24 / 24**. Relecture des deux nouveautés : 4 défauts confirmés et corrigés avec tests (image illisible relue à
chaque affichage, images préparées sans l'échelle de l'écran, cache d'images trop petit, ancien projet vu « EDITED »).
Illustrations : 9 JPEG intégrés (1,8 Mo), une image par catégorie et 4 instruments avec la leur ; dossier
`~/Music/Swell Audio/Swell Keys/Illustrations/` pour en ajouter sans recompiler.

### Effets légers par défaut

Demande du propriétaire : Reverb et Delay allumés, en léger, sur tous les presets cliqués (sinon le son est plat et
sec). `SwellKeysTests` : **648 / 648** synthétiques, **756 / 756** sur `Banque & preset` (726 / 726 en `--quick`).

Valeurs (`params::defaults`) : Reverb Hall, HQ, mix 16 %, longueur 1,8 s, pré-delay 15 ms, taille 55 %, tone 60 %,
damping 50 %, largeur 100 % ; Delay synchro 1/8D, feedback 20 %, mix 9 %, coupe-bas 250 Hz, coupe-haut 4,5 kHz,
Ping-Pong, largeur 80 %. CPU des deux effets à ces valeurs : 72 µs par bloc de 512 à 48 kHz (0,68 % du temps réel,
HQ gardé car < 1 %).

Mesure « léger » : accord de 4 notes vélocité 100 tenu 2 s, rendu avec les effets moins rendu sec (même instrument,
processeurs neufs) = ce que les effets ajoutent ; puis accord fortissimo de 10 notes pour le crête.

| Instrument | Ajout pendant la note (reverb seule / delay seul) | Ajout dans la 1 s après note-off (vs sec à ce moment) | Crête ff 10 notes sec → effets |
|---|---|---|---|
| Keys/Classic Rhodes (1er lancement) | −14,8 dB (−15,0 / −25,6) | −28,9 dB (−7,0 dB) | −3,6 → −3,8 dBFS |
| Piano/Cinematic (1er piano) | −14,1 dB (−14,5 / −22,2) | −34,6 dB (−3,1 dB) | −2,8 → −2,8 dBFS |
| Organ/Church | −13,7 dB (−14,4 / −21,4) | −25,0 dB (−5,1 dB) | −3,2 → −2,9 dBFS |
| Percusive/Celeste | −13,7 dB (−14,8 / −23,1) | −46,3 dB (+3,7 dB) | −1,8 → −1,7 dBFS |
| Plucks/Classic marimba | −14,3 dB (−14,5 / −24,1) | −62,5 dB (+1,7 dB) | **+3,9 → +3,9 dBFS** |
| Keys/Tone (synthétique) | −14,1 dB (−14,5 / −23,1) | −29,2 dB | −3,2 → −3,2 dBFS |

Les dB sont des rapports d'énergie à l'énergie sèche de la note. L'espace s'entend (environ −14 dB) sans couvrir
l'instrument ; après note-off la queue reste à −25 dB ou moins de la note. Les effets n'ajoutent jamais plus de
0,3 dB de crête. Le marimba sature **déjà à sec** sur 10 notes fortissimo (+3,9 dBFS) : c'est le niveau de
l'instrument, pas des effets (défaut signalé, non corrigé ici).

Règles testées : preset d'instrument, `.skpreset` de bibliothèque sans effets, preset utilisateur antérieur aux effets
→ effets légers ; `.skpreset` avec sa section d'effets et preset utilisateur aux effets réglés → exactement ses
valeurs ; preset utilisateur enregistré effets éteints → reste éteint (Reset aussi) ; nouvelle instance → effets
légers ; pas « EDITED » juste après chargement, Reset Preset revient aux effets légers ; projet avec effets → exact ;
projet sans `rev*` / `dly*` (v2 et v1) → effets éteints, pas « EDITED », Reset les laisse éteints.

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
