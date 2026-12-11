# Swell Keys - Mapping report

Library: `/Volumes/SSD 2/Swell Keys Motion/Banque & preset`  
Scanned: 11 Dec 2026 3:45:57am  
Instruments: 34 in 5 categories, 2448 samples, 2.2 GB

Root notes are MIDI numbers (60 = middle C). `cents` = detected pitch minus mapped root, folded to the nearest octave; `oct` = octave difference reported by the detector (the YIN detector often locks one octave off on bells, organs and mallets, so a non-zero `oct` with small cents is not a mapping error). `conf` is the detector confidence (0..1).

## Keys (`Keys`)

### Classic Rhodes (`Keys/Classic Rhodes`)

- Samples: 72, 54.2 MB, roots 24-95 (C1-B6 with C4 = 60)
- File-name octave convention: C5 = 60 (FL Studio)
- Velocity layers: 1 (91), round robins: 1
- Pitch check: 72/72 within 35 cents of the root, 0 low-confidence, 0 flagged
- Leading silence skipped: mean 2.8 ms, max 4.0 ms

### Duo (`Keys/Duo`)

- Samples: 72, 75.0 MB, roots 24-95 (C1-B6 with C4 = 60)
- File-name octave convention: C5 = 60 (FL Studio)
- Velocity layers: 1 (91), round robins: 1
- Pitch check: 63/72 within 35 cents of the root, 6 low-confidence, 3 flagged
- Leading silence skipped: mean 3.1 ms, max 5.2 ms
- Flagged samples:
  - `Duo_A7_91.wav` root 93, detected 1799.7 Hz (38.602 cents, conf 0.51)
  - `Duo_G#7_91.wav` root 92, detected 1699.3 Hz (39.2062 cents, conf 0.52)
  - `Duo_G7_91.wav` root 91, detected 1606.4 Hz (41.9322 cents, conf 0.54)

### Energy (`Keys/Energy`)

- Samples: 72, 48.8 MB, roots 24-95 (C1-B6 with C4 = 60)
- File-name octave convention: C5 = 60 (FL Studio)
- Velocity layers: 1 (91), round robins: 1
- Pitch check: 72/72 within 35 cents of the root, 0 low-confidence, 0 flagged
- Leading silence skipped: mean 0.2 ms, max 0.4 ms

### Good Vibes (`Keys/Good vibes`)

- Samples: 72, 70.6 MB, roots 24-95 (C1-B6 with C4 = 60)
- File-name octave convention: C5 = 60 (FL Studio)
- Velocity layers: 1 (91), round robins: 1
- Pitch check: 72/72 within 35 cents of the root, 0 low-confidence, 0 flagged
- Leading silence skipped: mean 0.2 ms, max 0.8 ms

### Guitaret (`Keys/Guitaret`)

- Samples: 72, 64.3 MB, roots 24-95 (C1-B6 with C4 = 60)
- File-name octave convention: C5 = 60 (FL Studio)
- Velocity layers: 1 (91), round robins: 1
- Pitch check: 71/72 within 35 cents of the root, 0 low-confidence, 1 flagged
- Leading silence skipped: mean 3.8 ms, max 10.4 ms
- Flagged samples:
  - `Guitaret_F#2_91.wav` root 30, detected 45.3 Hz (-37.4827 cents, conf 0.99)

### Lizard Keys (`Keys/Lizard Keys`)

- Samples: 72, 51.6 MB, roots 24-95 (C1-B6 with C4 = 60)
- File-name octave convention: C5 = 60 (FL Studio)
- Velocity layers: 1 (91), round robins: 1
- Pitch check: 72/72 within 35 cents of the root, 0 low-confidence, 0 flagged
- Leading silence skipped: mean 2.8 ms, max 10.1 ms

### Motioned (`Keys/Motioned`)

- Samples: 72, 81.1 MB, roots 24-95 (C1-B6 with C4 = 60)
- File-name octave convention: C5 = 60 (FL Studio)
- Velocity layers: 1 (91), round robins: 1
- Pitch check: 72/72 within 35 cents of the root, 0 low-confidence, 0 flagged
- Leading silence skipped: mean 0.0 ms, max 0.3 ms

### Retrospective (`Keys/Retrospective`)

