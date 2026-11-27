# Architecture

```
Source/
├── Main.cpp                 Application JUCE, création des services, mode --export
├── Utf8.h                   littéral "texte"_u (les chaînes accentuées doivent passer par lui)
├── Model/
│   ├── Ids.h                identifiants du ValueTree
│   └── Project.*            le morceau : ValueTree + UndoManager, opérations d'édition, sauvegarde XML
├── Engine/
│   ├── AudioEngine.*        transport, rendu temps réel et hors-ligne, enregistrement, pré-écoute
│   ├── AudioClipCache.*     décodage, rééchantillonnage (calage tempo), formes d'onde
│   ├── BuiltinInstrument.*  instruments synthétisés intégrés (AudioProcessor)
│   ├── PluginHost.*         VST3/AU/LV2 : scan, instanciation, fenêtres d'édition
│   └── ModGui.*             interfaces modgui des plugins LV2 (navigateur intégré + modgui.js)
├── Drummer/
│   ├── DrummerStyles.*      les batteurs (personnalités) et les kits
│   ├── DrummerGenerator.*   génération déterministe des notes (mesure, groove, fills, humanisation)
│   └── DrummerManager.*     régénère les régions de batteur quand le modèle change
├── Library/
│   └── LoopLibrary.*        scan des dossiers de boucles, lecture MIDI, pack de démo
└── UI/
    ├── MainComponent.*      mise en page, menus, raccourcis, fichiers, export
    ├── ControlBar.*         transport, écran LCD, métronome, cycle, volume général
    ├── ArrangeView.*        en-têtes de piste, règle, régions (glisser, étirer, boucler, déposer)
    ├── PianoRoll.*          éditeur de notes
    ├── LoopBrowser.*        navigateur de boucles
    ├── DrummerEditor.*      éditeur du batteur (cartes, pavé XY, réglages)
    ├── TrackInspector.*     instrument / effets / réglages de piste + clavier à l'écran
    └── Theme.*              couleurs, look & feel, icônes vectorielles
```

## Modèle

Tout l'état du morceau est un `juce::ValueTree` (voir `Ids.h`). L'interface le modifie avec l'`UndoManager` du projet, ce qui donne annuler/rétablir et la sauvegarde XML. Les temps sont exprimés en **temps** (noires), jamais en secondes.

Une région possède `start`, `length`, `offset` (décalage dans son contenu), `looped` et `contentLength` (longueur du motif répété). Une région audio référence un `file` et éventuellement `sourceBpm` (boucle calée au tempo). Une région MIDI contient des `NOTE` dont le `start` est relatif au contenu.

## Moteur

`AudioEngine` écoute le ValueTree. À chaque changement structurel, il compile de façon asynchrone un **snapshot** immuable (régions en échantillons, événements MIDI triés), crée hors verrou les processeurs manquants, puis échange les pointeurs sous `graphLock`. Le thread audio ne lit jamais le ValueTree. Les réglages continus (volume, pan, mute, solo, envois) passent par des atomiques et ne déclenchent pas de recompilation.

Chaîne d'une piste : régions audio ou événements MIDI → instrument (pistes MIDI) → effets → limiteur de piste → volume/pan → bus master, avec envois vers la réverbération et l'écho (croche pointée, ping-pong) → volume général → limiteur de sortie.

Les limiteurs automatiques (`Engine/Limiter.h`, désactivables dans le menu Réglages, propriété `autoLimiter` du morceau) évitent la saturation sans réglage, comme dans GarageBand iOS : anticipation de 1 ms par piste (plafond −0,3 dBFS, avant le fader, donc aussi avant les envois) et de 1,5 ms en sortie (plafond −1 dBFS). Le gain est le minimum glissant du gain nécessaire sur la fenêtre d'anticipation, lissé par une moyenne glissante de même longueur : la réduction atteint sa valeur au moment exact où la crête sort du retard, le plafond n'est donc jamais dépassé, et un signal sous le plafond ressort intact. Pas d'allocation : la fréquence d'échantillonnage peut changer depuis le thread audio.

L'export hors-ligne retire le callback du périphérique audio, puis appelle le même `renderBlock` sur un thread de travail (plugins en mode `setNonRealtime`). Le rendu temps réel et l'export sont donc identiques, au métronome et à la pré-écoute près.

## Plugins LV2 et modgui

Les dossiers LV2 du dernier scan (et `LV2_PATH`) sont rechargés au démarrage : JUCE ne connaît sinon que ses dossiers par défaut. Les correctifs de `patches/` (appliqués à JUCE par CMake) rendent l'hébergement LV2 plus robuste : ports non connectés reliés à des tampons muets, extensions déclarées mais absentes, worker synchronisé avec la destruction des instances, `log:log` toujours fourni.

