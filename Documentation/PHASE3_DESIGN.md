# Swell Keys — Phase 3 : bibliothèque complète (conception)

Phase 3 du brief : scanner, indexer, gestionnaire de presets, chargement de tous les dossiers détectés, samples
manquants, cache, streaming lorsque nécessaire. Le navigateur du brief (§6) y ajoute recherche, favoris, récents,
tri, filtres catégorie / tags, nombre réel de presets, preset aléatoire, Save / Save As / Reset, presets
utilisateur, Import / Rescan / Relocate Library.

Règles qui ne changent pas : rien n'est écrit, renommé ou déplacé dans la bibliothèque ; aucun nom de catégorie,
d'instrument ni nombre de presets n'est codé en dur ; pas d'accès disque, d'allocation ni de verrou bloquant dans le
thread audio ; aucune fonction affichée sans être réellement implémentée.

## 1. Identifiants

| Objet | Identifiant | Exemple |
|---|---|---|
| Instrument de la bibliothèque principale | chemin relatif du dossier | `Keys/Classic Rhodes` |
| Instrument d'une bibliothèque importée (label `L`) | `+L/` + chemin relatif | `+My Bank/Keys/Wurli` |
| Preset d'instrument (un par instrument, réglages par défaut) | `inst:` + id instrument | `inst:Keys/Classic Rhodes` |
| Preset livré dans une bibliothèque (fichier `.skpreset` lu, jamais modifié) | `lib:` + id de la racine (`""` ou `+L`) + `/` + chemin relatif du fichier | `lib:/Keys/Classic Rhodes/Soft.skpreset` |
| Preset utilisateur | `user:` + UUID stocké dans le fichier | `user:3f2a…` |

Le label d'une bibliothèque importée est fixé à l'import (nom du dossier, rendu unique) et gardé si on la déplace
(Relocate) : les ids restent valides.

## 2. Format de preset (`.skpreset`, JSON versionné)

```json
{
  "format": "swellkeys.preset",
  "formatVersion": 1,
  "id": "uuid",
  "name": "Soft Rhodes",
  "author": "",
  "category": "Keys",
  "description": "",
  "illustration": "",
  "tags": ["soft", "ballad"],
  "instrument": { "id": "Keys/Classic Rhodes", "folder": "Keys/Classic Rhodes" },
  "mapping": [ { "path": "Keys/Classic Rhodes/C5.wav", "root": 60, "velocity": -1, "roundRobin": -1, "release": false } ],
  "parameters": { "attack": 0.004, "release": 0.6 },
  "createdAt": "ISO-8601", "modifiedAt": "ISO-8601",
  "generator": "Swell Keys 0.2.0"
}
```

- `parameters` : id de paramètre → valeur réelle (pas normalisée). Un paramètre absent prend sa valeur par défaut ;
  un id inconnu est ignoré (preset d'une version plus récente).
- `mapping` : instantané des samples (chemins relatifs à la racine, portables), sert à signaler les samples manquants
  au chargement. Les samples ne sont jamais copiés.
- Les effets Delay et Reverb sont des paramètres comme les autres (ids `dly*` / `rev*`, indice de version 2) : ils
  sont dans `parameters`. Un preset qui ne les contient pas (instrument, bibliothèque, ancien preset utilisateur) les
  remet à leur valeur par défaut, c'est-à-dire **allumés, aux réglages du propriétaire** (`params::defaults` dans
  `Source/Parameters/Parameters.h` : Reverb Ambient HQ 25 %, 3,27 s, pré-delay 15 ms, taille 70 %, tone 60 %, damping
  50 %, largeur 100 % ; Delay synchro 1/4, feedback 20 %, mix 10 %, coupe-bas 250 Hz, coupe-haut 4,5 kHz, Ping-Pong,
  largeur 80 %). De même pour l'enveloppe (attaque 0 ms, decay 2 s, sustain 100 %, release 450 ms, courbe
  **Linéaire** ; Exponentielle jusqu'à ces réglages). Ces valeurs font partie du preset : juste après le chargement il n'est pas « EDITED » et Reset
  Preset y revient. Un preset qui stocke ses effets garde exactement ses valeurs (éteints compris). Les sections de
  Reverse et de modulation n'existent pas encore (phases 5 et 7) : elles ne sont pas écrites.
