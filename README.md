# MyBand

**MyBand** est une station audionumérique (DAW) libre, simple et multiplateforme, dont l'interface et le fonctionnement s'inspirent de GarageBand pour iPad / iPhone.

- Pistes **audio** (enregistrement micro/guitare) et pistes **d'instrument MIDI**
- Hébergement de plugins **VST3**, **Audio Unit** (macOS) et **LV2** (et LADSPA sous Linux), pour les instruments comme pour les effets
- 7 **instruments intégrés** utilisables sans aucun plugin : piano, piano électrique, orgue, synthé lead, nappe, basse, batterie
- **Bibliothèque de boucles** : catégories, recherche, pré-écoute au tempo du morceau, glisser-déposer. Les boucles audio sont calées sur le tempo et les boucles MIDI importées en notes éditables. Les Apple Loops installées peuvent être ajoutées.
- **Piano roll** classique : crayon, déplacement, redimensionnement, sélection rectangle, quantification, vélocité, transposition
- **Clavier à l'écran** façon « Touch Instrument » et entrée MIDI matérielle
- Régions **bouclables** (on les étire pour les répéter), coupe, duplication, décalage
- Cycle, métronome, envois **réverbération** et **écho** par piste, mute/solo, panoramique
- Annuler / rétablir illimité
- **Export du mixage** en WAV, AIFF ou FLAC (24 bits), aussi en ligne de commande

## Compilation

Prérequis : CMake ≥ 3.22, un compilateur C++17 (Xcode 12.4+, Visual Studio 2019+, GCC 9+/Clang 10+).

```bash
git clone --recursive https://github.com/pilali/MyBand.git
cd MyBand
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
```

Si vous avez déjà cloné sans `--recursive` : `git submodule update --init`.

Sous Linux, installez d'abord les dépendances de JUCE :

```bash
sudo apt install libasound2-dev libjack-jackd2-dev libfreetype-dev libfontconfig1-dev \
  libx11-dev libxcomposite-dev libxcursor-dev libxext-dev libxinerama-dev libxrandr-dev \
  libxrender-dev libgl1-mesa-dev libcurl4-openssl-dev
```

L'application se trouve dans `build/MyBand_artefacts/Release/`.

## Utilisation

| Action | Comment |
|---|---|
| Ajouter une piste | bouton **+** sous les pistes |
| Ajouter une boucle | bouton Boucles (ou **L**), puis glisser une boucle sur une piste ou dans le vide |
| Éditer une région MIDI | double-clic sur la région (ou **E**) |
| Créer une région MIDI | double-clic sur une piste d'instrument vide |
| Étirer / boucler une région | tirer son bord droit (les boucles se répètent) |
| Changer d'instrument, ajouter des effets | clic sur l'icône de la piste, ou **B** |
| Plugins | Réglages ⚙ → Gestionnaire de plugins → Options / Scanner… |
| Lecture / stop · enregistrer · début | **Espace** · **R** · **Entrée** |
| Cycle · métronome · clavier | **C** · **K** · **P** |
| Dupliquer · couper à la tête de lecture | **Cmd+D** · **Cmd+T** |
| Tempo | glisser verticalement sur le tempo de l'écran LCD, ou double-clic |
| Zoom | Cmd + molette, ou pincement sur le trackpad |
| Exporter | Morceaux → Exporter le mixage (**Cmd+E**) |

L'enregistrement se fait sur la **piste sélectionnée** (audio : première entrée de la carte son ; MIDI : clavier à l'écran et claviers MIDI branchés).

Export sans interface :

```bash
MyBand --export morceau.myband mixage.wav
```

### Bibliothèque de boucles

Au premier lancement, MyBand génère un petit pack de boucles de démonstration dans `~/Music/MyBand/Boucles` (Musique/MyBand/Boucles). On peut ajouter n'importe quel dossier (bouton *Dossiers…*). La catégorie d'une boucle est le nom de son dossier, et son tempo est lu dans le nom du fichier (`Mon groove 96bpm.wav`) ou dans ses métadonnées (Apple Loops, ACID).

## Fichiers

Un morceau est un fichier XML `.myband`. Les fichiers audio sont référencés par leur chemin. Les prises enregistrées vont dans le dossier `<morceau> - Audio` à côté du morceau, ou dans `~/Music/MyBand/Enregistrements` tant qu'il n'a pas été enregistré.

## Limites actuelles / feuille de route

- Calage au tempo par **rééchantillonnage** (la hauteur suit le tempo, comme une platine). Prochaine étape : un vrai time-stretch avec Rubber Band (GPL).
- Tempo fixe pour tout le morceau (pas d'automation de tempo)
- Pas d'automation de paramètres ni de table de mixage dédiée
- Pas de « Live Loops », de batteur virtuel ni d'Smart Instruments
- VST2 non pris en charge (SDK plus distribué par Steinberg)
- Les plugins sont scannés dans le processus de l'application : un plugin défectueux peut la faire planter pendant le scan (il est alors mis de côté au scan suivant)

## Licence

MyBand est distribué sous **GNU AGPL v3** (voir `LICENSE`), licence imposée par la version open source de [JUCE](https://juce.com). Voir `docs/ARCHITECTURE.md` pour l'organisation du code.
