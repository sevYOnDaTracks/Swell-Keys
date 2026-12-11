# SWELL KEYS — rapport de tests (phases 1–2, 11 décembre 2026)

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
- Lecture avec une vraie licence : le produit `swell-keys` n'existe pas encore sur swell-audio.fr ; les tests
  utilisent le déverrouillage de test.
- Windows, Universal Binary, signature et notarisation : non faits.
