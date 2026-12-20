<div align="center">

# ScanForge

**Ouvrez des milliards de points LiDAR. Parcourez-les en flux, regardez-les, convertissez-les. En C++23.**

[![CI](https://github.com/ambroise-leclerc/ScanForge/actions/workflows/ci.yml/badge.svg?branch=main)](https://github.com/ambroise-leclerc/ScanForge/actions/workflows/ci.yml)
[![Release](https://img.shields.io/github/v/release/ambroise-leclerc/ScanForge)](https://github.com/ambroise-leclerc/ScanForge/releases/latest)
[![Licence : MIT](https://img.shields.io/badge/licence-MIT-blue.svg)](../LICENSE)
![Modules C++23](https://img.shields.io/badge/C%2B%2B-23%20modules-00599C)

Une **visionneuse**, un **convertisseur** et une **bibliothèque** de nuages de points pour Linux, macOS et Windows : COPC, EPT, 3D Tiles, Potree, LAS/LAZ, E57, PLY, PCD.

[English](../README.md) · [En images](#en-images) · [Compiler](#compiler) · [Formats](#formats) · [Comment ça marche](#comment-ça-marche) · [Données ouvertes](#les-données-ouvertes-de-la-galerie)

<img src="media/hero.webp" width="100%" alt="La galerie au-dessus d'une galaxie de points ; on choisit la carte du Mont-Saint-Michel, le nuage s'assemble, puis ses couleurs changent en une onde partie du centre">

<sub>Enregistré par le programme lui-même, en temps réel. 226 millions de points du LiDAR HD de l'IGN, colorés à la volée par ses orthophotos.</sub>

</div>

```bash
scanforge                                  # la galerie
scanforge ville.copc.laz                   # un fichier, un répertoire ou une URL
scanforge releve.las -o releve.copc.laz    # une conversion : pas de fenêtre
```

## Pourquoi ScanForge

- **Rien à télécharger d'abord.** Une URL COPC, EPT, 3D Tiles ou Potree s'ouvre telle quelle : la vue décide de ce qui vaut d'être lu.
- **Des données ouvertes à portée de clic.** La galerie ouvre des lieux relevés par le LiDAR HD de l'IGN et le programme 3DEP de l'USGS.
- **Un moteur de rendu en shaders de calcul**, en Vulkan, qui tourne aussi sur Metal avec MoltenVK.
- **Un seul programme pour tout le travail :** regarder, mesurer, couper, obtenir des statistiques, convertir.
- **Une bibliothèque de modules C++23 :** `import scanforge;` et le premier nuage se charge en quelques lignes.

La version 1.0 se compile depuis les sources : voir [Compiler](#compiler). La visionneuse s'essaie au mieux sous Linux ; les [limites](#limites) disent ce
qui a été essayé ou non.

## En images

<table>
<tr>
<td width="50%"><img src="media/reveal.webp" alt="San Francisco s'assemble depuis son centre"><br><b>13 milliards de points arrivent.</b> San Francisco n'est jamais téléchargée : la vue décide quels nœuds de l'octree valent d'être lus, dans un dépôt public.</td>
<td width="50%"><img src="media/glass.webp" alt="Le dock grossit sous le pointeur et ses feuilles changent de forme"><br><b>Un verre fait par le moteur.</b> Les panneaux sont du HTML transparent. La lumière qui se courbe et se trouble derrière eux est une passe Vulkan, qui reçoit leur contour à chaque image.</td>
</tr>
<tr>
<td><img src="media/measure.webp" alt="La hauteur de la tour Eiffel, mesurée en deux clics"><br><b>Deux clics, une hauteur.</b> Les mesures lisent la profondeur de la scène et y restent attachées. Les gestes vont de la fenêtre au moteur sans passer par la page : une page occupée ne les ralentit jamais.</td>
<td><img src="media/slice.webp" alt="La tour Eiffel est coupée du sol au sommet"><br><b>Couper, mesurer, recolorer.</b> La coupe, les longueurs et les ondes de couleur sont dans la scène, avec sa profondeur.</td>
</tr>
</table>

| | |
| --- | --- |
| ![New York](media/newyork.webp) | ![Paris](media/paris.webp) |
| **New York**, 4,8 milliards de points, USGS | **Paris**, Notre-Dame sous son échafaudage en 2023, IGN |
| ![Grand Canyon](media/canyon.webp) | ![Étretat](media/etretat.webp) |
| **Grand Canyon**, 22 milliards de points, USGS | **Étretat** en plein jour, IGN |
| ![Los Angeles à l'aube](media/dawn.webp) | ![Les classes du Mont-Saint-Michel](media/classes.webp) |
| **Los Angeles** à l'aube, 217 milliards de points, USGS | Les **classes** d'un relevé : chacune se masque |
| ![L'îlot ouvert](media/island.webp) | ![Aiguille du Midi](media/aiguille.webp) |
| Ce que fait le moteur, **en direct** | **Aiguille du Midi** : le laser a saisi les câbles |

## Ce que fait la visionneuse

- **Elle va où l'on montre.** On tourne autour du point saisi, la molette va vers le pointeur, un double-clic y vole. Un geste lâché garde son élan.
- **Elle colore ce qui ne l'est pas.** La plupart des relevés publics n'ont pas de couleur. Pour la France et les États-Unis, ScanForge demande aux orthophotos ouvertes (IGN, USGS) le rectangle de chaque nœud de l'octree.
- **Huit colorations** : couleurs réelles, altitude, relief, intensité, classes, retours, lignes de vol, niveau de détail ; huit palettes.
- **Cinq lumières, une coupe, un effet miniature**, des mesures de longueur et de hauteur, une visite guidée, des photos sans l'interface.
- **Elle se repose.** Quand rien ne bouge, l'image converge en 64 passes, puis la carte ne dessine plus rien.
- Elle parle français et anglais. Les raccourcis sont dans *Vues*, bouton `?`.

| Geste ou touche | |
| --- | --- |
| Glisser · glisser à droite · molette | Tourner · déplacer · approcher |
| Double-clic | Voler vers un point |
| `Z` `Q` `S` `D` | Se déplacer (selon la position des touches) |
| `1`…`8` · `C` · `L` | Colorations · couleurs · lumière |
| `M` · `P` · `Espace` | Mesure · photo · visite |
| `E` · `O` · `F` · `H` | Galerie · vue de départ · plein écran · masquer l'interface |

## Formats

| Format | Lecture | Écriture | |
| --- | :---: | :---: | --- |
| [COPC](https://copc.io) | ● en flux | ● | Fichiers et URL, par requêtes partielles |
| [Entwine Point Tiles](https://entwine.io/entwine-point-tile.html) | ● en flux | ● | Tuiles laszip, binary et zstandard |
| [OGC 3D Tiles](https://www.ogc.org/standards/3dtiles/) | ● en flux | ● | 1.0 `.pnts`, 1.1 points glTF, jeux imbriqués, ADD et REPLACE |
| [Potree 2](https://github.com/potree/PotreeConverter) | ● en flux | | Encodage Brotli écrit d'après la spécification, non essayé sur un vrai nuage |
| LAS 1.0 à 1.4, LAZ | ● | ● | Formats de point 0 à 10 en LAS ; 0 à 3 et 6 à 8 en LAZ |
| PLY, E57, PCD | ● | PLY, PCD | E57 avec poses, cartésien ou sphérique |
| XYZ, PTS, CSV, TXT | ● | | Colonnes nommées par un en-tête, ou devinées |
| `ign:xmin,ymin,xmax,ymax` | ● en flux | | Les dalles LiDAR HD d'un rectangle, en mètres Lambert 93, comme un seul nuage |

Un fichier sans hiérarchie reçoit un octree en mémoire à son ouverture : 1,6 s pour les 10,7 millions de points d'un fichier LAZ, décodage compris.

Non pris en charge : Draco, meshopt et le pavage implicite de 3D Tiles ; les maillages sont ignorés.

## Compiler

CMake 4.2 ou plus récent et Ninja, avec GCC 16.1 ou Clang 20 (libc++) sous Linux, le LLVM de Homebrew sous macOS, ou Visual Studio 2026 sous Windows :
[TOOLCHAINS.md](TOOLCHAINS.md) (en anglais) dit ce qui est pris en charge et pourquoi. Pour la visionneuse : un pilote Vulkan 1.3 avec
adresses de tampons ; GTK 4 et WebKitGTK 6 sous Linux, macOS 13.3 et MoltenVK sur un Mac, le Vulkan SDK et le runtime WebView2 sous Windows.

```bash
sudo apt install ninja-build pkg-config libwebkitgtk-6.0-dev libvulkan-dev glslc
git clone https://github.com/ambroise-leclerc/ScanForge.git && cd ScanForge
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
build/bin/scanforge
```

Sous macOS, le Clang de Xcode n'a pas encore `import std;` : le compilateur est celui de Homebrew.

```bash
brew install llvm cmake ninja molten-vk vulkan-headers shaderc
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_COMPILER="$(brew --prefix llvm)/bin/clang++"
cmake --build build
build/bin/scanforge
```

Sous Windows, depuis une invite de développeur de Visual Studio, avec le Vulkan SDK installé :

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_COMPILER=cl
cmake --build build
```

<img src="media/macos.webp" width="640" alt="La visionneuse sous macOS : un nuage coloré par la hauteur sous le panneau de verre des colorations">

<sub>macOS 26 sur un runner de GitHub, dont la carte est virtuelle. Le moteur est le même, en Vulkan, au-dessus de Metal avec MoltenVK.</sub>

`-DSCANFORGE_BUILD_VIEWER=OFF` ne compile que la bibliothèque et la ligne de commande.

### Des modules, et un cache qui les comprend

Chaque unité de ScanForge est un module C++ ou les importe, avec `import std;`, sauf celles de ses bords : celle qui inclut WebFront, celle de macOS en Objective-C++, les codecs d'images de stb et laz-perf. Les compilations passent par
[cppmcache](https://github.com/ambroise-leclerc/cppmcache) : celui que vous avez installé, ou une version figée que CMake télécharge et vérifie par son
SHA-256.

| Compilation de ScanForge, visionneuse comprise (168 unités) | Sans cache | Avec cppmcache |
| --- | ---: | ---: |
| Depuis un répertoire vide, cache rempli | 69 s | **11 s** |
| Après la retouche d'un commentaire dans `Geometry.cppm`, importé par presque toute la bibliothèque | 25 s | **6,6 s** |

<sub>Ryzen 9 3900X, GCC 16.1, 17 décembre 2026. Médiane de trois pour les 11 s ; deux passages sans cache, un pour chaque mesure du commentaire.</sub>

## Comment ça marche

**La page ne voit jamais un point.** [WebFront](https://github.com/BareNative/WebFront) 1.6 prête au moteur une surface de la fenêtre et dessine la page
par-dessus. Le moteur garde son fil, sa carte et son rythme ; ses images rejoignent la fenêtre sans copie par le processeur : en DMA-BUF sous Linux, en tampon Metal que la carte copie dans le calque de la fenêtre sous macOS. La page publie
les régions qui sont à elle, et tout autre geste va droit au moteur.

**Les points sont dessinés par un shader de calcul**, en deux passes d'après [Schütz, Kerbl et Wimmer](https://arxiv.org/abs/2104.07526) : la plus proche
profondeur de chaque pixel, puis la somme de tous les points de cette surface. Cette moyenne empêche une ville de scintiller. Viennent ensuite un ombrage
des profondeurs à deux échelles, une accumulation temporelle, une pyramide de flou, et la composition avec le verre.

**Le détail suit le temps.** Les nœuds sont lus et dessinés dans l'ordre de l'écart entre leurs points à l'écran. En mouvement, l'écart s'élargit jusqu'à ce
que l'image tienne dans son temps ; au repos, il se resserre. Chaque point couvre la distance à ses voisins, mesurée dans chaque octant de son nœud.

| San Francisco, la vue en rotation | Points dessinés | GPU par image | Cadence |
| --- | ---: | ---: | ---: |
| Fenêtre de 1600 × 1000 | 25 millions | 9,5 ms | 60 i/s |
| Fenêtre de 3840 × 2160 | 25 millions | 11,0 ms | 60 i/s |

<sub>AMD Radeon AI PRO R9700, RADV, GNOME 50 sur un écran virtuel à 60 Hz : 60 est le plafond. Au-delà de 2,7 millions de pixels, un mouvement en dessine moins et
la pleine résolution revient au repos, à 25 ms par image en 4K jusqu'à ce que l'image ait convergé.</sub>

Le schéma de l'architecture est dans le [README anglais](../README.md#how-it-works).

## Les données ouvertes de la galerie

| Données | Licence |
| --- | --- |
| [LiDAR HD](https://cartes.gouv.fr/telechargement/IGNF_NUAGES-DE-POINTS-LIDAR-HD) et BD ORTHO, IGN | [Licence Ouverte 2.0](https://www.etalab.gouv.fr/licence-ouverte-open-licence/), mention de l'IGN |
| [3DEP](https://registry.opendata.aws/usgs-lidar/) et images de [The National Map](https://www.usgs.gov/programs/national-geospatial-program/national-map), USGS | Domaine public |

Rien n'est livré que les petites images des cartes. Ce qui est lu est gardé dans `~/.cache/scanforge`, 8 Gio au plus. Les serveurs de l'IGN servent tout le
monde : ScanForge leur demande peu à la fois, et une scène française met une minute à atteindre tout son détail la première fois.

## Limites

- La fenêtre existe sous Linux, macOS et Windows. Sous Linux, elle a été essayée avec une seule carte (AMD Radeon AI PRO R9700) et le pilote logiciel
  lavapipe. Sous macOS, seule la CI l'a ouverte, sur une carte virtuelle et un écran de 1024 points à l'échelle 1 : un vrai Mac, un écran Retina, un
  pavé tactile et sa cadence n'ont pas été essayés. La page y est transparente grâce à une clé de `WKWebView` qui n'est pas une API publique
  (`drawsBackground`), qu'une application de l'App Store ne pourrait pas employer. Sous Windows, la visionneuse est compilée en CI avec MSVC mais n'a
  jamais été lancée, et les scénarios (`--script`) ne sont pas joués. Windows ne lit que les fichiers locaux : les URL demandent libcurl, chargée sous
  Linux et macOS.
- Les gestes tactiles, du stylet et du pavé sont gérés mais n'ont pas été essayés sur un appareil.
- L'interface demande un affichage qui passe la vérification de superposition de WebFront ; sinon le programme dit pourquoi et s'arrête.

## Contribuer

Les signalements de défauts, les nuages qui ne s'ouvrent pas et les pull requests sont bienvenus : [ouvrez une issue](https://github.com/ambroise-leclerc/ScanForge/issues).
Les conventions sont dans [CONTRIBUTING.md](../CONTRIBUTING.md).

## Licence

[MIT](../LICENSE). Le travail d'autrui que ScanForge embarque ou emploie garde sa propre licence : [THIRD_PARTY_NOTICES.md](../THIRD_PARTY_NOTICES.md).
