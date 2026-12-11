# Swell Keys — rapport de tests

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