- Samples: 72, 48.7 MB, roots 24-95 (C1-B6 with C4 = 60)
- File-name octave convention: C5 = 60 (FL Studio)
- Velocity layers: 1 (91), round robins: 1
- Pitch check: 66/72 within 35 cents of the root, 0 low-confidence, 6 flagged
- Leading silence skipped: mean 3.0 ms, max 5.8 ms
- Flagged samples:
  - `Retrospective_A#2_91.wav` root 34, detected 57.0 Hz (-37.5871 cents, conf 0.95)
  - `Retrospective_D3_91.wav` root 38, detected 71.4 Hz (-48.2787 cents, conf 0.96)
  - `Retrospective_E3_91.wav` root 40, detected 80.4 Hz (-43.0549 cents, conf 0.96)
  - `Retrospective_E4_91.wav` root 52, detected 158.9 Hz (-63.4042 cents, conf 0.97)
  - `Retrospective_F3_91.wav` root 41, detected 85.3 Hz (-40.616 cents, conf 0.96)
  - `Retrospective_G#4_91.wav` root 56, detected 202.6 Hz (-42.7439 cents, conf 0.95)

### Sky Rhodes (`Keys/Sky Rhodes`)

- Samples: 72, 59.7 MB, roots 24-95 (C1-B6 with C4 = 60)
- File-name octave convention: C5 = 60 (FL Studio)
- Velocity layers: 1 (91), round robins: 1
- Pitch check: 72/72 within 35 cents of the root, 0 low-confidence, 0 flagged
- Leading silence skipped: mean 14.1 ms, max 62.0 ms

### Steamy (`Keys/Steamy`)

- Samples: 72, 71.0 MB, roots 24-95 (C1-B6 with C4 = 60)
- File-name octave convention: C5 = 60 (FL Studio)
- Velocity layers: 1 (91), round robins: 1
- Pitch check: 69/72 within 35 cents of the root, 0 low-confidence, 3 flagged
- Leading silence skipped: mean 1.9 ms, max 3.4 ms
- Flagged samples:
  - `Steamy_B2_91.wav` root 35, detected 63.8 Hz (57.752 cents, conf 0.89)
  - `Steamy_C3_91.wav` root 36, detected 69.1 Hz (95.3739 cents, conf 0.98)
  - `Steamy_F3_91.wav` root 41, detected 95.0 Hz (146.496 cents, conf 0.85)

## Organ (`Organ`)

### Church (`Organ/Church`)

- Samples: 72, 55.8 MB, roots 24-95 (C1-B6 with C4 = 60)
- File-name octave convention: C5 = 60 (FL Studio)
- Velocity layers: 1 (91), round robins: 1
- Pitch check: 72/72 within 35 cents of the root, 0 low-confidence, 0 flagged
- Leading silence skipped: mean 6.6 ms, max 7.1 ms

### Organic (`Organ/Organic`)

- Samples: 72, 97.4 MB, roots 24-95 (C1-B6 with C4 = 60)
- File-name octave convention: C5 = 60 (FL Studio)
- Velocity layers: 1 (91), round robins: 1
- Pitch check: 70/72 within 35 cents of the root, 0 low-confidence, 2 flagged
- Leading silence skipped: mean 5.3 ms, max 11.4 ms
- Flagged samples:
  - `Organic_C3_91.wav` root 36, detected 67.3 Hz (50.1444 cents, conf 0.91)
  - `Organic_F#5_91.wav` root 66, detected 378.2 Hz (38.106 cents, conf 1.00)

### The Good One (`Organ/The Good One`)

- Samples: 72, 80.6 MB, roots 24-95 (C1-B6 with C4 = 60)
- File-name octave convention: C5 = 60 (FL Studio)
- Velocity layers: 1 (91), round robins: 1
- Pitch check: 69/72 within 35 cents of the root, 0 low-confidence, 3 flagged
- Leading silence skipped: mean 2.6 ms, max 3.0 ms
- Flagged samples:
  - `The Good One_C#6_91.wav` root 73, detected 833.0 Hz (-495.072 cents, conf 0.85)
  - `The Good One_D6_91.wav` root 74, detected 881.6 Hz (-496.79 cents, conf 0.86)
  - `The Good One_F3_91.wav` root 41, detected 128.4 Hz (-532.297 cents, conf 0.90)

