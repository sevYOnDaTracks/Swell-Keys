# Swell Keys — Phase 1 : audit (11 décembre 2026)

## 1. Machine de développement

| Élément | Constaté |
|---|---|
| Machine | MacBook Pro Apple M4 Pro, 24 Go de RAM, arm64 |
| Système | macOS 27.2 |
| Compilateur | Xcode 27.2 (clang), CMake 4.4.5 (Homebrew) ; pas de Ninja → générateur Unix Makefiles |
| JUCE | 8.0.10, copie locale partagée avec les autres plugins Swell (`../Swell-Balance/third_party/JUCE`, lien `third_party/JUCE`) ; téléchargé par CMake ailleurs (CI, Windows) |
| Monocypher | 4.0.3 (copie locale de Swell Spatial, sinon téléchargé) — vérification Ed25519 des licences |
| Validation | pluginval (`../Swell-Balance/third_party/pluginval`), `auval` du système |
| Python | 3.14 + numpy (audit des samples) ; pas de scipy, pas de sox |
| Disque interne | 13 Go libres (98 % occupé) |
| SSD 2 (bibliothèque) | **2,8 Go libres (100 % occupé)**, système de fichiers non-APFS (fichiers `._*` AppleDouble présents) |

Le projet est dans `~/Movies/Montage/Swell-Keys`, à côté des autres plugins Swell, et pas sur le SSD :
le SSD est plein et n'est pas en APFS (les builds y produisent des fichiers `._*` et cassent la signature).

## 2. Licences des dépendances (commercialisation)

| Dépendance | Licence | Conséquence |
|---|---|---|
| JUCE 8 | AGPLv3 **ou** licence commerciale JUCE 8 | Pour vendre un plugin fermé : licence JUCE commerciale (gratuite « Starter » sous 50 k$ de CA annuel, sinon Indie/Pro). Même situation que les autres plugins Swell déjà en vente : à vérifier sur le compte JUCE de Swell Audio. |
| Monocypher | BSD-2-Clause ou CC0 | Libre en commercial (mention de copyright dans la doc). |
| SDK VST3 3.7.12 (embarqué par JUCE 8.0.10) | Accord de licence VST3 de Steinberg (ou GPLv3) | Utilisé via JUCE comme pour les autres plugins Swell ; l'accord Steinberg encadre aussi l'usage du logo VST. |
| Polices | Avenir Next du système macOS, **non embarquée** | Aucune police distribuée. Windows retombe sur la police par défaut. |
| Logo | Logo Swell Audio réel (`Swell-Balance/Resources/swell_logo.png`) | Propriété de Swell Audio. |

Aucun asset tiers, aucune ressource d'un autre éditeur n'est utilisé.

## 3. Bibliothèque `Banque & preset`

Analyse complète (en-têtes + audio de chaque fichier) :

- **34 instruments** dans **5 catégories** (Keys 10, Organ 3, Percusive 6, Piano 9, Plucks 6), conformes à la liste fournie.
- **2 448 fichiers WAV**, tous lisibles. Aucun AIFF, FLAC, SFZ ni format propriétaire.
- **2,2 Go** de données audio (le Finder/`du` indique 3,2 Go à cause des clusters du SSD et des fichiers `._*`).
- **Tous** en 48 kHz / 16 bits / stéréo PCM. Durée 3,7 à 7,4 s (moyenne 4,9 s).
- Nommage uniforme `<Instrument>_<Note><Octave>_91.wav`, convention **FL Studio (C5 = MIDI 60)**.
- **72 notes par instrument**, une par demi-ton, de MIDI 24 à 95 (C1–B6 en notation C4 = 60, « C2–B7 » dans les noms).
- **1 seule couche de vélocité** (91), **pas de round robin**, **pas de release samples**, **pas de boucles**.
- Chaque fichier contient des chunks `smpl` (note racine), `inst`, `acid` et `LIST` (« Modified by FL Studio 2026 ») :
  la note racine embarquée correspond au nom dans **2 448 / 2 448** cas.
