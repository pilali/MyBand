# Fichiers web des interfaces modgui

Embarqués dans MyBand (zippés à la compilation) et servis à la page qui affiche une pédale modgui.

- `js/modgui.js`, `css/`, `img/`, `fonts/`, `resources/` : copiés de [mod-ui](https://github.com/mod-audio/mod-ui)
  (MOD Audio UG, AGPL-3.0-or-later). Seules modifications : `get_custom_resource_filename` et la
  requête `/files/list` mettent leurs paramètres dans le chemin, car l'hôte ne reçoit pas les
  paramètres d'URL.
- `js/lib/` : jQuery 1.9.1 (MIT), jquery.mousewheel (MIT), mustache.js (MIT), sprintf.js (BSD), via mod-ui.
- `myband/` : page hôte et pont JavaScript propres à MyBand.