## Percussive (`Percusive`)

### Celeste (`Percusive/Celeste`)

- Samples: 72, 58.3 MB, roots 24-95 (C1-B6 with C4 = 60)
- File-name octave convention: C5 = 60 (FL Studio)
- Velocity layers: 1 (91), round robins: 1
- Pitch check: 58/72 within 35 cents of the root, 0 low-confidence, 14 flagged
- Leading silence skipped: mean 1.8 ms, max 2.2 ms
- Flagged samples:
  - `Celeste_A2_91.wav` root 33, detected 107.6 Hz (-37.5348 cents, conf 0.93)
  - `Celeste_C#2_91.wav` root 25, detected 66.6 Hz (-68.7672 cents, conf 0.92)
  - `Celeste_C2_91.wav` root 24, detected 62.7 Hz (-73.1454 cents, conf 0.92)
  - `Celeste_D#2_91.wav` root 27, detected 75.1 Hz (-60.9988 cents, conf 0.92)
  - `Celeste_D#5_91.wav` root 63, detected 656.3 Hz (92.1469 cents, conf 0.87)
  - `Celeste_D2_91.wav` root 26, detected 70.6 Hz (-67.7601 cents, conf 0.91)
  - `Celeste_E2_91.wav` root 28, detected 79.6 Hz (-59.1945 cents, conf 0.92)
  - `Celeste_E5_91.wav` root 64, detected 697.9 Hz (98.5149 cents, conf 0.85)
  - `Celeste_F#2_91.wav` root 30, detected 89.9 Hz (-49.0404 cents, conf 0.92)
  - `Celeste_F2_91.wav` root 29, detected 84.6 Hz (-54.0939 cents, conf 0.92)
  - `Celeste_G#2_91.wav` root 32, detected 101.6 Hz (-38.2738 cents, conf 0.93)
  - `Celeste_G#5_91.wav` root 68, detected 872.1 Hz (84.3053 cents, conf 0.84)
  - `Celeste_G2_91.wav` root 31, detected 95.7 Hz (-40.2311 cents, conf 0.93)
  - `Celeste_G5_91.wav` root 67, detected 822.2 Hz (82.484 cents, conf 0.84)

### Celestial (`Percusive/Celestial`)

- Samples: 72, 56.3 MB, roots 24-95 (C1-B6 with C4 = 60)
- File-name octave convention: C5 = 60 (FL Studio)
- Velocity layers: 1 (91), round robins: 1
- Pitch check: 49/72 within 35 cents of the root, 0 low-confidence, 23 flagged
- Leading silence skipped: mean 2.1 ms, max 3.6 ms
- Flagged samples:
  - `Celestial_A#2_91.wav` root 34, detected 120.8 Hz (61.8773 cents, conf 0.90)
  - `Celestial_A#7_91.wav` root 94, detected 3884.0 Hz (70.3759 cents, conf 0.98)
  - `Celestial_A2_91.wav` root 33, detected 112.6 Hz (40.2078 cents, conf 0.96)
  - `Celestial_A3_91.wav` root 45, detected 224.7 Hz (36.6058 cents, conf 0.97)
  - `Celestial_A7_91.wav` root 93, detected 3673.6 Hz (73.9641 cents, conf 1.00)
  - `Celestial_B2_91.wav` root 35, detected 126.2 Hz (38.0081 cents, conf 0.96)
  - `Celestial_B7_91.wav` root 95, detected 4052.8 Hz (43.9989 cents, conf 1.00)
  - `Celestial_C#3_91.wav` root 37, detected 142.1 Hz (43.4526 cents, conf 0.95)
  - `Celestial_C3_91.wav` root 36, detected 136.4 Hz (72.8325 cents, conf 0.86)
  - `Celestial_D#3_91.wav` root 39, detected 160.5 Hz (53.557 cents, conf 0.95)
  - `Celestial_D3_91.wav` root 38, detected 151.7 Hz (56.6859 cents, conf 0.86)
  - `Celestial_E3_91.wav` root 40, detected 168.6 Hz (39.0862 cents, conf 0.90)
  - `Celestial_E7_91.wav` root 88, detected 2700.0 Hz (40.8292 cents, conf 1.00)
  - `Celestial_F#2_91.wav` root 30, detected 95.9 Hz (63.3588 cents, conf 0.91)
  - `Celestial_F#7_91.wav` root 90, detected 3057.1 Hz (55.8787 cents, conf 0.99)
  - `Celestial_F2_91.wav` root 29, detected 89.1 Hz (35.7128 cents, conf 0.96)
  - `Celestial_F3_91.wav` root 41, detected 180.8 Hz (60.3475 cents, conf 0.95)
  - `Celestial_F7_91.wav` root 89, detected 2879.5 Hz (52.3016 cents, conf 0.99)
  - `Celestial_G#2_91.wav` root 32, detected 108.1 Hz (70.266 cents, conf 0.91)
  - `Celestial_G#7_91.wav` root 92, detected 3449.8 Hz (65.1267 cents, conf 1.00)
  - `Celestial_G2_91.wav` root 31, detected 100.2 Hz (38.359 cents, conf 0.96)
  - `Celestial_G3_91.wav` root 43, detected 201.7 Hz (49.5466 cents, conf 0.96)
  - `Celestial_G7_91.wav` root 91, detected 3248.1 Hz (60.8184 cents, conf 1.00)

