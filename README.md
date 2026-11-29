# MyBand

**MyBand** est une station audionumérique (DAW) libre, simple et multiplateforme, dont l'interface et le fonctionnement s'inspirent de GarageBand pour iPad / iPhone.

- Pistes **audio** (enregistrement micro/guitare) et pistes **d'instrument MIDI**
- Hébergement de plugins **VST3**, **Audio Unit** (macOS) et **LV2** (et LADSPA sous Linux), pour les instruments comme pour les effets
- Interfaces **modgui** (MOD Devices) des plugins LV2 : la pédale s'affiche comme sur MOD, avec ses afficheurs (accordeur, vumètres…), et son footswitch commande le bypass de l'effet. Un bouton permet de revenir à l'interface propre au plugin.
- **Fichiers des plugins** (modèles AIDA-X ou NAM, IR…) : choisis sous la pédale parmi ceux du projet et des dossiers `user-files` d'une installation MOD (MODEP…), ou avec « Parcourir… ». Le fichier est copié dans `<morceau> - Fichiers`, à côté du morceau, et suit le morceau lors d'un « Enregistrer sous ».
- 7 **instruments intégrés** utilisables sans aucun plugin : piano, piano électrique, orgue, synthé lead, nappe, basse, batterie
- **Batteur virtuel** : 7 batteurs aux styles différents (pop rock, funk, hip-hop, électro, jazz, ballade, hard rock) qui jouent automatiquement des régions de batterie, et 6 kits acoustiques ou électroniques. Voir plus bas.
- **Bibliothèque de boucles** : catégories, recherche, pré-écoute au tempo du morceau, glisser-déposer. Les boucles audio sont calées sur le tempo et les boucles MIDI importées en notes éditables. Les Apple Loops installées peuvent être ajoutées.
- **Piano roll** classique : crayon, déplacement, redimensionnement, sélection rectangle, quantification, vélocité, transposition
- **Clavier à l'écran** façon « Touch Instrument » et entrée MIDI matérielle. Volet ouvert, le clavier de l'ordinateur joue aussi (AZERTY) : Q à M = Do à Mi, Z E T Y U O P = dièses, W / X = octave − / +, Échap ferme le volet
- Régions **bouclables** (on les étire pour les répéter), coupe, duplication, décalage
- **Parties du morceau**, comme dans GarageBand iOS : un morceau commence par une partie de 8 mesures. Le bouton **+** au bout de la règle ouvre le panneau des parties : longueur de chacune, ajout, duplication et suppression (avec leur contenu), réorganisation par glisser-déposer. Choisir une partie fait tourner la lecture en boucle sur elle ; « Toutes les parties » joue le morceau entier. La dernière partie s'allonge d'elle-même quand on enregistre ou dépose du contenu au-delà.
- Cycle, métronome, envois **réverbération** et **écho** par piste, mute/solo, panoramique
- **Limiteur automatique** sur chaque piste et sur la sortie, comme dans GarageBand iOS : un mixage qui pousse ne sature jamais (désactivable dans les Réglages)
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
  libxrender-dev libgl1-mesa-dev libcurl4-openssl-dev ladspa-sdk \
  libgtk-3-dev libwebkit2gtk-4.1-dev