- Vérification de la hauteur (détecteur YIN, indépendant des noms) : 2 321 / 2 448 samples à moins de 35 cents de leur
  racine, 13 à faible confiance. Les écarts restants sont concentrés sur des sons inharmoniques ou très graves
  (Plucks/Marimba grave, Celestial, Celeste, Cliquer) où le détecteur s'accroche à un partiel : rien n'a été corrigé
  automatiquement. Détail par fichier : `MAPPING_REPORT.md`. **À écouter** : ces instruments, note par note.
- Silence en début de fichier : médiane 2,7 ms, 92 fichiers au-delà de 10 ms, maximum 62 ms (Keys/Sky Rhodes) et
  37 ms (Plucks/Marimba).
- Fins de fichiers : la plupart retombent sous −75 dBFS ; Percusive/Uzi s'arrête encore à −29 dBFS et
  Piano/Undistingurshed / Plucks/Phonia à −59 dBFS → le moteur applique un fondu de 4 ms en fin de fichier.
- Niveaux de crête très différents d'un instrument à l'autre (−1 à −33 dBFS) → égalisation de volume à l'attaque.
- Fautes dans les noms de dossiers (`Percusive`, `Undistingurshed`, `Classic marimba`, `Good vibes`) : corrigées à
  l'affichage par métadonnées (`Assets/Metadata/display_names.json`), dossiers non modifiés.

### Silence de début : traitement non destructif

Le brief autorise à couper le silence de début des fichiers. Je ne l'ai **pas** fait dans les fichiers : le même
résultat est obtenu sans risque en démarrant la lecture au début réel du son, mesuré au chargement (premier
échantillon à −50 dB du pic, moins 0,5 ms pour garder le front d'onde). Raisons : le SSD est plein (réécrire
2 448 fichiers sans place pour une copie de secours est risqué), et un rescan suffit si la bibliothèque change.
Mesuré dans le plugin : l'attaque sort moins de 4 ms après le note-on, Sky Rhodes compris.

## 4. Projets Swell existants réutilisés

- Module de licence commun (`Source/Licence`, identique dans les 7 plugins trouvés) + `LicenceConfig.h`
  (slug `swell-keys`). **Le produit `swell-keys` n'existe pas encore sur swell-audio.fr** : tant qu'il n'est pas
  créé et qu'une clé n'est pas activée, le plugin affiche l'écran d'activation et sort du silence (comme les autres).
- Codes : fabricant `Swel` (commun), plugin `Skys` (libre ; `Skey` est déjà pris par Swell Key BPM), bundle
  `fr.swell-audio.keys`.
- Swell Essential Guitar (même convention de nommage FL, même principe d'égalisation de volume) a servi de référence
  fonctionnelle, sans copie de code.

## 5. Risques techniques identifiés

| Risque | Impact | Réponse |
|---|---|---|
| Une seule couche de vélocité | Le timbre ne change pas avec la force de frappe | Phase 7 : filtre « Dynamics » suivant la vélocité (traitement nommé honnêtement, pas de fausse couche). |
| Pas de release samples, pas de bruit de pédale / marteaux | Hammer Noise, Pedal Noise, Bark, Bell, Drawbars **impossibles** à proposer comme contrôles réels | Ces contrôles ne seront pas affichés (règle du brief) ; alternatives DSP nommées clairement. |
| Pas de boucles, durées 3,7–7,4 s | Une note tenue s'arrête à la fin du fichier (orgues, nappes) | Moteur prêt pour les boucles (testé) ; Phase 5 : boucle + crossfade réglable par instrument, ou sustain synthétisé. |
| Notes hors 24–95 | Les 88 touches (21–108) dépassent l'échantillonnage | Transposition depuis le sample le plus proche (jusqu'à 24 demi-tons). |
| Mémoire | 49–97 Mo par instrument en RAM (16 bits conservés) | Cache LRU partagé entre instances (1 Go). Le streaming disque n'est pas nécessaire à cette taille ; prévu Phase 9 pour de plus grosses banques. |
| SSD débranché / renommé | Projets muets | Relocate Library, identifiants d'instruments relatifs, erreur visible, état conservé. |
| Convention d'octave à l'affichage | FL affiche C5 au do central, Logic/Ableton C3, le plugin C4 | Option d'affichage à ajouter (Phase 4/8). |
| Licence JUCE | Obligation commerciale | Vérifier la licence JUCE du compte Swell Audio avant la vente. |