### Clavinet (`Percusive/Clavinet`)

- Samples: 72, 51.4 MB, roots 24-95 (C1-B6 with C4 = 60)
- File-name octave convention: C5 = 60 (FL Studio)
- Velocity layers: 1 (91), round robins: 1
- Pitch check: 72/72 within 35 cents of the root, 0 low-confidence, 0 flagged
- Leading silence skipped: mean 5.4 ms, max 7.6 ms

### Long Notes (`Percusive/Long Notes`)

- Samples: 72, 75.0 MB, roots 24-95 (C1-B6 with C4 = 60)
- File-name octave convention: C5 = 60 (FL Studio)
- Velocity layers: 1 (91), round robins: 1
- Pitch check: 71/72 within 35 cents of the root, 0 low-confidence, 1 flagged
- Leading silence skipped: mean 1.8 ms, max 2.8 ms
- Flagged samples:
  - `Long Notes_C2_91.wav` root 24, detected 34.2 Hz (79.9023 cents, conf 0.91)

### Old Marimba (`Percusive/Old Marimba`)

- Samples: 72, 48.7 MB, roots 24-95 (C1-B6 with C4 = 60)
- File-name octave convention: C5 = 60 (FL Studio)
- Velocity layers: 1 (91), round robins: 1
- Pitch check: 68/72 within 35 cents of the root, 0 low-confidence, 4 flagged
- Leading silence skipped: mean 7.5 ms, max 13.3 ms
- Flagged samples:
  - `Old Marimba_A#5_91.wav` root 70, detected 455.6 Hz (-39.5851 cents, conf 0.90)
  - `Old Marimba_D#4_91.wav` root 51, detected 159.0 Hz (38.0499 cents, conf 1.00)
  - `Old Marimba_D2_91.wav` root 26, detected 37.9 Hz (53.4753 cents, conf 0.93)
  - `Old Marimba_E2_91.wav` root 28, detected 42.1 Hz (37.9284 cents, conf 0.93)

### Uzi (`Percusive/Uzi`)

- Samples: 72, 97.4 MB, roots 24-95 (C1-B6 with C4 = 60)
- File-name octave convention: C5 = 60 (FL Studio)
- Velocity layers: 1 (91), round robins: 1
- Pitch check: 72/72 within 35 cents of the root, 0 low-confidence, 0 flagged
- Leading silence skipped: mean 1.3 ms, max 1.9 ms

## Piano (`Piano`)

### Cinematic (`Piano/Cinematic`)

- Samples: 72, 92.0 MB, roots 24-95 (C1-B6 with C4 = 60)
- File-name octave convention: C5 = 60 (FL Studio)
- Velocity layers: 1 (91), round robins: 1
- Pitch check: 71/72 within 35 cents of the root, 0 low-confidence, 1 flagged
- Leading silence skipped: mean 2.0 ms, max 3.1 ms
- Flagged samples:
  - `Cinematic_D7_91.wav` root 86, detected 1200.8 Hz (38.0655 cents, conf 0.62)

