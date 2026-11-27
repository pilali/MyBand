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
│   └── PluginHost.*         VST3/AU/LV2 : scan, instanciation, fenêtres d'édition
├── Library/
│   └── LoopLibrary.*        scan des dossiers de boucles, lecture MIDI, pack de démo
└── UI/
    ├── MainComponent.*      mise en page, menus, raccourcis, fichiers, export
    ├── ControlBar.*         transport, écran LCD, métronome, cycle, volume général
    ├── ArrangeView.*        en-têtes de piste, règle, régions (glisser, étirer, boucler, déposer)
    ├── PianoRoll.*          éditeur de notes
    ├── LoopBrowser.*        navigateur de boucles
    ├── TrackInspector.*     instrument / effets / réglages de piste + clavier à l'écran
    └── Theme.*              couleurs, look & feel, icônes vectorielles
```

## Modèle

Tout l'état du morceau est un `juce::ValueTree` (voir `Ids.h`). L'interface le modifie avec l'`UndoManager` du projet, ce qui donne annuler/rétablir et la sauvegarde XML. Les temps sont exprimés en **temps** (noires), jamais en secondes.

Une région possède `start`, `length`, `offset` (décalage dans son contenu), `looped` et `contentLength` (longueur du motif répété). Une région audio référence un `file` et éventuellement `sourceBpm` (boucle calée au tempo). Une région MIDI contient des `NOTE` dont le `start` est relatif au contenu.

## Moteur

`AudioEngine` écoute le ValueTree. À chaque changement structurel, il compile de façon asynchrone un **snapshot** immuable (régions en échantillons, événements MIDI triés), crée hors verrou les processeurs manquants, puis échange les pointeurs sous `graphLock`. Le thread audio ne lit jamais le ValueTree. Les réglages continus (volume, pan, mute, solo, envois) passent par des atomiques et ne déclenchent pas de recompilation.

Chaîne d'une piste : régions audio ou événements MIDI → instrument (pistes MIDI) → effets → volume/pan → bus master, avec envois vers la réverbération et l'écho (croche pointée, ping-pong) → limiteur doux.

L'export hors-ligne retire le callback du périphérique audio, puis appelle le même `renderBlock` sur un thread de travail (plugins en mode `setNonRealtime`). Le rendu temps réel et l'export sont donc identiques, au métronome et à la pré-écoute près.
