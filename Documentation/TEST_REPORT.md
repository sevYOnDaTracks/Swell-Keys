# Swell Keys — rapport de tests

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