### Damped (`Piano/Damped`)

- Samples: 72, 66.1 MB, roots 24-95 (C1-B6 with C4 = 60)
- File-name octave convention: C5 = 60 (FL Studio)
- Velocity layers: 1 (91), round robins: 1
- Pitch check: 72/72 within 35 cents of the root, 0 low-confidence, 0 flagged
- Leading silence skipped: mean 0.6 ms, max 1.5 ms

### Dreams (`Piano/Dreams`)

- Samples: 72, 70.9 MB, roots 24-95 (C1-B6 with C4 = 60)
- File-name octave convention: C5 = 60 (FL Studio)
- Velocity layers: 1 (91), round robins: 1
- Pitch check: 72/72 within 35 cents of the root, 0 low-confidence, 0 flagged
- Leading silence skipped: mean 2.5 ms, max 3.9 ms

### Eternal (`Piano/Eternal`)

- Samples: 72, 59.5 MB, roots 24-95 (C1-B6 with C4 = 60)
- File-name octave convention: C5 = 60 (FL Studio)
- Velocity layers: 1 (91), round robins: 1
- Pitch check: 72/72 within 35 cents of the root, 0 low-confidence, 0 flagged
- Leading silence skipped: mean 3.3 ms, max 5.7 ms

### Felt (`Piano/Felt`)

- Samples: 72, 62.2 MB, roots 24-95 (C1-B6 with C4 = 60)
- File-name octave convention: C5 = 60 (FL Studio)
- Velocity layers: 1 (91), round robins: 1
- Pitch check: 72/72 within 35 cents of the root, 0 low-confidence, 0 flagged
- Leading silence skipped: mean 1.1 ms, max 2.8 ms

### Old School (`Piano/Old School`)

- Samples: 72, 72.0 MB, roots 24-95 (C1-B6 with C4 = 60)
- File-name octave convention: C5 = 60 (FL Studio)
- Velocity layers: 1 (91), round robins: 1
- Pitch check: 72/72 within 35 cents of the root, 0 low-confidence, 0 flagged
- Leading silence skipped: mean 0.4 ms, max 1.6 ms

### Purify (`Piano/Purify`)

- Samples: 72, 80.3 MB, roots 24-95 (C1-B6 with C4 = 60)
- File-name octave convention: C5 = 60 (FL Studio)
- Velocity layers: 1 (91), round robins: 1
- Pitch check: 69/72 within 35 cents of the root, 2 low-confidence, 1 flagged
- Leading silence skipped: mean 1.3 ms, max 2.5 ms
- Flagged samples:
  - `Purify_A#7_91.wav` root 94, detected 1912.6 Hz (43.9762 cents, conf 0.66)

### Space (`Piano/Space`)

- Samples: 72, 56.0 MB, roots 24-95 (C1-B6 with C4 = 60)
- File-name octave convention: C5 = 60 (FL Studio)
- Velocity layers: 1 (91), round robins: 1
- Pitch check: 72/72 within 35 cents of the root, 0 low-confidence, 0 flagged
- Leading silence skipped: mean 3.3 ms, max 7.0 ms

### Undistinguished (`Piano/Undistingurshed`)

- Samples: 72, 50.9 MB, roots 24-95 (C1-B6 with C4 = 60)
- File-name octave convention: C5 = 60 (FL Studio)
- Velocity layers: 1 (91), round robins: 1
- Pitch check: 65/72 within 35 cents of the root, 0 low-confidence, 7 flagged
- Leading silence skipped: mean 2.7 ms, max 7.7 ms
- Flagged samples:
  - `Undistingurshed_A#7_91.wav` root 94, detected 1948.5 Hz (76.1296 cents, conf 0.94)
  - `Undistingurshed_A7_91.wav` root 93, detected 1840.8 Hz (77.7041 cents, conf 0.92)
  - `Undistingurshed_B7_91.wav` root 95, detected 2066.5 Hz (77.8961 cents, conf 0.95)
  - `Undistingurshed_F#7_91.wav` root 90, detected 1522.3 Hz (48.7747 cents, conf 0.98)
  - `Undistingurshed_F7_91.wav` root 89, detected 1436.4 Hz (48.2351 cents, conf 0.98)
  - `Undistingurshed_G#7_91.wav` root 92, detected 1738.1 Hz (78.3017 cents, conf 0.89)
  - `Undistingurshed_G7_91.wav` root 91, detected 1613.3 Hz (49.3123 cents, conf 0.98)

