# Swell Keys — Premium Keyboard Collection (Swell Audio)

Instrument virtuel multisample (JUCE 8, C++17) : VST3, Audio Unit et application Standalone, macOS Apple Silicon
(Windows VST3 et Universal Binary prévus par le CMake).

**État : phase 5 (Reverse) terminée** — moteur multisample jouable sur les instruments réels, gestionnaire de presets
complet (recherche, favoris, récents, tags, presets utilisateur), bibliothèques multiples, cache et streaming disque,
page Library & Settings, clavier 88 touches, ADSR, licence Swell, illustrations, et le Reverse complet : lecture des
samples à l'envers ou en ping-pong dans les voix, Tempo Reverse FX calé sur le tempo du DAW, Reverse Reverb ; effets
dans un rack horizontal (Reverse, Delay, Reverse Reverb, Reverb) et une page **Reverse**. Les autres effets, le mode
SWELL et la page MIDI viennent dans les phases suivantes (voir « Feuille de route »). Rien n'est simulé : chaque
contrôle visible agit.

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
- `SwellKeysRender <bibliothèque> <dossier> [filtre] [fréquence] [--reverse]` — joue une phrase sur chaque instrument (WAV 24 bits) + capture de l'interface ;
  `--reverse` ajoute les versions Reverse, Ping-Pong, Tempo Reverse, Reverse Reverb et tout ensemble.
- `SwellKeysTests <bibliothèque> --reverse-only [--quick]` — seulement les tests du Reverse (phase 5).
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
- Les paramètres du Reverse (`rvs*`, `rfx*`, `rrv*`) sont enregistrés dans les presets et les projets ; un preset ou
  un projet qui ne les contient pas les remet aux valeurs par défaut (tout éteint, lecture Forward).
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

## Reverse

Le retournement se fait **à la lecture** : les fichiers de la bibliothèque ne sont jamais réécrits. Rien n'est inversé
« dans le futur » : ce qui demanderait l'audio à venir est soit pris dans le sample (Sample Reverse), soit joué avec un
segment de retard (Tempo Reverse), soit annoncé honnêtement (latence rapportée au DAW avec Grid Align).

- **Sample Reverse** (dans les voix, aucune latence) : modes Forward / Reverse / Ping-Pong, choisis dans le bandeau de
  l'instrument (pilule PLAYBACK) ou sur la page Reverse. Chaque note part de la fin utile du sample (dernier point à
  −60 dB du pic, analysé et mis en cache dans l'index sous la clé `uend`) et remonte jusqu'à l'attaque. Start / End,
  Length (secondes, Full ou division synchronisée au tempo), Fade In / Fade Out, Loop avec crossfade, Mix
  Forward/Reverse (lissé en direct ; les autres réglages sont pris à la note). Les samples de release jouent toujours
  à l'endroit. Par défaut : Forward ; Length 3 s (Full laisserait un long silence avant la montée sur un piano de 15 s) ;
  Mix 100 % (un mode de lecture, pas un effet).
- **Instruments en streaming** : les têtes de lecture à l'envers lisent seulement la RAM. Le processeur demande une
  version « reverse-resident » de l'instrument (8 s gardées en RAM après le début de chaque sample, réduites sous un
  budget de 1 Go, jamais sous 1,5 s) ; en attendant, la page affiche « Preparing reverse… » et les voix se limitent à
  ce qui est déjà en RAM. Le thread audio n'attend jamais.
- **Tempo Reverse FX** (module REVERSE du rack) : le segment *k* rejoue le segment *k−1* à l'envers. Grille calée sur
  les mesures du DAW quand Sync est actif et que le transport joue (1/32 à 4 mesures, ou Free), sinon libre, ou ancrée
  sur la note quand Continuous est éteint. Fade In / Fade Out, crossfade, Mix. Aucune latence ajoutée par défaut (le son
  retourné arrive honnêtement un segment plus tard) ; **Grid Align** ajoute au DAW une latence d'un segment (au plus
  4 s) et retarde le son sec d'autant. Latence annoncée = anticipation du limiteur (1,5 ms) + segment Grid Align.
- **Reverse Reverb** : vraie reverb inversée sans latence (convolution d'une réponse impulsionnelle générée, montante
  et décorrélée en stéréo) : une montée suit chaque note puis s'arrête. Length (ou division synchronisée), Pre-delay,
  Tone, Fade, Mix. Pas de montée *avant* la note (il faudrait le futur : c'est le rôle du Sample Reverse).
- Ordre : voix (Sample Reverse) → Tempo Reverse → Delay → Reverse Reverb → Reverb → volume → limiteur. Les deux
  effets inversés sont éteints par défaut (Mix 50 % quand on les allume) ; Delay et Reverb restent allumés aux
  réglages par défaut du propriétaire.
- **Interface** : rack horizontal de modules (power, nom, contrôles essentiels, visuel). Delay et Reverb s'ouvrent en
  grand éditeur au centre (clic sur le nom ou le chevron, Échap pour fermer) ; Reverse et Reverse Reverb ouvrent la page
  Reverse sur leur section. Le rack défile horizontalement (chevrons, points, molette) quand les modules de la phase 6
  ne tiennent plus. Page **Reverse** : forme d'onde du sample de la touche jouée avec le segment réellement lu
  (calculé par le moteur), poignées Start / End, et les trois sections Sample Reverse, Tempo Reverse, Reverse Reverb.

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
  Engine/VoiceManager  Envelope (ADSR lin/exp), Voice (Hermite 4 points, têtes Reverse / Ping-Pong), VoiceManager (polyphonie, vol de voix, pédale)
  Engine/ReverseEngine ReverseTypes (modes, divisions), SampleReverse (segment lu, calcul partagé par le moteur et la page)
  Engine/Effects       EffectsChain (ordre, veille, latence), TempoReverseEngine, Delay, ReverseReverbEngine, Reverb,
                       OutputLimiter (limiteur à anticipation 1,5 ms, bit-exact sous le plafond, en toute fin de chaîne)
  Library/             LibraryScanner, WavMetadata, LibraryIndex (cache JSON), DisplayNames, LibraryService (thread partagé),
                       PresetManager (presets, favoris, récents, tags)
  Engine/Streaming     DiskStreamer (lecture disque des longs samples, rendu hors ligne exact)
  Parameters/          paramètres automatisables à identifiants stables
  UI/                  thème Swell Keys (LookAndFeel), navigateur de presets, rack d'effets (UI/Rack), page Reverse (UI/Reverse), page Library & Settings, fenêtres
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
| 4 Interface principale | 6 pages, illustrations, réglages d'échelle, roues pitch/mod | en cours : illustrations, onglets Instrument / Reverse faits |
| 5 Reverse | sample reverse / ping-pong, tempo reverse FX, reverse reverb, synchro tempo, latence compensée (Grid Align), page Reverse | fait (reste : validation AU / auval et test dans un DAW, voir `Documentation/TEST_REPORT.md`) |
| 6 Effets | rack de 15 effets | en cours : rack horizontal en place ; Delay, Reverb, Reverse (Tempo Reverse FX) et Reverse Reverb faits |
| 7 Sound design | macro SWELL, matrice de modulation, LFO, contrôles par catégorie | à faire |
| 8 MIDI & sauvegarde | MIDI learn, courbe de vélocité (presets utilisateur : faits en phase 3) | à faire |
| 9 Optimisation | CPU multi-instances, streaming, profilage | à faire |
| 10 Livraison | signature, notarisation, installateur, documentation | à faire |