Une interface modgui est affichée dans un `WebBrowserComponent`. `ModGui` lit la description du plugin avec son propre monde lilv et la sert au format JSON de mod-ui (`/effect/get`), avec les fichiers du modgui (`/effect/file/…`, `/resources/…`) et les fichiers embarqués de `Resources/modgui`. La page (`myband/bridge.js`) instancie la classe `GUI` de modgui.js et échange des événements avec l'éditeur : les changements de contrôles deviennent des valeurs de paramètres JUCE (identifiant `sym:<symbole>`, ou `des:<uri>` pour les paramètres patch), et l'éditeur renvoie à la page, 30 fois par seconde, les valeurs modifiées ailleurs.

L'éditeur se branche aussi sur le plugin comme une interface LV2 (`LV2PluginFormat::attachExternalUi`, ajouté à JUCE par `patches/`) : il reçoit les valeurs des ports de sortie (afficheurs) et les `patch:Set` du plugin, et lui écrit des messages patch sur son port atom de contrôle (paramètres fichier `atom:Path`).

Fichiers des plugins : un fichier choisi est copié dans `Project::getPluginFilesFolder()` (« <morceau> - Fichiers ») et mémorisé dans la propriété `pluginFiles` du nœud du plugin (JSON uri → chemin relatif à ce dossier). `PluginHost::createProcessor` le renvoie au plugin après `prepareToPlay`, et `Project::saveTo` recopie ces fichiers quand le morceau change de dossier.

## Batteur virtuel

Une région de batteur est une région MIDI qui porte la propriété `drummer` et ses réglages (`complexity`, `loudness`, `fills`, `swing`, `feel`, `humanize`, `percussion`, `cymbal`, `seed`). `DrummerManager` régénère ses notes dès qu'un réglage, la position, la longueur, le tempo ou la signature change. Les notes sont écrites hors de l'`UndoManager` : la génération est déterministe, donc annuler un réglage redonne le même jeu.

Le générateur (`DrummerGenerator.cpp`) travaille en doubles-croches :

1. **Mesure.** `Meter::analyse` découpe la mesure en pulsations (noires, noires pointées en mesure composée, groupes de 2 ou 3 croches en mesure asymétrique), regroupées en cellules *appui / contretemps / faible*. C'est ce qui place grosse caisse et caisse claire dans n'importe quelle signature.
2. **Motif de région.** Il est tiré une fois par région à partir de la graine : grosses caisses syncopées pondérées, notes fantômes, charleston ouvert, micro-placement de chaque position. Un batteur répète son groove, et c'est ce qui le rend crédible.
3. **Variations et fills.** Chaque mesure ajoute de petites variations (une mesure sur deux), et les fills tombent en fin de phrase et de région : figures rythmiques, descente de toms ou roulement électronique, grosse caisse dessous, crash à la mesure suivante.
4. **Humanisation.** Placement propre au style et à chaque instrument, imprécision gaussienne, fills légèrement pressés, nuances et accents. Le swing décale les croches ou les doubles-croches paires.

## Parties du morceau

`Model/SongSections` : nœud `SECTIONS` du projet, une `SECTION` (nom, longueur en mesures) par partie, à la suite depuis la mesure 1. Les longueurs sont en mesures pour suivre les changements de signature ; les régions restent en temps. Chaque opération (longueur, ajout, duplication, suppression, déplacement) est une transaction d'annulation : les régions à cheval sur une limite concernée sont d'abord coupées (`Project::splitRegion`), puis les régions de chaque partie sont déplacées, copiées ou supprimées avec elle. Choisir une partie règle le cycle exactement sur elle (`getSelectedIndex` compare le cycle aux limites des parties : pas d'état en plus, et le cycle suit la partie quand elle change de longueur ou de place). `AutoExtender` allonge la dernière partie quand une région dépasse la fin du morceau, sauf pendant une opération sur les parties et pendant une annulation. Les morceaux antérieurs reçoivent à l'ouverture une partie couvrant leur contenu (8 mesures au moins). L'export va jusqu'à la fin de la dernière partie.

Interface : bande des parties en haut de la règle (clic : choisir, re-clic : toutes, clic droit : renommer, dupliquer, supprimer, double-clic : panneau), zone grisée au-delà de la fin, et `UI/SectionsPanel` dans une bulle (`CallOutBox`) ouverte par le « + » au bout de la règle.
