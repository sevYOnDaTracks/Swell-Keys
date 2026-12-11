# Ajouter des instruments à Swell Keys

1. Créer un dossier dans la bibliothèque : `<racine>/<Catégorie>/<Nom de l'instrument>/`.
   Une nouvelle catégorie = un nouveau dossier de premier niveau. Des sous-dossiers intermédiaires sont acceptés.
2. Y déposer les samples : WAV (16/24/32 bits, flottant, RF64), AIFF/AIFC ou FLAC, mono ou stéréo, toute fréquence.
3. Nommer les fichiers `<Nom>_<Note><Octave>[_<vélocité>][_rr<n>][_rel].wav`, par exemple `Rhodes_C#3_91.wav`,
   `Rhodes_C3_v40_rr2.wav`, `Rhodes_C3_rel.wav`.
   - Notes : `C`, `C#`/`Cs`, `Db`… L'octave suit la convention de l'outil d'export ; le scanner choisit celle qui
     correspond aux chunks `smpl` des fichiers (C5 = 60 pour FL Studio par défaut).
   - Si le fichier contient un chunk `smpl` (FL Studio, Kontakt, la plupart des éditeurs), sa note racine est prioritaire.
   - Vélocité : une valeur par couche ; chaque couche couvre de la couche précédente (+1) jusqu'à sa valeur, la dernière jusqu'à 127.
4. Dans le plugin : Engrenage → **Rescan Library**. Aucun redémarrage ni recompilation.
5. Vérifier : Engrenage → **Write Mapping Report** (hauteur détectée, silence de début, fichiers illisibles).

Nom affiché, tags et description, sans renommer les dossiers : fichier `swellkeys_metadata.json` à la racine :

```json
{
  "formatVersion": 1,
  "categories":  { "Percusive": "Percussive" },
  "instruments": { "Keys/Mon Rhodes": "My Rhodes" },
  "tags":        { "Keys/Mon Rhodes": ["vintage", "warm"] },
  "descriptions":{ "Keys/Mon Rhodes": "Rhodes Mk I, micro au marteau." }
}
```

Limites actuelles : les fichiers `.sfz` sont détectés et signalés mais pas encore interprétés ; les formats
propriétaires (`.nki`, `.exs`, `.dwp`, `.sf2`…) sont listés comme non lisibles et ignorés.