## Plucks (`Plucks`)

### Classic Marimba (`Plucks/Classic marimba`)

- Samples: 72, 48.7 MB, roots 24-95 (C1-B6 with C4 = 60)
- File-name octave convention: C5 = 60 (FL Studio)
- Velocity layers: 1 (91), round robins: 1
- Pitch check: 72/72 within 35 cents of the root, 0 low-confidence, 0 flagged
- Leading silence skipped: mean 0.3 ms, max 0.7 ms

### Cliquer (`Plucks/Cliquer`)

- Samples: 72, 48.8 MB, roots 24-95 (C1-B6 with C4 = 60)
- File-name octave convention: C5 = 60 (FL Studio)
- Velocity layers: 1 (91), round robins: 1
- Pitch check: 61/72 within 35 cents of the root, 0 low-confidence, 11 flagged
- Leading silence skipped: mean 2.4 ms, max 2.5 ms
- Flagged samples:
  - `Cliquer_A#2_91.wav` root 34, detected 65.2 Hz (195.456 cents, conf 1.00)
  - `Cliquer_A2_91.wav` root 33, detected 65.0 Hz (287.893 cents, conf 1.00)
  - `Cliquer_B2_91.wav` root 35, detected 65.0 Hz (89.3757 cents, conf 1.00)
  - `Cliquer_C#2_91.wav` root 25, detected 65.3 Hz (-103.276 cents, conf 1.00)
  - `Cliquer_D#2_91.wav` root 27, detected 65.2 Hz (-306.485 cents, conf 1.00)
  - `Cliquer_D2_91.wav` root 26, detected 65.1 Hz (-209.279 cents, conf 1.00)
  - `Cliquer_E2_91.wav` root 28, detected 65.0 Hz (-410.543 cents, conf 1.00)
  - `Cliquer_F#2_91.wav` root 30, detected 65.2 Hz (593.855 cents, conf 1.00)
  - `Cliquer_F2_91.wav` root 29, detected 65.2 Hz (-506.089 cents, conf 1.00)
  - `Cliquer_G#2_91.wav` root 32, detected 65.0 Hz (389.728 cents, conf 1.00)
  - `Cliquer_G2_91.wav` root 31, detected 65.1 Hz (491.709 cents, conf 1.00)

### Dirt (`Plucks/Dirt`)

- Samples: 72, 57.6 MB, roots 24-95 (C1-B6 with C4 = 60)
- File-name octave convention: C5 = 60 (FL Studio)
- Velocity layers: 1 (91), round robins: 1
- Pitch check: 72/72 within 35 cents of the root, 0 low-confidence, 0 flagged
- Leading silence skipped: mean 2.2 ms, max 2.5 ms

### Marimba (`Plucks/Marimba`)

