# SWELL KEYS — Premium Keyboard Collection (Swell Audio)

Instrument virtuel multisample (JUCE 8, C++17) : VST3, Audio Unit et application Standalone, macOS Apple Silicon
(Windows VST3 et Universal Binary prévus par le CMake).

**État : phase 2 terminée** — moteur multisample jouable sur les 34 instruments réels, navigateur, clavier
88 touches, ADSR, licence Swell. Les effets, le Reverse, le mode SWELL, les presets utilisateur et la page MIDI
viennent dans les phases suivantes (voir « Feuille de route »). Rien n'est simulé : chaque contrôle visible agit.

## Compiler, tester, installer

```sh
Tools/build.sh "/Volumes/SSD 2/Swell Keys Motion/Banque & preset"   # build Release + tests hors ligne
Tools/install.sh                                                   # ~/Library/Audio/Plug-Ins (VST3 + AU) + auval
Tools/uninstall.sh [--all]                                         # --all : réglages, index et licence aussi
```

Autres outils (dans `build/…_artefacts/Release/`) :

- `SwellKeysTests <bibliothèque> [--quick] [--report fichier.md]` — tests du moteur (synthétiques + vraie bibliothèque).
- `SwellKeysHostTest <SWELL KEYS.vst3> [<SWELL KEYS.component>]` — charge le VST3 et l'AU installés comme un DAW.
- `SwellKeysRender <bibliothèque> <dossier> [filtre] [fréquence]` — joue une phrase sur chaque instrument (WAV 24 bits) + capture de l'interface.
- Sanitizers : `cmake -B build-asan -DSWELL_SANITIZE=address` (ou `undefined`).

Résultats mesurés et défauts corrigés : `Documentation/TEST_REPORT.md`.

## La bibliothèque

- Choisie par **Engrenage → Locate Library…** (mémorisée dans `~/Library/Application Support/Swell Audio/Swell Keys/Settings.json`).
- Structure lue automatiquement, sans aucun nom codé en dur : `<racine>/<Catégorie>/<Instrument>/*.wav|aif|flac`.
  Un instrument est tout dossier qui contient directement des fichiers audio. **Rescan Library** détecte les ajouts sans recompiler.
- Mapping : chunk `smpl`/`inst` du fichier, sinon le nom (`Nom_C#3_91.wav`, convention d'octave détectée),
  vélocité (`_91`, `_v64`), round robin (`_rr2`), release (`_rel`). Corrections manuelles de racine conservées dans l'index.
- Les fichiers ne sont **jamais** modifiés : le silence de début est sauté à la lecture, les noms corrigés à l'affichage
  (`Assets/Metadata/display_names.json`, ou `swellkeys_metadata.json` à la racine de la bibliothèque).
- Index versionné : `LibraryIndex.json` (en-têtes, analyse, corrections) — un redémarrage ne relit pas les 2 448 fichiers.
- Rapport de mapping : Engrenage → Write Mapping Report, ou `Documentation/MAPPING_REPORT.md`.
- Guide pour ajouter des instruments : `Documentation/ADDING_INSTRUMENTS.md`.

## Architecture

```
Source/
  PluginProcessor      MIDI, rendu par segments, passage d'instrument sans verrou, état, licence
  PluginEditor         interface 1440×810 vectorielle mise à l'échelle (60–150 %)
  Engine/SampleMapping NoteNames (noms de fichiers), KeyMap (plages de touches / vélocités / round robin)
  Engine/SampleEngine  Instrument (audio en RAM, 16 bits conservés), InstrumentLoader, SampleAnalysis (début, niveau, YIN)
  Engine/VoiceManager  Envelope (ADSR lin/exp), Voice (Hermite 4 points), VoiceManager (polyphonie, vol de voix, pédale)
  Library/             LibraryScanner, WavMetadata, LibraryIndex (cache JSON), DisplayNames, LibraryService (thread partagé)
  Parameters/          paramètres automatisables à identifiants stables
  UI/                  thème SWELL KEYS (LookAndFeel), navigateur, clavier, vu-mètre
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
| 3 Bibliothèque complète | presets JSON, favoris, récents, tags, import, streaming si besoin | scanner/index/cache faits ; presets à faire |
| 4 Interface principale | 6 pages, illustrations, réglages d'échelle, roues pitch/mod | à faire |
| 5 Reverse | sample reverse / ping-pong, tempo reverse FX, reverse reverb | à faire |
| 6 Effets | rack de 15 effets | à faire |
| 7 Sound design | macro SWELL, matrice de modulation, LFO, contrôles par catégorie | à faire |
| 8 MIDI & sauvegarde | MIDI learn, courbe de vélocité, presets utilisateur | à faire |
| 9 Optimisation | CPU multi-instances, streaming, profilage | à faire |
| 10 Livraison | signature, notarisation, installateur, documentation | à faire |
