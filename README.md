# Swell Keys — Premium Keyboard Collection (Swell Audio)

Instrument virtuel multisample (JUCE 8, C++17) : VST3, Audio Unit et application Standalone, macOS Apple Silicon
(Windows VST3 et Universal Binary prévus par le CMake).

**État : phase 3 terminée** — moteur multisample jouable sur les 34 instruments réels, gestionnaire de presets
complet (recherche, favoris, récents, tags, presets utilisateur), bibliothèques multiples, cache et streaming disque,
page Library & Settings, clavier 88 touches, ADSR, licence Swell, illustrations, et les deux premiers effets (Delay et
Reverb, dans le rack d'effets horizontal de la page principale). Le Reverse de la phase 5 a été retiré à la demande du
propriétaire (voir « Rack d'effets »). Les autres effets, le mode SWELL et la page MIDI viennent dans les phases
suivantes (voir « Feuille de route »). Rien n'est simulé : chaque contrôle visible agit.

## Compiler, tester, installer

```sh
Tools/build.sh "/Volumes/SSD 2/Swell Keys Motion/Banque & preset"   # build Release + tests hors ligne
Tools/install.sh                                                   # ~/Library/Audio/Plug-Ins (VST3 + AU) + auval
Tools/uninstall.sh [--all]                                         # --all : réglages, index et licence aussi
```

Autres outils (dans `build/…_artefacts/Release/`) :

- `SwellKeysTests <bibliothèque> [--quick] [--report fichier.md]` — tests du moteur (synthétiques + vraie bibliothèque).
  `--level-only` : seulement les niveaux de sortie (tableau par instrument : volume apparié, accords, clusters,
  arpèges, glissando, réduction du limiteur, crête vraie, contrôle de distorsion).
- `SwellKeysTests <bibliothèque> --screenshots Tests/out/screenshots` — captures PNG 1440×810 de l'interface (vue
  principale, favoris, recherche, Library & Settings, fenêtre Save As, `art-*.png` : chaque illustration dans le
  bandeau et les vignettes du navigateur) avec la vraie bibliothèque ; presets et
  réglages dans des dossiers temporaires.
- `SwellKeysHostTest <Swell Keys.vst3> [<Swell Keys.component>]` — charge le VST3 et l'AU installés comme un DAW.
- `SwellKeysRender <bibliothèque> <dossier> [filtre] [fréquence]` — joue une phrase sur chaque instrument (WAV 24 bits) + capture de l'interface.
- Sanitizers : `cmake -B build-asan -DSWELL_SANITIZE=address` (ou `undefined`).

Résultats mesurés et défauts corrigés : `Documentation/TEST_REPORT.md`.

## Presets

- Barre du haut : preset actif (point + « EDITED » quand un réglage diffère du preset), catégorie, précédent /
  suivant / aléatoire (dans la liste filtrée du navigateur, dans l'ordre affiché), étoile favori, menu **SAVE** :
  Save (presets utilisateur), Save As…, Reset Preset, Edit Tags…, Import Preset File…, Show User Presets Folder.
- Navigateur : vues Library / Favourites / Recent / User, recherche instantanée (sans accents ni casse), filtre de
  catégorie, filtre de tags (sélection multiple), nombre réel de presets, étoile par ligne (un clic sur l'étoile
  ne charge pas), presets d'instruments absents grisés. Clic droit : favori, Edit Tags…, et pour un preset
  utilisateur Rename…, Delete… (corbeille), Show in Finder.
- Un preset par instrument (`inst:`), les `.skpreset` livrés dans les bibliothèques (`lib:`, jamais modifiés) et les
  presets utilisateur (`user:`) dans `~/Music/Swell Audio/Swell Keys/User Presets/`. Favoris, récents et tags dans
  `UserData.json` (dossier de support), partagés par toutes les instances.
- Charger un preset règle **tous** les paramètres (valeur du preset, sinon valeur par défaut) comme des gestes
  d'automation. Un preset dont l'instrument manque applique ses réglages, reste muet et l'affiche.
- Réglages par défaut = ceux du propriétaire, réglés à l'oreille (« moderne, tous les presets dans le même registre ;
  l'utilisateur baissera lui-même ») : tout preset qui ne stocke pas ses propres valeurs (presets d'instrument,
  `.skpreset` de bibliothèque sans ces valeurs, anciens presets utilisateur) et toute nouvelle instance les chargent
  (`params::defaults`) :
  - Delay allumé, Ping-Pong, synchro 1/4 (484 ms à 124 BPM ; 375 ms hors synchro), mix 10 %, feedback 20 %,
    largeur 80 %, coupe-bas 250 Hz, coupe-haut 4,50 kHz ;
  - Reverb allumée, Ambient, HQ, mix 25 %, longueur 3,27 s, taille 70 %, pré-delay 15 ms, tone 60 %, damping 50 %,
    largeur 100 % ;
  - Amp Envelope : attaque 0 ms, decay 2,00 s, sustain 100 %, release 450 ms, courbe **Linéaire** (LIN) ;
  - Playing : vélocité 85 %, transposition 0, fine 0, bend 2 demi-tons, 128 voix.
  Les effets ajoutent environ −9 à −10 dB d'énergie sous le signal sec pendant la note, le même registre sur tous
  les instruments mesurés (voir `Documentation/TEST_REPORT.md`). Un preset qui stocke ses valeurs (effets éteints,
  courbe Exponentielle…) les garde.
- Projet DAW (état v2) : paramètres du projet (jamais remplacés par ceux du preset), clé, nom et valeurs du preset
  (pour « EDITED » et Reset). Les projets de la phase 2 (v1) sont migrés vers le preset de leur instrument. Un projet
  enregistré avant l'arrivée des effets les rouvre éteints (le mix ne change pas). Chaque projet enregistre tous les
  paramètres : un ancien projet garde sa courbe d'enveloppe (Exponentielle, l'ancien défaut) et ses effets tels
  quels ; pour un projet v1, « EDITED » et Reset se réfèrent à la courbe Exponentielle de l'époque.