```

Sous Windows, les interfaces modgui utilisent WebView2 : installez le paquet NuGet `Microsoft.Web.WebView2` (voir la CI) et indiquez son dossier avec `-DJUCE_WEBVIEW2_PACKAGE_LOCATION=…`, sinon MyBand se compile sans modgui.

Sous Windows, MyBand prend en charge les pilotes ASIO grâce au SDK ASIO de Steinberg, utilisé sous sa licence GPLv3. CMake le télécharge automatiquement depuis le site de Steinberg (empreinte vérifiée). Hors ligne, indiquez un SDK déjà extrait avec `-DMYBAND_ASIO_SDK_DIR=…/ASIOSDK`, ou désactivez ASIO avec `-DMYBAND_WITH_ASIO=OFF`. Le choix du pilote, de la fréquence, de la taille de tampon, des canaux et l'accès au panneau de contrôle du pilote se font dans les réglages audio.

GTK et WebKitGTK ne servent qu'à la compilation : à l'exécution, ils sont chargés s'ils sont présents (sinon les interfaces modgui sont simplement indisponibles). LADSPA est désactivé si `ladspa.h` est absent.

### Android

Le CMake de JUCE ne sait pas produire d'application Android : `android/generate.py` écrit un projet Projucer (sources de `Source/`, sans hébergement de plugins ni navigateur intégré) et en tire, avec le Projucer de JUCE, un projet Gradle dans `android/Builds/Android`. La CI construit ainsi l'APK (arm64, Android 8 ou plus) ; voir le job `android` de `.github/workflows/build.yml`.

```bash
cmake -S libs/JUCE -B build-projucer -DJUCE_BUILD_EXTRAS=ON && cmake --build build-projucer --target Projucer
python3 android/generate.py --projucer <chemin du Projucer>
cd android/Builds/Android && ./gradlew assembleRelease_Release   # SDK Android, NDK 28.1, Java 17
```

Sur Android : pas de plugins tiers (instruments et effets intégrés seulement), morceaux, enregistrements et exports dans le dossier de l'application (l'export propose de partager le fichier), import de fichiers audio ou MIDI par le sélecteur de documents, appui long à la place du clic droit, autorisation du micro demandée au premier lancement. Sans clé de signature fournie à la CI (secrets `ANDROID_KEYSTORE_BASE64`, `ANDROID_KEYSTORE_PASSWORD`, `ANDROID_KEY_ALIAS`, `ANDROID_KEY_PASSWORD`), l'APK est signé avec une clé de débogage différente à chaque série : désinstaller la version précédente avant d'installer la nouvelle.

Quelques défauts de JUCE dans l'hébergement LV2 et le navigateur intégré sous Linux sont corrigés par les fichiers de `patches/`, appliqués automatiquement au sous-module par CMake.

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

L'enregistrement se fait sur la **piste sélectionnée** (audio : l'entrée choisie dans les réglages de la piste, mono ou paire stéréo de l'interface, la première par défaut ; MIDI : clavier à l'écran et claviers MIDI branchés). Les prises sont recalées de la latence annoncée par le pilote ; une correction manuelle se règle dans les réglages audio.

Pour enregistrer **plusieurs pistes à la fois** (une batterie multimicro, un groupe…), armez-les avec leur bouton rond : toutes les pistes armées enregistrent ensemble, chacune sur son entrée (pistes audio) ou depuis les claviers MIDI (pistes d'instrument). Sans piste armée, c'est la piste sélectionnée qui enregistre.

Chaque piste peut sortir sur le **mixage principal** ou sur une **paire de sorties séparée** de l'interface audio (réglages de la piste, « Sortie »), après son volume et son panoramique : retours casque, console externe… La paire du mixage principal se choisit dans les réglages audio. L'export du morceau mixe toutes les pistes, sorties séparées comprises. Tout cela vaut pour tous les systèmes (ASIO et WASAPI sous Windows, Core Audio sous macOS, ALSA et JACK sous Linux, Android).

Export sans interface :

```bash
MyBand --export morceau.myband mixage.wav
```

### Batteur virtuel

Bouton **+** → *Batteur virtuel*. Une piste jaune apparaît avec une région qui couvre le morceau. Double-cliquez sur la région pour ouvrir l'éditeur du batteur :

- **choix du batteur** : Léo (pop rock), Maya (funk & soul), Sam (hip-hop), Inès (électro / house), Hugo (jazz), Nora (ballade / folk), Max (hard rock). Chacun a son placement (en avant ou en arrière du temps), ses notes fantômes, ses syncopes, ses fills et son kit ;
- **pavé** *Simple ↔ Complexe* / *Doux ↔ Fort* ;
- **fills**, **swing**, **placement**, **humanisation**, **percussions** (tambourin, shaker, claps, cloche), **cymbale** (automatique, charleston ou ride) ;
- **kit** : Batterie (studio), Vintage, Jazz (balais), Lo-Fi, Boîte à rythmes 808, Boîte à rythmes Électro. On peut aussi choisir un plugin de batterie General MIDI dans les réglages de piste ;
- **Nouvelle variation** : le batteur rejoue la partie autrement ;
- **Convertir en région MIDI** : fige les notes pour les éditer dans le piano roll.

La partie s'adapte au **tempo** et à la **signature**. Les mesures simples (2/4, 3/4, 4/4, 5/4, 7/4…), composées (6/8, 9/8, 12/8) et asymétriques (5/8, 7/8 en 2+2+3…) ont chacune leur placement de grosse caisse et de caisse claire. Le batteur répète son groove avec de petites variations, joue un fill toutes les 4 ou 8 mesures (selon le réglage) et à la fin de chaque région, puis un crash au début de la phrase suivante. Étirer, déplacer ou couper une région la fait rejouer.

`MyBandTests` affiche les grooves générés sous forme de grilles et vérifie leurs invariants.

### Bibliothèque de boucles

Au premier lancement, MyBand génère un petit pack de boucles de démonstration dans `~/Music/MyBand/Boucles` (Musique/MyBand/Boucles). On peut ajouter n'importe quel dossier (bouton *Dossiers…*). La catégorie d'une boucle est le nom de son dossier, et son tempo est lu dans le nom du fichier (`Mon groove 96bpm.wav`) ou dans ses métadonnées (Apple Loops, ACID).

## Fichiers

Un morceau est un fichier XML `.myband`. Les fichiers audio sont référencés par leur chemin. Les prises enregistrées vont dans le dossier `<morceau> - Audio` à côté du morceau, ou dans `~/Music/MyBand/Enregistrements` tant qu'il n'a pas été enregistré.

## Limites actuelles / feuille de route

- Calage au tempo par **rééchantillonnage** (la hauteur suit le tempo, comme une platine). Prochaine étape : un vrai time-stretch avec Rubber Band (GPL).
- Tempo fixe pour tout le morceau (pas d'automation de tempo)
- Pas d'automation de paramètres ni de table de mixage dédiée
- Pas de « Live Loops » ni de Smart Instruments
- Batteur virtuel : les kits intégrés sont synthétisés (pas d'échantillons), donc moins réalistes qu'un kit échantillonné. Pour un son acoustique réaliste, utilisez un plugin de batterie General MIDI (par exemple DrumGizmo en LV2). Les régions de batteur ne suivent pas encore le rythme d'une autre piste (basse…).
- VST2 non pris en charge (SDK plus distribué par Steinberg)
- Les plugins sont scannés dans le processus de l'application : un plugin défectueux peut la faire planter pendant le scan (il est alors mis de côté au scan suivant)
- Plugins LV2 qui exigent une taille de bloc fixe ou une puissance de 2 (`buf-size:fixedBlockLength`, `powerOf2BlockLength`, fréquent chez MOD) : refusés au chargement
- modgui sous Windows : nécessite le runtime WebView2 (présent sur Windows 10 et 11 à jour)

### Diagnostic

- `MyBand --test-plugins [filtre] [--editors]` charge chaque plugin connu, le fait jouer quelques blocs et sauve son état (et ouvre son éditeur avec `--editors`). La dernière ligne affichée avant un crash désigne le plugin fautif.
- `MyBand --test-modgui <filtre>` ouvre tour à tour l'interface modgui des plugins dont le nom contient le filtre et affiche les erreurs de la page.
- `MyBand --modgui-json <uri>` affiche la description du plugin au format de mod-ui.
- `MyBand --test-plugin-files <dossier> <uri> <fichier>` vérifie le rangement d'un fichier de plugin dans le projet (import, « Enregistrer sous », rechargement), dans un dossier de test.

## Licence

MyBand est distribué sous **GNU AGPL v3** (voir `LICENSE`), licence imposée par la version open source de [JUCE](https://juce.com). Voir `docs/ARCHITECTURE.md` pour l'organisation du code.

Le moteur d'affichage des modgui (`Resources/modgui`, hors `myband/`) provient de [mod-ui](https://github.com/mod-audio/mod-ui) (MOD Audio, AGPL v3), avec jQuery, mustache.js et sprintf.js sous leurs licences respectives.

Les binaires Windows incluent le SDK ASIO de Steinberg Media Technologies GmbH, utilisé sous l'option GPLv3 de sa double licence (compatible avec l'AGPL v3 selon la section 13 des deux licences). ASIO est une marque déposée de Steinberg Media Technologies GmbH.