- Projet DAW : un état qui contient les `rev*` / `dly*` les restaure tels quels. Un projet enregistré avant les effets
  (aucun `revOn` / `dlyOn` dans l'état, v1 ou v2) les restaure **éteints** (`setStateInformation`), pour qu'un mix
  existant ne change pas de son ; les valeurs du preset mémorisées pour « EDITED » / Reset les notent éteints aussi
  (ce que le preset appliquait alors). Recliquer le preset donne les effets par défaut.
- Courbe d'enveloppe : tout état enregistré contient tous les paramètres (`envCurve` existe depuis 0.1.0), donc un
  projet garde sa courbe. `params::legacyDefaults` donne l'ancien défaut (Exponentielle) à ce qui ne la contient pas :
  l'instantané d'un projet v1 (les valeurs que son preset d'instrument appliquait alors), un instantané ou un état
  sans `envCurve` (aucune version n'en écrit ; garde-fou).
  Toute section inconnue lue dans un fichier est conservée telle quelle au ré-enregistrement.
- Migration : `formatVersion` absent ou 0 → lu comme 1 ; version supérieure → lu au mieux, jamais écrasé sans
  Save As.

## 3. Données utilisateur

- Presets utilisateur : `~/Music/Swell Audio/Swell Keys/User Presets/*.skpreset` (dossier visible, sauvegardable).
- `UserData.json` dans le dossier de support : favoris, récents (30 max, le plus récent d'abord), tags
  utilisateur par preset. Écriture atomique ; relu avant chaque modification pour ne pas écraser les changements
  d'une autre instance ou d'un autre DAW.
- `Settings.json` : `libraryRoot`, `extraLibraryRoots` (`[{ "path", "label" }]`), `cacheBudgetMB`,
  `streamingMode` (`off` / `auto` / `always`), `preloadFrames`.

## 4. Bibliothèques multiples et fichiers manquants

- Import Library ajoute un dossier (racine supplémentaire) ; Remove le retire de la liste (aucun fichier touché).
- Relocate fonctionne pour chaque racine. Une racine absente (disque débranché) reste listée comme indisponible.
- Chaque racine a son index (`LibraryIndex.json` pour la principale, `LibraryIndex-<hash>.json` pour les autres).
- Samples manquants : fichiers présents au scan précédent (index) mais absents du disque. Ils sont listés par
  instrument et au niveau de la bibliothèque. Un instrument dont il manque des samples se charge quand même avec les
  autres.
- Les catégories du même nom de dossier se fusionnent entre racines.

## 5. Streaming disque

- `LoadOptions::streaming` : `off` (tout en RAM), `automatic` (stream si la taille décodée de l'instrument dépasse
  `streamAboveBytes`), `always`. `preloadFrames` : images gardées en RAM à partir du début de lecture.
- Un `DiskStreamer` par processus (thread de lecture), avec un nombre fixe de canaux alloués d'avance. Une voix
  prend un canal sans verrou, le thread lit la suite du fichier en avance dans un tampon circulaire.
- Si les données n'arrivent pas à temps en temps réel : la voix se coupe proprement en fondu et le compteur
  d'underruns augmente (affiché tel quel). En rendu hors ligne, le thread audio attend les données.
- Un emplacement d'instrument n'est retiré que lorsqu'aucune voix ni aucun canal de streaming ne l'utilise.
- Les samples bouclés restent entièrement en RAM.
- Mesure actuelle : la bibliothèque fait 2,2 Go décodés, environ 65 Mo par instrument, sur une machine de 24 Go.
  Le mode automatique ne streame donc rien aujourd'hui. Le streaming est validé en mode `always` par des rendus
  comparés au mode RAM.

## 6. Répartition des fichiers (implémentation en parallèle)

| Chantier | Fichiers |
|---|---|
| Presets | `Source/Library/PresetManager/*`, `Tests/PresetTests.cpp` |
| Bibliothèque | `Source/Library/LibraryScanner/*`, `Source/Library/LibraryIndexer/*`, `Source/Library/LibraryService.*`, `Source/Library/Metadata/*`, `Source/Utilities/AppPaths.*`, `Tests/LibraryTests.cpp` |
| Streaming | `Source/Engine/**`, `Tests/StreamingTests.cpp` |
| Intégration (après) | `Source/PluginProcessor.*`, `Source/PluginEditor.*`, `Source/UI/**`, `Tests/EngineTests.cpp` |

## 7. Intégration (processeur, interface)

- `SwellKeysProcessor` tient le `PresetManager` partagé (`juce::SharedResourcePointer`). À chaque changement de
  bibliothèque, la première instance qui voit le nouveau modèle le lui donne (`setLibraryModel`, ignoré si c'est déjà
  le même pointeur). Thread de messages uniquement ; `setStateInformation` (tout thread) ne l'utilise pas.
- `loadPreset (clé)` : lit le preset, règle **chaque** paramètre (valeur du preset, sinon défaut) avec
  `beginChangeGesture` / `setValueNotifyingHost` / `endChangeGesture` (un paramètre déjà à la bonne valeur n'est pas
  renvoyé à l'hôte), sélectionne l'instrument, garde clé, nom et un instantané des valeurs appliquées, ajoute la clé
  aux récents. Instrument absent : silence (chemin « instrument manquant » existant) et `getLoadError()` =
  « Instrument not found: <id> — Relocate or import the library that contains it. ».
- `isPresetModified()` compare chaque paramètre à l'instantané (tolérance 1e-4 en valeur normalisée),
  `resetPreset()` le ré-applique, `saveUserPreset (nom, tags, asNew)` écrit instrument + tous les paramètres +
  instantané du mapping + catégorie (Save sur un preset non utilisateur = Save As).
- Premier lancement sans état : premier preset de la vue Library dans l'ordre de navigation (non ajouté aux récents).
- `processBlock` appelle `voices.setNonRealtime (isNonRealtime())` : en rendu hors ligne, les voix streamées attendent
  les données au lieu de se couper (rendu identique au rendu RAM, vérifié à 1e-6 près).
- État v2 (`kStateFormatVersion = 2`) : paramètres APVTS, `instrumentId`, `presetKey`, `presetName`,
  `presetSnapshot` (JSON id → valeur réelle). À la restauration, les paramètres viennent du projet, jamais du preset.
  Migration v1 : `presetKey = "inst:" + instrumentId`, nom = nom affiché de l'instrument (ou l'id, corrigé après le
  scan), instantané = valeurs par défaut de 0.1 / 0.2 (défauts actuels, courbe Exponentielle, effets éteints). Version future : les champs connus sont lus.
- Interface : barre de preset (nom, marque « EDITED », catégorie, précédent / suivant dans l'ordre affiché par le
  navigateur, aléatoire sur le filtre courant, favori, menu Save), navigateur (`UI/Components/BrowserPanel`), page
  Library & Settings en surimpression (`UI/Components/LibraryPage`), fenêtres de saisie et de confirmation
  asynchrones ajoutées dans l'éditeur (`UI/Components/Dialogs`, `enterModalState`, jamais `runModalLoop`).
- Les messages d'erreur de `AppPaths` / `LibraryService` sont en anglais, comme le reste de l'interface.