## Niveau de sortie

- Égalisation : chaque instrument est amené au même volume d'attaque (note seule, **−23 dB RMS**, médiane du
  médium ; −25 dB à la phase des effets légers, −28,8 dB de médiane avant cette révision), la note la plus forte
  restant à −3 dBFS au plus. Au chargement, le plugin estime à partir des samples la crête d'accords à deux mains,
  de clusters de 10 touches et d'arpèges à la pédale joués à vélocité 127 (≈ 80 ms par instrument, aucun nom codé en
  dur) et plafonne le gain pour que cette crête reste à **+3,5 dBFS avant le limiteur**
  (`LoadOptions::maxLoudPlayingPeakDb`) : le limiteur retire ces quelques dB des attaques au lieu de baisser tout
  l'instrument. Les instruments à très forte crête (Classic marimba, Phonia, Energy, Cliquer) restent plus bas
  (volume apparié jusqu'à 7,7 dB sous les autres ; note seule C4 rendue avec effets : 15,8 dB d'écart entre la plus
  faible et la plus forte, 5,5 dB sur les 80 % centraux) : les monter davantage ferait agir le limiteur en jeu
  normal. L'égalisation reste donc incomplète.
- **Limiteur à anticipation** en toute fin de chaîne (`Engine/Effects/OutputLimiter.h`) : plafond −1 dBFS en crête
  **échantillon** ; détection suréchantillonnée 4× qui limite aussi la plupart des crêtes inter-échantillons, mais
  sans garantie en crête vraie (−0,92 dBTP au plus sur la bibliothèque, +0,6 dBTP sur du bruit blanc pleine bande
  synthétique 12 dB au-dessus du plafond) ; anticipation de 1,5 ms (latence annoncée à l'hôte, qui la compense),
  rampe de gain douce, maintien 20 ms, relâchement adapté au programme (50 ms après une attaque, 400 ms si la
  réduction dure, à toute profondeur et à toute fréquence d'échantillonnage), stéréo lié, aucune allocation. Sous
  le plafond il ne multiplie pas : sortie = entrée retardée, au bit près (après une réduction, le retour exact à
  l'unité prend 1,2 à 6 s, la réduction résiduelle étant alors de quelques centièmes de dB). Mesuré sur les 34
  instruments avec les effets par défaut : jamais d'action sur une note seule ; accord de 10 notes à vélocité 100 :
  0,3 dB au plus (2 instruments relâché à 1,5 s, 3 tenu 3 s) ; gestes fortissimo à 10 notes : 4,1 dB au plus
  relâchés à 1,5 s, **5,1 dB** quand ils sont tenus 3 s (arpège à la pédale sur Uzi) ; 5,1 dB sur un glissando de
  20 notes ; sortie ≤ −1 dBFS en échantillon, ≤ −0,92 dBTP.
- Mesures avant / après pour les 34 instruments : `Documentation/TEST_REPORT.md`.

## La bibliothèque

- Page **Library & Settings** (engrenage) : chaque bibliothèque (principale + importées) avec son dossier, son état,
  ses nombres réels d'instruments, de samples et sa taille ; Relocate…, Remove… (importées), Show ; Import Library…,
  Rescan Library, Write Mapping Report ; totaux ; samples manquants (Forget missing samples) et problèmes ; cache
  mémoire (256 Mo à 4 Go), streaming disque Off / Auto / Always, préchargement, statistiques de streaming en direct.
- Emplacement mémorisé dans `~/Library/Application Support/Swell Audio/Swell Keys/Settings.json`.
- Structure lue automatiquement, sans aucun nom codé en dur : `<racine>/<Catégorie>/<Instrument>/*.wav|aif|flac`.
  Un instrument est tout dossier qui contient directement des fichiers audio. **Rescan Library** détecte les ajouts sans recompiler.
- Mapping : chunk `smpl`/`inst` du fichier, sinon le nom (`Nom_C#3_91.wav`, convention d'octave détectée),
  vélocité (`_91`, `_v64`), round robin (`_rr2`), release (`_rel`). Corrections manuelles de racine conservées dans l'index.
- Les fichiers ne sont **jamais** modifiés : le silence de début est sauté à la lecture, les noms corrigés à l'affichage
  (`Assets/Metadata/display_names.json`, ou `swellkeys_metadata.json` à la racine de la bibliothèque).
- Index versionné : `LibraryIndex.json` (en-têtes, analyse, corrections) — un redémarrage ne relit pas les 2 448 fichiers.
- Rapport de mapping : Library & Settings → Write Mapping Report, ou `Documentation/MAPPING_REPORT.md`.
- Guide pour ajouter des instruments : `Documentation/ADDING_INSTRUMENTS.md`.

## Rack d'effets

- Sous le bandeau de l'instrument, un rack horizontal de modules dans l'ordre du signal : **Delay | Reverb** (voix →
  Delay → Reverb → volume → limiteur). Chaque module : power, nom, voyant de traîne, pilule SYNC / HQ, fader Mix,
  visuel calculé depuis les vrais réglages (échos, anneaux) et deux réglages essentiels. Éteint, il est grisé mais
  reste utilisable. Clic droit sur l'en-tête : « Reset module ». Les deux modules se partagent toute la largeur du rack.
- Clic sur le nom (ou le chevron) : l'éditeur détaillé du module s'ouvre au centre avec ses 10 paramètres ; Échap, la
  croix ou un second clic le ferment.
- Le rack sait accueillir d'autres modules (phase 6) : tant qu'ils tiennent, ils se partagent la largeur ; au-delà, il
  défile (chevrons, points, molette). Rien de tout cela n'est affiché avec Delay et Reverb seuls.
- **Phase 5 (Reverse) retirée** : après essai, le propriétaire a demandé de retirer le Sample Reverse, le Tempo Reverse FX
  et la Reverse Reverb (« on va pas complexifier le truc ») et de garder la nouvelle ergonomie (ce rack, la typographie
  Geist, ses réglages par défaut). Les projets et presets enregistrés avec la version d'essai se rouvrent sans erreur :
  leurs valeurs `rvs*`, `rfx*`, `rrv*` et le tempo enregistré pour Grid Align sont ignorés puis ne sont plus
  réenregistrés ; ces identifiants et l'indice de version 3 ne seront jamais réutilisés. La seule latence annoncée est
  celle du limiteur (1,5 ms). Conception d'origine conservée pour l'historique : `Documentation/PHASE5_DESIGN.md`.

## Illustrations

- Le bandeau de l'instrument (au-dessus du rack d'effets) affiche l'illustration du preset en cours, et chaque
  catégorie du navigateur une vignette. Sans image : le bandeau vectoriel habituel.
- Images intégrées au plugin : `Resources/Illustrations/*.jpg` (JPEG 1280 px, compilés par `juce_add_binary_data` ; une
  nouvelle image est prise au build suivant). Les originaux PNG restent dans `Assets/Illustrations/` (non versionnés).
- Trouvées **par leur nom**, sans liste dans le code (casse, accents et espaces ignorés) :
  - `<dossier de catégorie> - <nom de l'instrument>.jpg` : image d'un instrument (`Keys - Classic Rhodes.jpg`) ;
  - `Category - <dossier de catégorie>.jpg` : image de toute la catégorie (`Category - Piano.jpg`).
  Ordre : champ `illustration` du preset s'il nomme une image, puis l'instrument (nom affiché, puis nom du dossier),
  puis la catégorie (nom du dossier, puis nom affiché), sinon aucune.
- **Ajouter ou remplacer une image sans recompiler** : la déposer (jpg, jpeg ou png, mêmes noms) dans
  `~/Music/Swell Audio/Swell Keys/Illustrations/`. Une image de ce dossier remplace l'image intégrée du même nom ;
  le dossier est relu à l'ouverture de la fenêtre puis toutes les 2 secondes (rien à redémarrer).
- Décodage à la première utilisation, versions mises à l'échelle en cache : le dessin de l'interface ne décode rien.

## Architecture

```
Source/
  PluginProcessor      MIDI, rendu par segments, passage d'instrument sans verrou, presets, état v2, licence
  PluginEditor         interface 1440×810 vectorielle mise à l'échelle (60–150 %), barre de preset, menu Save
  Engine/SampleMapping NoteNames (noms de fichiers), KeyMap (plages de touches / vélocités / round robin)
  Engine/SampleEngine  Instrument (audio en RAM, 16 bits conservés), InstrumentLoader (égalisation, marge), SampleAnalysis (début, niveau, YIN)
  Engine/VoiceManager  Envelope (ADSR lin/exp), Voice (Hermite 4 points), VoiceManager (polyphonie, vol de voix, pédale)
  Library/             LibraryScanner, WavMetadata, LibraryIndex (cache JSON), DisplayNames, LibraryService (thread partagé),
                       PresetManager (presets, favoris, récents, tags)
  Engine/Streaming     DiskStreamer (lecture disque des longs samples, rendu hors ligne exact)
  Engine/Effects       Delay, Reverb (EffectsChain), OutputLimiter (limiteur à anticipation 1,5 ms, bit-exact sous le plafond)
  Parameters/          paramètres automatisables à identifiants stables
  UI/                  thème Swell Keys (LookAndFeel), navigateur de presets, rack d'effets (UI/Rack : modules, éditeurs
                       détaillés), page Library & Settings, fenêtres
                       asynchrones (aucune boucle modale), clavier, vu-mètre, Illustrations (images par nom + cache)
                       police Geist intégrée (Regular / SemiBold, comme les autres plug-ins Swell, identique sur
                       macOS et Windows ; SIL Open Font License 1.1, texte dans Resources/Fonts/OFL.txt)
  Licence/             module de licence commun Swell (Ed25519)
```

Règles temps réel tenues dans le callback audio : aucune allocation, aucun verrou, aucun accès disque. Les
instruments sont chargés par le thread de bibliothèque, publiés par un pointeur atomique, et ne sont jamais
libérés sur le thread audio (ils repartent vers le thread de bibliothèque par une FIFO sans verrou).

Identifiants : fabricant `Swel`, plugin `Skys`, bundle `fr.swell-audio.keys`, licence `swell-keys`.

## Feuille de route

| Phase | Contenu | État |
|---|---|---|
| 1 Audit | machine, bibliothèque, licences, risques (`Documentation/AUDIT.md`) | fait |
| 2 Premier instrument | moteur multisample, MIDI, polyphonie, ADSR, sustain, VST3/AU/Standalone | fait |
| 3 Bibliothèque complète | presets JSON, favoris, récents, tags, import, streaming si besoin | fait |
| 4 Interface principale | 6 pages, illustrations, réglages d'échelle, roues pitch/mod | en cours : illustrations faites (bandeau, vignettes) |
| 5 Reverse | sample reverse / ping-pong, tempo reverse FX, reverse reverb | retirée à la demande du propriétaire après essai (rack gardé, voir « Rack d'effets ») |
| 6 Effets | rack de 15 effets | en cours : rack horizontal en place ; Delay et Reverb faits (`Source/Engine/Effects`, `Source/UI/Rack`) |
| 7 Sound design | macro SWELL, matrice de modulation, LFO, contrôles par catégorie | à faire |
| 8 MIDI & sauvegarde | MIDI learn, courbe de vélocité (presets utilisateur : faits en phase 3) | à faire |
| 9 Optimisation | CPU multi-instances, streaming, profilage | à faire |
| 10 Livraison | signature, notarisation, installateur, documentation | à faire |