- Samples: 72, 57.3 MB, roots 24-95 (C1-B6 with C4 = 60)
- File-name octave convention: C5 = 60 (FL Studio)
- Velocity layers: 1 (91), round robins: 1
- Pitch check: 34/72 within 35 cents of the root, 5 low-confidence, 33 flagged
- Leading silence skipped: mean 8.2 ms, max 36.4 ms
- Flagged samples:
  - `Marimba_A#2_91.wav` root 34, detected 30.3 Hz (65.8431 cents, conf 0.94)
  - `Marimba_A#3_91.wav` root 46, detected 59.9 Hz (46.6699 cents, conf 0.99)
  - `Marimba_A#4_91.wav` root 58, detected 119.3 Hz (39.8394 cents, conf 0.83)
  - `Marimba_A2_91.wav` root 33, detected 29.7 Hz (130.463 cents, conf 0.90)
  - `Marimba_A3_91.wav` root 45, detected 57.0 Hz (62.9807 cents, conf 0.98)
  - `Marimba_B2_91.wav` root 35, detected 32.4 Hz (84.2318 cents, conf 0.96)
  - `Marimba_B3_91.wav` root 47, detected 63.9 Hz (60.8915 cents, conf 0.98)
  - `Marimba_B4_91.wav` root 59, detected 126.1 Hz (36.6626 cents, conf 0.93)
  - `Marimba_C#2_91.wav` root 25, detected 18.7 Hz (127.864 cents, conf 0.87)
  - `Marimba_C#3_91.wav` root 37, detected 36.6 Hz (94.3385 cents, conf 0.94)
  - `Marimba_C#4_91.wav` root 49, detected 70.8 Hz (37.8344 cents, conf 0.95)
  - `Marimba_C2_91.wav` root 24, detected 17.6 Hz (127.045 cents, conf 0.84)
  - `Marimba_C3_91.wav` root 36, detected 34.2 Hz (79.5371 cents, conf 0.95)
  - `Marimba_C4_91.wav` root 48, detected 67.9 Hz (64.6943 cents, conf 0.99)
  - `Marimba_D#2_91.wav` root 27, detected 21.3 Hz (161.434 cents, conf 0.84)
  - `Marimba_D#3_91.wav` root 39, detected 41.5 Hz (114.335 cents, conf 0.92)
  - `Marimba_D#4_91.wav` root 51, detected 79.9 Hz (45.6398 cents, conf 0.94)
  - `Marimba_D2_91.wav` root 26, detected 20.1 Hz (157.34 cents, conf 0.81)
  - `Marimba_D3_91.wav` root 38, detected 39.1 Hz (109.88 cents, conf 0.93)
  - `Marimba_D4_91.wav` root 50, detected 75.5 Hz (48.1052 cents, conf 0.96)
  - `Marimba_E2_91.wav` root 28, detected 21.4 Hz (67.87 cents, conf 0.90)
  - `Marimba_E3_91.wav` root 40, detected 42.5 Hz (51.6398 cents, conf 0.97)
  - `Marimba_E4_91.wav` root 52, detected 85.0 Hz (53.2311 cents, conf 0.81)
  - `Marimba_F#2_91.wav` root 30, detected 24.5 Hz (103.413 cents, conf 0.90)
  - `Marimba_F#3_91.wav` root 42, detected 48.2 Hz (71.963 cents, conf 0.99)
  - `Marimba_F#4_91.wav` root 54, detected 90.0 Hz (-48.3071 cents, conf 0.81)
  - `Marimba_F2_91.wav` root 29, detected 23.2 Hz (105.919 cents, conf 0.93)
  - `Marimba_F3_91.wav` root 41, detected 45.5 Hz (69.8751 cents, conf 0.98)
  - `Marimba_G#2_91.wav` root 32, detected 28.0 Hz (134.225 cents, conf 0.85)
  - `Marimba_G#3_91.wav` root 44, detected 54.3 Hz (76.9069 cents, conf 0.97)
  - `Marimba_G2_91.wav` root 31, detected 25.9 Hz (95.0114 cents, conf 0.92)
  - `Marimba_G3_91.wav` root 43, detected 51.1 Hz (73.1901 cents, conf 0.98)
  - `Marimba_G4_91.wav` root 55, detected 95.2 Hz (-50.9594 cents, conf 0.81)

### Metal (`Plucks/Metal`)

- Samples: 72, 76.3 MB, roots 24-95 (C1-B6 with C4 = 60)
- File-name octave convention: C5 = 60 (FL Studio)
- Velocity layers: 1 (91), round robins: 1
- Pitch check: 71/72 within 35 cents of the root, 0 low-confidence, 1 flagged
- Leading silence skipped: mean 1.9 ms, max 2.6 ms
- Flagged samples:
  - `Metal_G2_91.wav` root 31, detected 48.0 Hz (-35.2487 cents, conf 0.95)

### Phonia (`Plucks/Phonia`)

- Samples: 72, 70.6 MB, roots 24-95 (C1-B6 with C4 = 60)
- File-name octave convention: C5 = 60 (FL Studio)
- Velocity layers: 1 (91), round robins: 1
- Pitch check: 72/72 within 35 cents of the root, 0 low-confidence, 0 flagged
- Leading silence skipped: mean 1.2 ms, max 2.0 ms

## Problems

None: every file was readable and every root note resolved.
