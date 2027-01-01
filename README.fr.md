# v32cxx : transpileur C/C++ pour Vircon32

[Version anglaise / in English](README.md) | [Version espagnole / en español](README.es.md) <!-- langlinks -->

**Un transpileur d'un sous-ensemble de C/C++ vers C, destiné au compilateur C de
la console de fantaisie [Vircon32](https://www.vircon32.com).**

Le projet est **v32cxx** ; il construit deux programmes, `v32c++` (entrée en C++
ou en C) et `v32c` (le même programme, nommé pour l'entrée en C).

`v32c++` vous permet d'écrire des jeux et des programmes pour Vircon32 dans un
sous-ensemble de C++ — classes, héritage, constructeurs et destructeurs,
fonctions virtuelles, surcharge d'opérateurs, références, `std::string`,
`std::vector` — et les traduit en le C que la chaîne d'outils de Vircon32 sait
déjà construire. C'est l'approche qu'avait adoptée le `cfront` original de
Bjarne Stroustrup dans les années 1980 : plutôt que de compiler le C++
directement en code machine, le traduire d'abord en C et laisser un compilateur
C existant et éprouvé faire le reste. Il lit aussi le C pur (y compris le vieux
C d'Unix), et prend en charge tout ce que le dialecte C de Vircon32 fait
différemment.

> **État : fonctionnel.** Toute la chaîne — prétraitement, analyse syntaxique,
> analyse sémantique, abaissement (*lowering*) et génération de code —
> fonctionne de bout en bout et est vérifiée avec le compilateur, l'assembleur
> et la console **réels** de Vircon32 (`make realcheck` : 249 programmes
> compilés et assemblés, dont 180 s'auto-vérifient à l'exécution sur une
> console sans écran). Cinq démos d'une certaine taille (trois jeux en C++, un
> portage de Rogue et un Spy vs Spy en C pur) se construisent avec lui. Voir les [Limitations
> connues](#limitations-connues) pour un tableau honnête de ce qui manque.

## Pourquoi cela existe

Quatre publics, un seul projet :

0. **Une exploration historique.** La première implémentation de C++ (`cfront`)
   était un transpileur fonctionnant de manière similaire. Se lancer dans une
   telle entreprise a été très intéressant, révélant des schémas ainsi qu'un
   certain nombre de considérations qui ne seraient peut-être pas apparues
   autrement.

1. **Un outil pédagogique.** Il est né comme support d'un cours qui enseigne la
   programmation de jeux sur Vircon32, en commençant par le C pur puis en
   passant au C++ et à la conception orientée objet. Montrer aux étudiants
   *comment* une fonction virtuelle ou un constructeur est analysé, résolu puis
   abaissé en C pur compte autant que d'avoir un outil qui fonctionne — c'est
   pourquoi le C généré est fait pour être lu (voir `-vv`).

2. **Un outil communautaire.** La communauté homebrew de Vircon32 écrit ses jeux
   en C ; ceci permet d'opter à la place pour un petit sous-ensemble de C++ bien
   compris, sans le poids des gabarits (*templates*), des exceptions ni d'une
   STL complète.

3. **Une passerelle pour le C normal.** Le compilateur C de Vircon32 implémente
   un sous-ensemble de C avec diverses particularités syntaxiques (les
   déclarations de tableaux et la syntaxe de déclaration des pointeurs de
   fonction, entre autres). En utilisant `v32c`/`v32c++` comme analyseur frontal, vous
   obtenez aussi la traduction du C normal vers le dialecte C de Vircon32 pour
   la compilation, ce qui réduit au minimum la courbe d'apprentissage pour
   démarrer le développement.

Il ne cherche **pas** à prendre en charge tout le C++ — voir [Délibérément hors
du périmètre](#délibérément-hors-du-périmètre).

## Contenu

- [Ce qui est pris en charge](#ce-qui-est-pris-en-charge)
- [En-têtes C++ pour l'API Vircon32](#en-têtes-c-pour-lapi-vircon32)
- [Gestion de la mémoire](#gestion-de-la-mémoire)
- [Clavier et souris : v32io](#clavier-et-souris--v32io)
- [Limitations connues](#limitations-connues)
- [Prérequis](#prérequis) · [Compilation](#compilation) · [Vérification avec la vraie chaîne d'outils](#vérification-avec-la-vraie-chaîne-doutils) · [Débogage avec v32sim](#débogage-avec-v32sim)
- [Utilisation](#utilisation) · [Empaquetage de la cartouche](#empaquetage-de-la-cartouche) · [Dialectes de sortie](#dialectes-de-sortie)
- [Démos](#démos) · [Documentation](#documentation) · [Organisation du projet](#organisation-du-projet)
- [Installation](#installation) · [Gestion des versions](#gestion-des-versions) · [Retours](#retours)

## Ce qui est pris en charge

### Classes et objets

- `class` et `struct` (la seule différence est l'accès par défaut),
  `public`/`protected`/`private` (appliqués, y compris à travers l'héritage),
  classes et fonctions `friend`, déclarations anticipées (`class X;`), classes
  dans des espaces de noms.

- **Héritage simple**, avec conversions de pointeur et de référence de dérivée
  vers base ; un `typedef` d'une classe nomme aussi une base (`typedef Base B; class D : public B { D() : B(3) {} };`).

- **Constructeurs et destructeurs**, dans la classe ou hors classe ;
  constructeurs surchargés ; constructeurs de copie ; arguments par défaut.
  Listes d'initialisation de membres pour les classes de base (`: Base(args)`),
  les membres primitifs (`: x(v)`, dans l'ordre de *déclaration*, comme l'exige
  C++) et les membres qui sont des objets (`: mVel(vx, vy)`). Initialiseurs de
  membres par défaut dans la classe (`int mLives = 3;`), aussi pour un tableau
  d'objets (`Counter m[2] = { {1}, Counter(2) };`, ou
  `Holder() : m{ {1}, {2} } {}` : chaque élément est construit sur place ; ceux
  qui manquent sont construits par défaut). Une base dotée d'un constructeur par
  défaut est construite implicitement ; les destructeurs s'enchaînent vers les
  membres et les bases (aussi les tableaux membres, à un nombre quelconque de
  dimensions, du dernier élément au premier).

- Objets sur la pile (`Shape s;`, `Shape s(7);`), comme temporaires anonymes
  (`return Vec(x, y);`, `v.push_back(Enemy(1, 2, 3));`), dans des tableaux
  (construits et détruits élément par élément, y compris les tableaux membres ;
  `Enemy a[2] = { Enemy(1), {2} };` construit chaque élément sur place, comme
  C++17, aussi à plusieurs dimensions et à la portée du fichier),
  à la portée du fichier (construits en début de `main`, avec les arguments du
  constructeur s'il y en a, et détruits, le dernier d'abord, quand `main` se
  termine) et sur le tas avec `new`/`delete`/`new[]`/`delete[]` (éléments construits et détruits ; arène ou ramasse-miettes facultatifs : voir *Gestion de la mémoire*). Les destructeurs
  s'exécutent à chaque sortie de portée : l'accolade fermante, `return`,
  `break`, `continue`.

- Fonctions **`virtual`** et répartition dynamique par vtables, fonctions
  virtuelles pures (`= 0`), destructeurs virtuels (`delete` à travers un
  pointeur de base).

- **Surcharge d'opérateurs** : arithmétiques, de comparaison, d'affectation
  composée, moins unaire et `!`, affectation, `[]`, appel de fonction `()`
  (objets fonction : `f(5)` sur un objet) et `++`/`--` préfixe et suffixe
  (`operator++()` / `operator++(int)` de C++), comme membres ou comme fonctions
  libres, utilisés avec la syntaxe naturelle (`a + b`, `list[i]->draw()`,
  `++it`, `it++`). Aussi `% & | ^ << >>` et `%= &= |= ^= <<= >>=`, `+` `-` `~`
  unaires, `*` et `->` unaires (un pointeur intelligent ; `p->m` est
  `(p.operator->())->m`, de nouveau tant que le résultat est un objet ayant un
  `operator->`), `&&` et `||` (les deux côtés sont évalués, le gauche d'abord,
  sans court-circuit, comme en C++) et `,` ; les chaînes de style flux
  (`out << a << b`, de gauche à droite) fonctionnent. Le `&` unaire ne peut pas
  être surchargé (une erreur le dit).

- **Opérateurs de conversion** (`operator int() const`, `operator bool()`,
  `operator Vec2 *()`), dans la classe ou hors classe, y compris hérités :
  appelés partout où l'objet est utilisé comme une valeur de ce type — un
  initialiseur, une affectation, un retour, une condition (`if (handle)`,
  `!handle`, `&&`), une conversion explicite (*cast*), un argument (y compris
  pour choisir entre des surcharges), de l'arithmétique et des comparaisons, un
  indice. Un `operator int()` seul sert aussi pour une cible `float` ou `bool` ;
  avec plusieurs candidats et aucun exact, il signale une ambiguïté.

- **`override` et `final`** sur les fonctions membres, et `final` sur une classe,
  vérifiés comme le fait C++ (un `override` qui ne redéfinit rien, la
  redéfinition d'une fonction `final` et la dérivation d'une classe `final`
  sont des erreurs) ; ailleurs ils restent des noms ordinaires (`int final;`).
  `explicit` est accepté.

- **Surcharge** des fonctions et des méthodes, résolue par le nombre et le type
  des arguments ; une ambiguïté est signalée plutôt que devinée.

- Objets **par valeur** : une structure ou une classe de plus d'un mot peut être
  passée et retournée par valeur ; v32c++ la réécrit avec les pointeurs cachés
  dont le C de Vircon32 a besoin (`docs/VIRCON32_QUIRKS.fr.md` n° 11).

- **Références** — paramètres, valeurs de retour, variables locales, membres de
  données (`int &r;`, liée dans la liste d'initialisation du constructeur),
  `const T &` liée à des temporaires et références à des pointeurs
  (`void reset(Node*& p)`, abaissé en `Node**` ; `Node*& r = p;`, et une fonction
  peut en renvoyer une).

- `const` (variables, pointeurs vers const, `T * const`, fonctions membres
  `const`) — accepté et émis, mais pas appliqué.

### Le reste du langage

- Espaces de noms (imbriqués, avec leurs objets globaux construits et détruits comme ceux de la portée du fichier, appels qualifiés, noms C avec espace de noms pour
  les fonctions et variables : `v32::draw(int,int,int)` devient `v32__draw__int_int_int`, `a::x` devient `a__x` ; les définitions hors classe peuvent s'écrire qualifiées,
  `int a::f(E e) {...}`, `void a::C::m() {...}`, `a::C::C(int x) : v(x) {}`, `a::C::~C() {}`, et signifient
  ce qu'elles signifieraient dans l'espace de noms : arguments par défaut de la déclaration, ses noms visibles sans qualification) et
  `using` : `using namespace v32;` à la portée du fichier ou dans un bloc,
  `using v32::Keyboard;` et `using Points = int;`. Les fonctions trouvées par
  une directive sont surchargées avec celles de la portée, comme en C++.

- Variables locales `auto` et `for` sur intervalle (sur des tableaux,
  `std::array`, `std::vector` et toute classe dotée de `begin()`/`end()`).

- **`std::string`** (`#include <string>`), ainsi que **`std::array<T, N>`** et
  **`std::vector<T>`** (`#include <array>`, `<vector>`) — ce ne sont pas des
  gabarits, mais des formes fixes que le transpileur développe pour chaque type
  d'élément. Voir [`docs/STRING.fr.md`](docs/STRING.fr.md) et
  [`docs/GENERICS.fr.md`](docs/GENERICS.fr.md).

- Tout le langage d'instructions et d'expressions de C : `switch` avec vraie
  chute (*fall-through*), `do`/`while`, `goto`, l'opérateur ternaire et
  l'opérateur virgule (tous deux réécrits pour le C de Vircon32, qui n'a ni
  l'un ni l'autre), les opérateurs bit à bit avec la précédence de C, `sizeof`,
  les conversions de style C et de style C++ (`dynamic_cast` avec un
  avertissement : il n'y a pas de RTTI), `enum` (aussi à portée : `enum class Color : int { Red }`, utilisé comme `Color::Red`), `union`, `typedef`, pointeurs
  de fonction dans la syntaxe de déclarateur standard **ou** celle de Vircon32
  (la sortie est toujours celle dont la cible a besoin ; aussi initialisés à la
  portée du fichier ou d'un espace de noms, seuls ou en tableaux, avec un nom
  surchargé choisi par le type du pointeur), tableaux
  multidimensionnels à tailles en expressions constantes, initialiseurs entre
  accolades, littéraux hexadécimaux, octaux et binaires avec suffixes,
  `nullptr`, concaténation de chaînes adjacentes, déclarateurs multiples
  (`int a, *b, c[4];`, et des objets : `Point a(1, 2), b(3, 4);`).

- **Fonctions variadiques** : `...` avec `va_list`, `va_start`, `va_arg` et
  `va_end` de `<cstdarg>`, dans les fonctions libres, les espaces de noms et les
  méthodes, comme en C (voir [`docs/C_INPUT.fr.md`](docs/C_INPUT.fr.md)).
  Chaque argument supplémentaire tient en un mot : un `int`, `char`, `bool`,
  `enum`, pointeur ou `float` — un objet est une erreur (passez un pointeur, ou
  le `c_str()` d'une chaîne). Une surcharge `...` passe après toutes les
  autres, comme en C++.

- Variables locales `static` (déplacées à la portée du fichier sous des noms
  uniques), `static` à la portée du fichier, `extern`, `volatile`, `inline`,
  `register` (acceptés ; le C de Vircon32 n'en a aucun). `unsigned`, `signed`,
  `short` et `long` sont l'unique type `int` de 32 bits (`unsigned` avec un
  avertissement) ; `double` et `long double` sont `float`, l'unique type à
  virgule flottante de Vircon32. Les champs de bits sont acceptés comme des mots
  entiers avec un avertissement, ou rejetés avec `--reject-bit-fields`.

- **Assembleur en ligne** sous la forme `asm { "..." }` de Vircon32, ainsi que
  l'`asm("...")` basique de GCC réémis sous cette forme — voir
  [`docs/INLINE_ASSEMBLY_SUPPORT.fr.md`](docs/INLINE_ASSEMBLY_SUPPORT.fr.md).

- **`native Name;`** déclare un type défini par un en-tête C transmis tel quel
  (`date_info`, `game_signature`) afin de pouvoir l'utiliser par pointeur —
  voir [`docs/NATIVE_PASSTHROUGH.fr.md`](docs/NATIVE_PASSTHROUGH.fr.md). Les
  noms de structures et de `typedef` des en-têtes du SDK que v32c++ peut lire
  sont déclarés `native` automatiquement.
  Une structure C simple d'un tel en-tête (entiers, flottants, booléens,
  pointeurs, tableaux de longueur littérale : le `malloc_block` du SDK) est
  lue, et pas seulement nommée, si bien que `b->size`, `b->next`,
  `sizeof(malloc_block)` et les locales par valeur fonctionnent avec elle.
  Une structure que v32c++ ne sait pas suivre reste opaque.

### Un préprocesseur côté C++

Avant l'analyse, v32c++ fait ce que ferait un préprocesseur C++ :

- Les `#include` de fichiers `.hpp`/`.cpp` sont insérés, récursivement, avec
  `#pragma once`. La forme entre guillemets cherche à côté du fichier
  inclusif, puis dans chaque répertoire `-I`, puis dans le répertoire courant ;
  la forme entre chevrons seulement dans les répertoires `-I`. Les deux se
  rabattent ensuite sur `$V32CXX_INCLUDE` et sur les en-têtes installés dans
  `/usr/local/Vircon32/v32tools/include/v32c++` (la valeur par défaut, définie
  dans [`inc/config.h`](inc/config.h)). Les projets multi-fichiers fonctionnent
  de la manière habituelle, et les erreurs nomment le fichier concerné.
- Un `#include` à l'intérieur d'un corps `{ }` (une fonction, un bloc
  `asm { }`) est développé à l'endroit même où il se trouve, pour un fichier
  de n'importe quelle extension, de sorte que des tables générées (lignes
  `"integer 1, 2, 3"` pour un bloc `asm`) ou des suites d'instructions
  peuvent vivre dans leurs propres fichiers. Un en-tête du SDK ou un fichier
  introuvable passe toujours tel quel, déplacé en tête de la sortie, et
  v32c++ le signale par un avertissement.
- `#define`/`#undef` (de type objet et de type fonction, `#`, `##`,
  `__VA_ARGS__`), `-D`/`-U`, les prédéfinis `__V32CXX__`, `__FILE__`,
  `__LINE__` ; `#if`/`#ifdef`/`#elif`/... avec `defined()` ; `#error`,
  `#warning`.
- Les `#include` de `.h` sont transmis au C généré, **et** sont lus quand v32c++
  peut les trouver (`$V32CXX_SDK_INCLUDE`, le dossier `include/` situé à côté
  du `compile` de Vircon32 présent dans votre `PATH`, puis
  `/usr/local/Vircon32/DevTools/include`), de sorte que les macros du SDK comme
  `screen_width` ou `color_red` fonctionnent dans les tailles de tableaux et
  dans `#if`, et sont typées pour la résolution des surcharges. `-v` liste les
  dossiers consultés ; `V32CXX_SDK_INCLUDE=` (définie mais vide) désactive la recherche, comme si le SDK n'était pas installé. Un `compile` qui est un lien symbolique est suivi. Quand un `#include` nomme un en-tête du SDK (`misc.h`, `video.h`, ...) introuvable, v32c++ avertit désormais, car un type qu'il définit (`malloc_block *b;`) serait sinon lu comme une multiplication.
- Les `#define` sont transmis au C généré, et les constantes nommées y gardent
  leur nom ; les macros que le préprocesseur propre à Vircon32 ne peut pas
  traiter sont développées à la place. Les numéros de ligne dans les
  diagnostics et dans les cartes de `-g` pointent vers le fichier et la ligne
  d'origine.

### Entrée en C

Un fichier nommé `.c` est transpilé comme du C : ses propres `#include` de
`.h`/`.c` sont développés, les étiquettes de `struct` ont leur propre espace de
noms, les prototypes de style K&R qui en disent moins que la définition sont
unifiés, les fonctions variadiques fonctionnent, le pointeur nul est 0, et
`main(argc, argv)` est accepté. Avec la petite bibliothèque C et curses de
`libc/`, cela suffit pour construire le jeu Unix Rogue à partir de ses sources
(`demos/c/rogue`). Voir [`docs/C_INPUT.fr.md`](docs/C_INPUT.fr.md).

`v32c` est le même programme sous un second nom, pour le C : `v32c game.c` et
`v32c++ game.c` font aujourd'hui exactement la même chose (l'extension du fichier
décide), et `make`/`cmake` construisent et installent les deux. Les scripts de
compilation appellent le nom que vous avez lancé. La sortie par défaut d'un
fichier C serait lui-même (`game.c` → `game.c`) ; sans `-o`, v32c++ écrit donc
`game-transpiled.c`, et un `-o` qui désigne l'entrée est une erreur.

## En-têtes C++ pour l'API Vircon32

`v32/` contient des en-têtes C++ dans l'espace de noms `v32::`, un par en-tête
du SDK — `video.hpp`, `input.hpp`, `string.hpp`, `time.hpp`, `audio.hpp`,
`math.hpp`, `misc.hpp`, `memcard.hpp` — plus **`v32io.hpp`**,
**`keyboard.hpp`** et **`mouse.hpp`** (clavier et souris, ci-dessous). Chaque
enveloppe du SDK laisse passer son `.h` et n'ajoute que ce que l'API C ne peut
pas bien exprimer : des énumérations typées au lieu de `#define`, des
ensembles de surcharges (`v32::minimum`, `v32::clamp`, `v32::absolute` pour
`int` et `float`), des gardes de portée RAII pour l'état « sélectionné » de la
console (texture, manette, son, canal : `TextureScope`, `GamepadScope`,
`SoundScope`, `ChannelScope`, `FrameScope`) et de petites classes de poignée
(`v32::Channel`, `v32::MemoryCard`, `v32::HeapBlock`, `v32::String`,
`v32::Stopwatch`). Tout accès au matériel passe toujours par la vraie fonction
C, et les noms des enveloppes ne réutilisent jamais le nom d'une fonction C
(`minimum`, pas `min`), si bien que l'API C brute reste appelable à côté.

Utilisez-les avec `-I` pointant vers le répertoire qui contient `v32/` (`v32c++
-I chemin/vers/v32c++ game.cpp`, puis `#include <v32/video.hpp>`), ou installez-
les (voir [Installation](#installation)).

## Gestion de la mémoire

`new`, `new[]` et les tampons de `std::vector` utilisent le `malloc`/`free` du
SDK sauf demande contraire. Ce mode par défaut est le `new`/`delete` habituel :
`delete` exécute le destructeur et rend le bloc à `free`, qui le fusionne avec
les blocs libres voisins, donc un programme n'a besoin d'aucun code en plus
pour réutiliser la mémoire. Si `malloc` ne
trouve plus de mémoire, `new` (et un `std::vector` qui agrandit son tampon)
arrête le programme avec « OUT OF MEMORY (new) » à l'écran, ou un message sur
stderr en C standard, au lieu de renvoyer `NULL` ; `new T[0]` donne toujours un
pointeur valide. `--no-new-check` appelle `malloc` directement, comme avant
20261213-dev. Avec `--compiler=v32cc`, le
`malloc`/`free` de la bibliothèque de v32cc sert les mêmes appels.
`--alloc=arena` (désactivé par défaut ; sans lui la
sortie ne change pas) prend un bloc de `--heap-words=N` mots (262144 par défaut)
au `malloc` du SDK au début de `main` -- un redémarrage de la cartouche le
reprend donc -- et en sert toute allocation générée en avançant un pointeur. Rien
n'est libéré un par un : `delete` exécute le destructeur et garde la place, et
`<v32/memory.hpp>` la rend d'un coup :

```cpp
#include <v32/memory.hpp>
int level = v32::arena_mark();       // au début d'un niveau ou d'une image
Enemy *boss = new Enemy(3);
std::vector<int> path;               // grandit dans l'arène
v32::arena_release(level);           // le destructeur de boss s'exécute ; tout revient
```

`arena_mark()`, `arena_release(mark)`, `arena_reset()`, `arena_used()` et
`arena_free()` (en mots). Les objets dont la classe a un destructeur sont
enregistrés dans l'arène, et une libération exécute les destructeurs de ceux qui
sont encore vivants, le plus récent d'abord ; un objet que vous avez déjà `delete`
n'est pas détruit deux fois (ni un tableau `delete[]`). Un `std::vector` qui grandit
alloue à nouveau et copie, l'ancien tampon ne revenant qu'à la libération ;
`std::string` garde ses caractères dans l'objet et n'alloue rien. Manquer de place
affiche « OUT OF MEMORY (arena full) » à l'écran et s'arrête. Vos propres appels à
`malloc` et `v32::HeapBlock` ne sont pas réacheminés, et inclure
`<v32/memory.hpp>` sans `--alloc=arena` ni `--alloc=gc` est une erreur de compilation.

### `--alloc=gc` : un ramasse-miettes

`--alloc=gc` sert les mêmes allocations (le même crochet, `__v32_alloc` /
`__v32_release`, acquis au début de `main`) depuis un unique tas de
`--heap-words=N` mots géré par ramasse-miettes : un collecteur conservateur
à marquage et balayage, donc rien n'oblige à faire `delete`. `delete` reste
valide, exécute le destructeur et libère aussitôt ; un objet *collecté* ne
reçoit **aucun** destructeur.

```cpp
#include <v32/memory.hpp>
Enemy *boss = new Enemy(3);          // pas de delete nécessaire
...
v32::gc_collect();                   // une fois par image, à un moment calme
```

Les racines sont les variables de portée fichier pouvant contenir un pointeur
(pointeurs, objets, `std::vector`, tableaux de ceux-ci : v32c++ émet la table)
et la pile de la machine du pointeur de pile à son sommet, plus les registres.
Tout mot qui pointe dans un bloc, vers son début ou n'importe où à l'intérieur
(`&obj->member`, un pointeur au milieu d'un `new int[10]`, le tampon d'un
vecteur), garde vivant le bloc et ce qu'il désigne ; le tas lui-même est aussi
parcouru de façon conservatrice. Une collecte a lieu quand une allocation ne
trouve pas de place (elle est alors retentée), après `--gc-threshold=N` mots
alloués depuis la précédente (par défaut un quart du tas), et quand vous
appelez `v32::gc_collect()` ; `gc_used()`, `gc_free()` (mots) et
`gc_collections()` donnent l'état. Une collecte complète est une pause :
appelez `gc_collect()` une fois par image, à un moment calme. Manquer de place
après une collecte affiche « OUT OF MEMORY (gc heap full) » et s'arrête.
Limites : un entier qui ressemble à une adresse du tas garde un bloc mort en
vie ; un pointeur caché au collecteur (XOR) ne garde rien en vie (un pointeur un cran après la fin d'un tableau, `p + n` ou un `end()`, convient : chaque bloc a un mot final de plus et reste dans son propre bloc) ; la mémoire de `malloc`/`v32::HeapBlock`
directs n'est pas gérée ; pas de finaliseurs, et le tas est parcouru de façon
conservatrice (des cartes de pointeurs précises par classe restent à faire).
Les fonctions `arena_*` n'existent pas avec `--alloc=gc`, ni les `gc_*` avec
`--alloc=arena`.

## Clavier et souris : v32io

Trois en-têtes donnent aux programmes un vrai **clavier** et une vraie
**souris**, découpés de la même façon que les pilotes C
[v32io](https://github.com/wedge1020/v32io) pour Vircon32 qu'ils portent,
protocole pour protocole :

| En-tête | Classe | De la bibliothèque C |
| ------- | ------ | -------------------- |
| `v32/v32io.hpp` | `v32::IoDevice` : les 11 contrôles d'une manette lus comme des données (le noyau) | `v32io.h` |
| `v32/keyboard.hpp` | `v32::Keyboard` : événements de touches, caractères saisis (majuscules et verrouillage majuscule, et caractères accentués et de tracé de cadres envoyés par le périphérique), touches maintenues | `keyboard.h` |
| `v32/mouse.hpp` | `v32::Mouse` : un pointeur borné, le mouvement, trois boutons | `mouse.h` |

Un programme inclut le ou les pilotes dont il a besoin ; chacun inclut le noyau.

Les programmes C construits sur la bibliothèque C de v32c++
(`libc/v32term.h`) ont aussi un lecteur v32kbd :
`v32term_kbd_attach(port)` indique sur quel port de manette se trouve le
clavier, `v32term_kbd_getc()` renvoie les caractères tapés (avec Maj, verr.
maj. et Ctrl), Entrée, Retour arrière, Tab, Échap et Suppr, et `V32KBD_UP`
et ses voisins pour les flèches et les touches F, et
`v32term_kbd_down(code)` dit si une touche est enfoncée. Une fois un clavier
attaché et branché, le `v32term_getkey` par défaut prend les touches tapées
et n'ouvre le clavier à l'écran qu'à l'appui d'un bouton de la manette. La
démo rogue (`demos/c/rogue`) l'utilise.

```cpp
#include <v32/keyboard.hpp>
#include <v32/mouse.hpp>

v32::Keyboard keyboard( v32::ThirdGamepadPort );    // "Gamepad 3"
v32::Mouse    mouse( v32::FourthGamepadPort );      // "Gamepad 4"
...
keyboard.probe();  mouse.probe();                   // une fois à CHAQUE image
for( int key = keyboard.read(); key > 0; key = keyboard.read() )
    if( keyboard.glyph( key ) > 0 ) text.add( keyboard.glyph( key ) );  // é, ß, ┌ ...
if( mouse.pressed( v32::MouseLeft ) ) click( mouse.x(), mouse.y() );
```

> **⚠ Ceci EXIGE un périphérique v32io.** La console n'a pas de port clavier ni
> souris : un périphérique v32io est une manette dont les contrôles
> transportent des données de clavier ou de souris, et quelque chose
> d'extérieur à la console doit les produire — **soit** l'**adaptateur matériel
> v32io** (un clavier ou une souris USB dans la carte v32io-pico, qui
> fonctionne avec n'importe quel émulateur Vircon32), **soit** un
> **DesktopEmulator Vircon32 modifié** avec les périphériques de manette
> `v32kbd`/`v32mouse` : le fork à
> <https://github.com/wedge1020/ComputerSoftware> (**branche `v32io`**), ou
> l'émulateur standard avec les correctifs du dépôt v32io appliqués. Le
> périphérique *Keyboard* propre à l'émulateur standard n'est **pas** un clavier
> v32io.

La documentation complète — installation, l'API, les protocoles, le portage
depuis la bibliothèque C, la saisie de caractères accentués et de tracé de
cadres, les tests sans périphérique — se trouve dans
**[`docs/V32IO.fr.md`](docs/V32IO.fr.md)**. Cinq exemples prêts à construire
(une machine à écrire, un programme de dessin, un moniteur de ports pour
vérifier une installation, un bloc-notes utilisant les deux périphériques, et
une visite de tous les glyphes de la police du BIOS et de la façon de les
saisir) se trouvent dans [`demos/cxx/v32io`](demos/cxx/v32io/README.md).

## Limitations connues

Vérifiées avec le transpileur actuel et le vrai compilateur Vircon32 (novembre
2026), et non reprises d'anciennes notes.

**Non pris en charge** (une erreur claire, sauf indication contraire) :

- Les membres `static` de classe.

- `constexpr`, les lambdas, `mutable`, les classes imbriquées et
  les énumérations à portée de classe.

- Un paramètre de tableau à deux dimensions (`void f(int g[4][4])`).
- Gabarits, exceptions, RTTI et héritage multiple : jamais (voir ci-dessous)

**Comportement en 20261129-dev** (détails dans CHANGES.md) :

- Un objet de classe copié par valeur (`T c = a;`, un paramètre par valeur, `return local;`) appelle le constructeur de copie quand la classe en déclare un ; le temporaire est détruit par l'appelant.
- `Base::method()` dans un membre dérivé est un appel direct, non virtuel ; un ternaire de deux pointeurs dérivés affecté à un pointeur de base est converti vers la base commune ; un pointeur de fonction choisi par `?:` fonctionne dans une affectation, un initialiseur et un membre de struct.
- Surcharges : les conversions arithmétiques (`int`/`bool`/`char`/enum vers et depuis `float`) classent sous les promotions et au-dessus des conversions utilisateur ; la correspondance exacte gagne toujours.
- `--compiler=v32cc` implique l'assembleur `v32as` ; les chemins `#texture`/`#sound` sont écrits relatifs au dossier du fichier source ; les en-têtes du SDK sont aussi cherchés à côté d'un arbre de build (`<exe>/../v32`).
- Le `this` inutilisé d'une méthode est réduit au silence sans option ; `--yield-func=` accepte le nom du source ; les aides `v32_new_*`/`v32_delete*` inutilisées, les prototypes C++ jamais appelés et `misc.h` (si rien ne l'utilise) ne sont plus émis.
- `NULL` vaut -1 avec le compilateur standard et 0 avec `v32cc --target-compat=v32cxx`.
- Toujours non pris en charge, avec une erreur plus claire : les membres `static` de classe, `std::map`/`set`/`list`/`deque`/`queue`/`stack`, une liste entre accolades en argument (`v.push_back({1, 2, 3})`) et `#include "x.c"` depuis C++.

**Pris en charge avec réserves :**

- **`new` de tableau** (`new T[n]`) construit par défaut chaque élément, dans
  l'ordre ; pour une classe avec destructeur, un mot d'en-tête devant les
  éléments garde `n`, de sorte que `delete[]` les détruit du dernier au
  premier et libère le bloc. `n` peut être nul ou calculé à l'exécution, et
  `delete[]` d'un pointeur nul ne fait rien. `delete[]` à travers un pointeur de base sur un tableau de dérivées est indéfini (comme en C++). `delete[]` doit connaître la classe des éléments pour libérer un tableau d'une classe avec destructeur depuis son en-tête : v32c++ déduit le type à travers les typedefs, les membres, l'indexation, l'arithmétique de pointeurs, les appels (aussi par pointeur de fonction), les conversions, `auto` et `std::vector<T *>`/`std::array<T *, N>` ; s'il n'y arrive pas (un `void *`) et que le programme a une classe avec destructeur, c'est une erreur qui demande une conversion (`delete[] (T *)p`). **`new T[n]{a, b}`** construit les premiers éléments depuis la liste (`{x, y}` appelle un constructeur, `T(x)` ou une simple valeur un constructeur de conversion ou de copie) et construit le reste par défaut (zéro pour un scalaire ou une classe sans constructeur) ; la liste peut être plus courte que `n`, pas plus longue (C++ lève `std::bad_array_new_length`) : avec un `n` plus petit à l'exécution, v32c++ alloue la longueur de la liste. Cela marche dans toute expression (abaissé en une séquence avec virgules sur un temporaire de la fonction) et avec l'en-tête de compte et `--alloc=arena`/`gc`. Une classe avec constructeurs mais sans constructeur par défaut exige un `n` constant au plus égal à la liste.
- **`goto`** hors d'une portée détruit les objets de classe (et leurs
  tableaux) vivants à cet endroit et pas à l'étiquette, le dernier construit
  d'abord, comme le font `break` et `return`. Un `goto` qui sauterait par-dessus
  la déclaration d'un objet avec destructeur (vers l'avant dans un bloc, ou
  vers l'intérieur d'un bloc) est une erreur, comme en C++. Un `goto` vers une
  étiquette inexistante est détecté par le compilateur Vircon32, pas par
  v32c++.
- **`>>` d'une valeur signée coûte quelques instructions.** Le décalage de
  Vircon32 est logique, donc v32c++ réécrit `x >> n` et `x >>= n` en un
  décalage arithmétique (`-8 >> 1` vaut `-4`, comme en C). Une variable ou un
  membre est développé sur place (environ cinq instructions au lieu d'une) ;
  tout le reste passe par une petite fonction auxiliaire. Les valeurs
  `unsigned`, les constantes et les décalages masqués par une petite constante
  positive (`(x >> 4) & 15`) restent une seule instruction ;
  `--no-signed-shift` désactive la réécriture. `<`, `>`, `/` et `%` d'une valeur
  `unsigned` sont aussi faits en non signé (`--no-unsigned-ops` l'empêche) ;
  seule la conversion en flottant au-delà d'`INT_MAX` la lit encore comme négative. Voir `docs/VIRCON32_QUIRKS.fr.md` n° 14.
- **`const` n'est pas appliqué** — les violations sont laissées au compilateur C. L'entrée
  C omet `const` de la sortie (le compilateur de Vircon32 l'impose là où C ne le fait pas).
- **Les listes entre accolades sont écrites en entier.** Le compilateur Vircon32 n'écrit
  que les valeurs listées : une locale `P z{};`, `int a[4] = {0};` ou `P p{1};`
  garderait les déchets de la pile et un pointeur omis ne serait pas `NULL` : v32c++
  complète chaque liste d'un tableau ou d'une struct sans constructeur avec le zéro
  de chaque case manquante, et `new P()`, `new P[n]{}` et `: m{}` mettent à zéro ce
  qu'ils créent (un membre pointeur, y compris les imbriqués et les tableaux de
  pointeurs, vaut `NULL`, soit -1 ici et non 0). Le compilateur n'accepte pas
  d'accolades pour une union : v32c++ la déclare et affecte le premier membre
  (`U u = {1};` devient `U u; u.a = 1;`, et une union à la portée du fichier au début de
  `main` ; `{}` met chaque mot à zéro), aussi dans des structs et des tableaux.
  L'initialisation par accolades marche là où marche un appel de constructeur :
  `P m{1, 2};` et `int w{5};` comme valeurs par défaut de la classe, `: w{5}` /
  `: p{}` dans une liste d'initialisation, `new P{1, 2}`, `new Counter{3}`. `new int`,
  `new int(5)`, `new float{2.5f}` et `new Node*` allouent un mot (avec `--alloc`
  aussi) et `delete` le libère. `new T[n]()` et `new int[n]()` (`new` de tableau initialisé par valeur) valent
  `new T[n]{}`. Voir
  `docs/VIRCON32_QUIRKS.fr.md` n° 31-33.
- **Définitions et écriture des types.** Une définition qualifiée a besoin d'une déclaration dans cet espace de
  noms (`int a::zz() {}` sans `zz` dans `a`, ou `int a::f(float)` quand `a` n'a que `f(int)`, est une erreur,
  comme en C++). Toute écriture d'un type de paramètre (`D` dans l'espace ou par `using`, `a::D`, un typedef) est
  un seul type pour l'appariement et pour le nom C. Les membres de
  type classe, union ou enum qualifiés par un espace de noms sont mis à zéro comme les autres (`new H`, `H h{}`,
  `new H[n]{}`).
- **`new` d'une union ou d'un enum, agrégats dans `new T[n]{...}`.** `new U`, `new U()`, `new U{}` (toute l'union mise à zéro, mot par mot),
  `new U{5}` (le premier membre), `new U[n]`, `new U[n]{ {1}, {2} }`, `new n::U`, `new E`, `new E(v)`, `new E[n]`, `new E[n]{a, b}`,
  `new E[n]()` (enum simple ou `enum class`, dans un espace de noms ou non) et `delete` / `delete[]` passent par le crochet d'allocation. Dans
  `new T[n]{ T(), T(1, 2) }` / `{ {1, 2}, {} }` d'une classe sans constructeur, les éléments listés sont construits depuis la liste (zéro, pointeurs NULL, pour ce qu'elle omet).
- **Un `::` initial** (`::x`, `::f()`, `::a::D`, `::a::f()`, `: public ::B`) atteint le nom du portée fichier là où un espace de noms ou une variable locale en déclare un
  du même nom. Non accepté : `::new`, `::delete`, `::operator` (une erreur le dit), et `a::D()` / `::a::D()` comme expression.
- **Opérateurs hors classe d'une classe d'un espace de noms** : le premier paramètre peut être un type nu de cet espace (`a::C a::C::operator-(D d)`, `operator()`,
  `operator[]`, `operator==`, `operator a::D()`) .
- **Un programme C ne peut pas définir ce que définissent les en-têtes du SDK.** `misc.h` (ajouté pour `new` et
  `--alloc`) et `video.h` (ajouté pour `--alloc`) contiennent des corps de fonctions : une fonction C du même nom
  (`malloc`, `clear_screen`) est une erreur nommant l'en-tête ; renommez-la ou utilisez `--rename`. Le runtime de
  l'allocateur n'inclut pas `time.h`, donc `get_cycle_counter` reste libre. Voir `docs/VIRCON32_QUIRKS.fr.md` n° 38.
- **Les codes de contrôle dans les littéraux de chaîne sont réécrits** : la
  chaîne d'outils Vircon32 ne peut pas assembler une chaîne contenant les codes
  14–31 de la police du BIOS (`┌ ─ ┐ │ ░ ▒ ▓ █` ...) ou d'autres codes de
  contrôle, `"\025"`. v32c++ déplace un tel littéral dans un tableau global
  caché de `char` (`__v32_strN`) ; `sizeof` et l'assembleur en ligne sont
  laissés tels quels. Voir `docs/VIRCON32_QUIRKS.fr.md` n° 28.
- **Les classes dans un espace de noms gardent leur nom C simple**
  (`v32::String` est `String` dans le C généré), si bien qu'un programme ne peut
  pas avoir sa propre classe du même nom qu'une de celles d'un en-tête qu'il
  inclut (`String`, `Channel`, `Keyboard`, `Mouse`, ...). Les fonctions libres
  et les variables, elles, ont correctement leur espace de noms : une variable
  déclarée dans un espace de noms est `a__x` dans le C généré (`a::inner::x` est
  `a__inner__x` ; une variable à la portée du fichier garde son nom), donc
  `a::x`, `b::x` et un `x` à la portée du fichier sont trois variables, comme en
  C++. Une déclaration `extern` dans un espace de noms désigne quelque chose
  défini ailleurs (le SDK, un fichier C) et garde son nom. `extern` est lu par
  déclaration (`extern int a; int b;` sur une ligne en fait une de chaque, y
  compris via une macro). Le C de Vircon32 n'a ni `extern` ni éditeur de liens :
  une variable `extern` est donc imprimée comme une déclaration ordinaire, une
  seule fois ; c'est la variable elle-même si le programme ne la définit nulle
  part, et elle disparaît dans la définition s'il y en a une
  (`namespace hw { extern int v; } int v = 3;` ne fait qu'un seul `v`). Une
  variable que les en-têtes du SDK définissent (`malloc_first_block` dans
  `misc.h`), redéclarée `extern` pour la nommer, n'est pas imprimée : la
  définition de l'en-tête est la variable. Les énumérateurs d'un `enum` d'espace
  de noms ont leur espace de noms de la même façon (`a::RED` devient `a__RED` ;
  `a::E::RED`, `using namespace`, `using a::RED`, les étiquettes `case`, les
  tailles de tableau et les arguments par défaut se résolvent ; les `enum` de la
  portée du fichier ne changent pas). Le nom du *type* de l'`enum` est lui aussi
  qualifié (`a::E` devient `a__E`, aussi dans le nom décoré d'une fonction qui
  le prend) : deux `enum` de même nom dans des espaces de noms différents sont
  donc deux types. Les énumérateurs d'un `enum` à portée sont `Color__Red`
  (`ns__Color__Red`) ; un `Red` nu est une erreur qui dit quoi écrire
  (`'Red' is a scoped enumerator: write 'Color::Red'`) sauf si le nom signifie
  autre chose (une variable, une fonction...), et la conversion en `int` est
  admise sans cast (plus permissif que C++).
- **Nom surchargé comme valeur d'un pointeur de fonction** :
  `int (*p)(float) = over;` choisit la surcharge à la signature du pointeur ; si
  aucune, ou plus d'une, ne convient, c'est une erreur, jamais une supposition.
  Les fonctions membres comme valeur de pointeur ne sont pas prises en charge.
- **`new T*[n]`** (un tableau de pointeurs) est un simple stockage de la taille
  d'un pointeur : pas de constructeurs, pas d'en-tête de compte ; `delete[]` le
  libère (les objets pointés restent à l'appelant) ; `new T*[n]{p, q}` affecte les pointeurs
  de la liste et met les autres à nul.
- **Surcharges et valeurs transmises telles quelles** : v32c++ ne peut pas voir
  le type du résultat d'un appel à l'API C. Un appel surchargé se résout tout de
  même quand ses autres arguments tranchent (`v32::minimum(rand(), 10)`) ;
  quand aucun ne le fait (`v32::absolute(rand())`) c'est une erreur — stockez
  d'abord la valeur dans une variable locale typée.
- **Les types `native`** peuvent être pointés mais pas créés ; le stockage doit
  venir du côté C.
- Les **unions** de plus d'un mot ne peuvent pas être passées ni retournées par
  valeur (v32c++ ne prévient pas ; c'est le compilateur Vircon32 qui le signale). Les structs, classes
  et unions sont écrites dans l'ordre des dépendances (un type après ceux qu'il contient par valeur, donc
  `union V { int a; B b; };` convient où que `B` ait été déclarée) ; deux types qui se contiennent
  mutuellement par valeur sont une erreur, et toute union est déclarée à l'avance pour les pointeurs.
- Les **objets à la portée du fichier** (et leurs tableaux) sont construits en
  début de `main` et détruits quand elle se termine (après ses variables locales, dans
  l'ordre inverse), aussi depuis `exit()`/`abort()` de v32libc, dont `v32_exit`
  les exécute d'abord (une seule fois). Les objets déclarés dans un espace de noms (imbriqué ou rouvert aussi) sont construits et détruits avec eux, dans l'ordre du source ; un programme qui ne définit pas `main` n'en construit aucun. Les membres de données `static` d'une classe ne sont pas pris en charge (erreur).
- Un `#include` de `.h` introuvable est transmis tel quel à chaque occurrence
  (le compilateur C signale alors qu'il manque). `docs/DESIGN_NOTES.md`
  (en anglais seulement) contient l'historique de développement plus détaillé,
  y compris les lacunes comblées et la façon dont elles l'ont été.
- **`NULL` dans le SDK vaut `-1`.** v32c++ écrit un `0` utilisé comme pointeur
  nul sous la forme `NULL`, ce qui est juste pour tout pointeur, ceux du SDK
  compris (`malloc_first_block` vaut `NULL` avant le premier `malloc`). Seul
  un entier que vous comparez vous-même (`(int)p == 0`) voit la différence.
- **Le compilateur Vircon32 supprime les fonctions que rien n'appelle.** Les
  données d'un bloc `asm { }` d'une fonction jamais appelée disparaissent avec
  elle ; appelez la fonction (ou prenez son adresse) depuis un endroit qui
  subsiste.

- **Entrée C, liaison de plusieurs fichiers** (`docs/C_INPUT.fr.md`) : les
  fichiers sont fusionnés en un seul programme, donc une bibliothèque est du
  source relu à chaque édition de liens. Les fichiers C++ se lient aussi, avec
  pour l'instant un simple test léger ; la vérification des références non
  définies concerne C. L'étape des bibliothèques lance une seconde copie du
  programme avec `popen` (`_popen` sous Windows, pas encore essayé là).
- **Le code pour un autre processeur ne se traduit pas.** L'`asm` écrit pour
  RISC-V (le `wfi` de xv6, les accès aux CSR) passe tel quel ; cette fonction
  est à réécrire pour Vircon32.

## Délibérément hors du périmètre

Pour que le projet reste réalisable, ce sont des limites de conception
permanentes, pas des « pas encore » :

- Les gabarits (les conteneurs ci-dessus en sont un substitut au niveau du
  transpileur)
- Les exceptions et la RTTI
- L'héritage multiple
- La STL complète

## Prérequis

Au minimum :

- Un compilateur C (gcc ou clang) et `make`.

Facultativement :

- **flex**
- **bison**, version 3.x. (Sous macOS, le `/usr/bin/bison` du système est GNU
  bison 2.3, figé pour des raisons de licence : `brew install bison` et placez-
  le en tête de votre `PATH`.)

Construit et testé sous Linux et macOS ; le workflow de publication (voir
[Publications et compilations automatiques](#publications-et-compilations-automatiques))
le construit aussi et lui fait passer un test de fumée sous Windows (x86_64 et
arm64) et Raspberry Pi et, en option, sous OpenBSD et Haiku. Pour Windows (MinGW / MSYS2), les
quelques appels POSIX dont le code source a besoin (`realpath`, `getline`,
`strndup`, `tmpfile`, le séparateur de `PATH`) passent par `src/compat.c`, qui
a une branche Windows pour chacun.

Pour construire des cartouches, il vous faut aussi les DevTools de Vircon32
(`compile`, `assemble`, `packrom`, plus `png2vircon`/`wav2vircon` pour les
ressources) dans votre `PATH`.

## Compilation

```sh
git clone https://github.com/wedge1020/v32cxx v32c++
cd v32c++
make            # builds bin/v32c++
make test       # transpiles every sample in tests/ into out/
```

`make test` montre que chaque transpilation a réussi (ou, pour les échantillons
délibérément invalides, a échoué proprement).

### Avec CMake

Pour ceux qui le préfèrent, `CMakeLists.txt` construit le même transpileur à
partir des mêmes sources (le Makefile reste la compilation principale, et `make
realcheck` reste la vérification avec la vraie chaîne d'outils) :

```sh
cmake -S . -B build              # Release by default
cmake --build build              # build/v32c++
ctest --test-dir build           # transpile every sample (read from the Makefile's test list)
sudo cmake --install build       # see "Installing"
```

flex et bison sont utilisés quand ils sont trouvés
(`-DV32CXX_REGENERATE_PARSER=OFF` les ignore) ; sinon les `src/parser.c`,
`inc/parser.h` et `src/lexer.c` déjà générés sont compilés tels quels, de sorte
qu'une compilation simple n'a besoin que d'un compilateur C et de CMake 3.10+.
Sous **Windows**, construisez avec MinGW-w64 (par exemple depuis un shell MSYS2
UCRT64, `cmake -S . -B build -G "MinGW Makefiles"`) ; MSVC n'est pas pris en
charge (les sources utilisent `getopt_long` et `<unistd.h>`).
`cpack --config build/CPackConfig.cmake` produit un `.tar.gz` (plus un `.deb` /
`.rpm` là où `dpkg-deb` / `rpmbuild` sont disponibles), ou un `.zip` sous
Windows.

## Vérification avec la vraie chaîne d'outils

`make realcheck` va plus loin : il compile, assemble et empaquette chaque
programme généré avec les outils **officiels** de Vircon32, puis démarre chaque
échantillon auto-vérifiant sur une console sans écran avec le BIOS standard et
une carte mémoire neuve. Construisez ces outils une fois (environ une minute ;
il faut `git` et un `g++` C++17, pas de SDL) :

```sh
tools/vircon32/build-tools.sh
make realcheck
```

Un échantillon auto-vérifiant déclare `int test_errors = -1;` et y stocke son
nombre d'erreurs avant de s'arrêter ; la vérification exige 0 (voir
`tests/94sample.cpp`). Un échantillon accompagné d'un `tests/NNsample.input` est
joué avec cette entrée de manette scriptée (`tests/119sample.cpp`, le test de
v32io, l'utilise pour le trafic clavier et souris).

`tools/vircon32/build-tools.sh [COMPUTERSOFTWARE]` construit les `compile`,
`assemble` et `packrom` officiels dans `tools/vircon32/bin/` (via le
`tools/oracle/build.sh` de v32sim) et écrit `bin/BUILD-INFO` : le chemin de
ComputerSoftware utilisé, le `HEAD` git de cette copie, le chemin de v32sim et
la version du compilateur. Il teste d'abord le nouveau compilateur depuis un
répertoire temporaire et s'arrête avec son message s'il ne trouve pas les
en-têtes du SDK (sous macOS, toute la vérification demande un v32sim avec les
correctifs macOS : `SDL_GetBasePath` dans le shim de l'oracle, pas de `sed -i`).
`make realcheck` lance d'abord `build-tools.sh` si
`tools/vircon32/bin/BUILD-INFO` manque, et `make clean` supprime
`tools/vircon32/bin`. `make realcheck-v32cc` fait la même vérification avec
v32cc : `make test` avec `--target=v32cc`, puis
`V32_CHECK_COMPILER=v32cc tools/vircon32/check.sh`, qui compile chaque programme
avec `v32cc -S` et l'assemble avec `v32as` (tous deux depuis le `PATH`, ou
`V32CC`/`V32AS` ; l'`assemble` officiel avec `--standard` si `v32as` manque)
avant de l'empaqueter et de le démarrer de la même façon. `137program` (un test
d'une particularité du compilateur officiel) y est sauté.
`tools/vircon32/check.sh` (ce que lance `make realcheck` après `make test`)
affiche le compilateur utilisé, **refuse un `bin/` sans `BUILD-INFO`**
(construit par un ancien `build-tools.sh`) en demandant de le reconstruire, et
avertit si la copie de ComputerSoftware a avancé depuis la construction. Il
compile et assemble aujourd'hui 249 programmes (4 ne sont pas empaquetés : leurs
ressources `#texture`/`#sound` ne sont pas dans `tests/`) et lance 180
cartouches auto-vérifiantes, dont les constructions `--alloc=arena` et
`--alloc=gc` de `tests/real_variants.txt` (`name source flags`, c'est-à-dire
nom, source et options : ajoutez-y les variantes d'un échantillon qui alloue).
`tools/prune-release.sh [--apply]` est le nettoyeur de publication : par défaut
une simulation, il liste (et avec `--apply` supprime, par `git rm` pour ce qui
est suivi) anciens clones, copies privées des outils de v32sim, scripts de
construction, rapports bison et restes d'éditeur.

Exécuter, profiler et capturer l'écran des cartouches relève de **v32sim**, le lieu unique pour cela : `build-tools.sh` et `check.sh` n'appellent que son `tools/oracle/build.sh` (les `compile`, `assemble` et `packrom` officiels) et son `tools/v32sim-selfcheck.sh`. Faites pointer `V32SIM_HOME` vers une copie de v32sim (par défaut `../v32sim` à côté de ce projet, sinon `../v32sim.git`). Les sources de ComputerSoftware sont trouvées de la même façon (`../ComputerSoftware`, sinon `../ComputerSoftware.git`, ou le chemin donné à `build-tools.sh`) ; à défaut, une copie est clonée dans `../ComputerSoftware` au commit vérifié, jamais dans ce projet. `V32_ORACLE=1 make realcheck` lance plutôt les échantillons auto-vérifiants sur la logique de console officielle, comme second avis.
La charge par image, les cycles par fonction, les captures d'écran et les
lectures de RAM que donnaient `v32prof`, `v32shot` et `v32peek` sont désormais
`--frame-stats`, `--profile-*`, `--dump` et les commandes par lots de v32sim
(`docs/V32IO.fr.md` en a un exemple).

Le `string.h` de la chaîne d'outils est le `c_api/string.h` du projet :
`build-tools.sh` l'installe par-dessus celui des DevTools figées, qui précède la
correction de la retenue d'arrondi de `ftoa()` que vérifie
`tests/130sample.cpp`.

`tools/v32io-script.py` de v32sim écrit de tels scripts à partir d'actions de
clavier et de souris (`docs/V32IO.fr.md`). `wav2vircon` est aussi construit
lorsqu'un vrai SDL2 est installé (`sdl2-config`), pour profiler les démos qui
empaquettent des sons.

## Utilisation

```sh
v32c++ game.cpp                       # writes game.c and game.xml, silently
v32c++ -I path/to/v32c++ -o obj/game.c game.cpp
```

| Option | Signification |
| ------ | ------------- |
| `-o file.c` | chemin de sortie (par défaut : le nom de l'entrée avec `.c` ; `nom-transpiled.c` si cela écraserait l'entrée, comme pour un fichier `.c` ; un dossier de sortie absent est créé) |
| `-c` | n'exige pas de `main` (un fragment de bibliothèque/module) ; avec `--target=v32cc` ou `standard`, un fichier d'un programme transpilé seul et lié comme objet (voir `docs/C_INPUT.fr.md`, *Transpiler les fichiers un par un*) |
| `-I dir`, `--include=dir` | ajoute un répertoire au chemin de recherche des `.hpp`/`.cpp` (répétable) |
| `-D name[=value]`, `-U name` | définit / supprime la définition d'une macro |
| `-v`, `-vv`, `-vvv` | progression ; plus des commentaires explicatifs dans le C généré ; plus des vidages de l'AST, sémantiques et d'abaissement et le journal des notes d'abaissement |
| `-x`, `--no-xml` | n'écrit pas le XML de la cartouche |
| `--xml-preserve-paths` | conserve dans le XML les chemins de `#texture`/`#sound` tels qu'écrits, et écrit le XML à côté du source |
| `--no-build-scripts` | n'écrit pas de scripts de construction (voir plus bas) |
| `--build-scripts[=sh,bat,make]` | lesquels écrire : `Make.sh`, `Make.bat`, un `Makefile` GNU (par défaut `sh,bat`) |
| `--build-script-dir=DIR` | écrit les scripts dans DIR |
| `-MD`, `-MF FICHIER` | écrit un fichier de dépendances pour make (par défaut : la sortie avec `.d`) |
| `--title-opt=TEXTE` | titre de la cartouche optimisée, comme une directive `#titleopt` (et la remplace) |
| `--no-diff-opt-title` | donne à la cartouche optimisée le même titre qu'à la normale, sans ` [optimized]` |
| `-b` | transpile un BIOS plutôt qu'une cartouche |
| `-g` | écrit une carte de débogage ligne C / ligne C++, `<sortie>.c.debug` |
| `--compiler=CMD` | le compilateur C qu'appellent les scripts de construction (défaut `compile`, ou `$V32CXX_COMPILER`) ; `v32cc` reçoit `-S --target-compat=v32cxx` et, avec `-g`, `-g` |
| `--compiler-style=stock\|v32cc` | force la façon d'appeler `--compiler` quand son nom ne le dit pas |
| `--compiler-opt=OPT`, `--assembler-opt=OPT` | une option de plus pour le compilateur C / l'assembleur dans Make.sh et Make.bat, après celles de v32c++ (répétable, un argument chacune) ; `--compiler=v32cc --compiler-opt=-O1` fait écrire à v32cc les indications que lit v32opt |
| `--line-markers` | écrit `#line N "file.cpp"` avant chaque fonction et instruction du C, pour v32cc (voir [Débogage avec v32sim](#débogage-avec-v32sim)) |
| `--target=vircon32`/`v32` | C Vircon32 (la valeur par défaut) |
| `--target=standard`/`std` | C standard portable à la place |
| `--target=v32cc` | C Vircon32 pour v32cc : le `>>` signé et les comparaisons signées restent natifs, et les opérations non signées reçoivent des conversions `(unsigned)` au lieu des appels d'aide (impliqué par `--compiler=v32cc`) |
| `--reject-bit-fields` | fait d'un champ de bits une erreur au lieu d'un avertissement |
| `--no-signed-shift` | imprime `>>` / `>>=` tels qu'écrits (le décalage de Vircon32 est logique ; par défaut un décalage signé est réécrit pour être arithmétique) |
| `--no-unsigned-ops` | imprime `<`, `>`, `/`, `%` d'`unsigned` tels quels (signés sur Vircon32) |
| `--warn-error[=type,...]` | transforme les avertissements de v32c++ en erreurs (pas de fichier de sortie, code 1) ; `--list-warnings` liste les types |
| `--yield-points[=N]` | insère `if (get_cycle_counter() > N) yield();` dans fonctions, boucles et étiquettes (`--yield-func=`, `--yield-counter=` ; `__attribute__((no_yield))` l'évite) |
| `--alloc=malloc\|arena\|gc`, `--no-new-check`, `--heap-words=N`, `--gc-threshold=N` | d'où vient la mémoire de `new`/`new[]`/`std::vector` : le malloc du SDK (par défaut ; un `new` sans mémoire s'arrête avec un message, `--no-new-check` le désactive), une arène libérée d'un bloc ou un ramasse-miettes conservateur à marquage et balayage (`<v32/memory.hpp>`) ; la taille du tas en mots et les mots alloués entre deux collectes |
| `--rename ancien=nouveau` | renomme une fonction/variable dans tout le programme (heurts avec le SDK) |
| `--assembler=CMD`, `--assembler-style=stock\|v32as` | assembleur nommé dans Make.sh / Make.bat (défaut : `$V32CXX_ASSEMBLER`, puis `V32CXX_ASSEMBLER` de config.h, puis `assemble`, ou `v32as` si `--compiler` vaut `v32cc`) ; un nom commençant par `v32as` est lancé avec `-B -c` / `-B -b` |
| `--mklib lib.v32a` | écrit un index de bibliothèque sur les fichiers source donnés (voir `docs/C_INPUT.fr.md`, *Bibliothèques*) |
| `-L dir`, `-lname`, `lib.v32a` | lie avec une bibliothèque : seuls les membres dont le programme a besoin sont pris |
| `--allow-undefined` | avec plusieurs fichiers d'entrée, fait d'une fonction ou variable `extern` utilisée et jamais définie un avertissement plutôt qu'une erreur d'édition de liens |
| `--silence-unused-args` | commence toute fonction qui ignore un paramètre (le `this` d'une méthode qui ne touche aucun membre, l'argument d'un callback) par un `nom;` isolé, que le compilateur Vircon32 compte comme un usage : plus d'avertissement `argument "x" is not used` (il s'arrête après 10). Un peu de code par paramètre |
| `--no-inline-containers` | garde les accesseurs de `std::array`/`std::vector` sous forme d'appels |
| `--version` | affiche la version et termine |

Il est silencieux en cas de succès, comme le compilateur Vircon32 et v32lua ;
les erreurs et avertissements vont sur la sortie d'erreur standard avec le
fichier et la ligne, et le code de sortie est non nul en cas d'erreur. La page
de manuel (`man ./man/fr/man1/v32c++.1`) décrit chaque option en détail.

**`-vv`** sème des commentaires dans le `.c` généré là où la traduction de C++
en C est la moins évidente — vtables, le `this` explicite, ce que deviennent
`new`/`delete`, les destructeurs appelés en sortie de portée, les appels
virtuels — afin que la sortie puisse se lire seule (essayez
`tests/32sample.cpp`). Il ne change jamais le code lui-même. **`-vvv`** ajoute
les vidages internes et un **journal des notes d'abaissement** : une ligne par
endroit où v32c++ a réécrit du code pour contourner une particularité de
Vircon32 (un ternaire remonté dans un `if`/`else`, un `&function` implicite,
une conversion du receveur qui écarte `const`) — essayez `tests/71sample.cpp`.

**`-g`** écrit `<sortie>.c.debug`, une table clairsemée
(`c_path,c_line,cpp_path,cpp_line[,function_name]`) qui rattache les lignes du C
généré à la source, sur le modèle des propres cartes de débogage de Vircon32.

**`-b`** transpile un BIOS : le `<rom>` du XML reçoit `type="bios"`, et v32c++
vérifie qu'il y a exactement un `#texture`, au plus un `#sound` et une
`void error_handler()`, en signalant toutes les violations à la fois.

## Débogage avec v32sim

Le compilateur Vircon32 officiel rejette `#line` ; avec lui, `-g` ne donne donc que la table ligne C/ligne C++ ci-dessus (et son
`<sortie>.c.debug` se joint à la table asm/C du compilateur lui-même). `v32cc` respecte `#line` : avec
`--line-markers` (implicite avec `-g --compiler=v32cc`), le fichier et la ligne C++ traversent jusqu'à l'assembleur (`;@src game.cpp:42`), jusqu'à
`v32as -g` et jusqu'à **v32sim**, qui avance alors pas à pas, pose des points d'arrêt (`break game.cpp:42`), liste la source et montre
les piles d'appels selon les lignes C++, et affiche les variables locales, puisque `v32cc -g` écrit `;@var` pour chaque local C qu'il voit :

Une seule commande fait tout : `v32c++ -g --compiler=v32cc --assembler=v32as game.cpp` écrit un Make.sh qui construit avec
les fichiers de débogage. À la main :

```sh
v32c++ --line-markers game.cpp -o game.c
v32cc -g --target-compat=v32cxx -S game.c -o game.asm      # ;@src game.cpp:N, ;@var, ;@scope
v32as -g game.asm                                           # puis assembler/empaqueter comme d'habitude
v32sim --source -L src game.v32
```

Un `#line` n'est écrit que là où le décompte de lignes du compilateur C différerait, si bien que la plupart des instructions
n'en ont pas besoin ; le code généré ne change pas (sans l'option, la sortie est identique à l'octet près à celle d'avant).
Le code que le transpileur écrit sans équivalent C++ (les allocateurs `v32_new_*`, un appel de destructeur en sortie de
portée, l'épilogue d'une fonction) prend la ligne de l'instruction la plus proche ; l'accolade fermante `}` d'une fonction montre
la ligne suivant sa dernière instruction.

**Noms qu'un débogueur rencontre.** Les variables locales et les paramètres gardent leurs noms C++. Le transpileur écrit aussi :

| Nom | Ce que c'est |
| --- | ------------ |
| `this` | le premier paramètre explicite de chaque méthode |
| `Class__method__sig`, `Class__Class__void`, `Class__dtor__void` | une méthode, un constructeur (`sig` : types des paramètres, `void` s'il n'y en a pas) et un destructeur, en fonctions C |
| `__v32_ret_tmpN`, `__v32_tern_tmpN`, `__v32_ref_tmpN`, `__v32_sret_tmpN` | temporaires pour une valeur de retour (gardée vivante pendant les destructeurs), un `?:` extrait, un argument par référence |
| `__v32_ctor_arr_iN`, `__v32_mctor_iN` | compteurs de boucle qui construisent les éléments de tableau / les membres tableaux |
| `__v32_destroy_globals`, `__v32_globals_live`, `__v32_gret_tmp` | la fonction qui détruit les objets de la portée du fichier (appelée à la fin de `main` et depuis `v32_exit`), son drapeau d'exécution unique et une valeur de `return` retenue pendant son exécution |
| `__v32_byval_x` | un paramètre de type classe passé par pointeur : la fonction le copie dans un local `x` à l'entrée |
| `v32_new_Class`, `v32_delete_Class`, `v32_new_arr_T` | assistants de `new`, `delete` et `new[]` |

Les noms qui commencent par `__v32_` sont ceux du transpileur, pas du programme. v32sim et v32as ignorent les noms `__` dans
`locals`.

## Empaquetage de la cartouche

Un XML d'empaquetage de cartouche est écrit à côté du C généré (`game.xml`), de
sorte que `packrom` n'a pas besoin d'un fichier écrit à la main. Cinq
indications dans la source le remplissent, sur le modèle de celles de v32lua :

```cpp
#title   "My Game"
#titleopt "My Game (fast)"
#version 1.0
#texture Background "background.png"
#sound   jump_sfx   "jump.wav"
```

Un nom ne peut servir qu'une fois : deux indications de même nom (deux
textures, deux sons, ou une texture et un son) sont une erreur qui nomme les
deux lignes. Chaque nom de `#texture`/`#sound` devient un `#define` de son identifiant (0, 1,
2… dans l'ordre, textures et sons comptés séparément), utilisable partout où un
entier est admis (`select_texture( Background )`), et remplit `<textures>` /
`<sounds>` du XML dans cet ordre avec l'extension changée en `.vtex`/`.vsnd`.
`#title`/`#version` définissent les attributs de `<rom>` (sinon « Vircon32
Program » / « 1.0 »). `#titleopt` (facultatif) fixe le titre dans le XML de la
version optimisée, `gameOpt.xml` ; sans lui, ce titre est celui de la cartouche
suivi de ` [optimized]` (`--no-diff-opt-title` les garde identiques). Le `<binary path>` du XML est le chemin de `-o` avec
`.vbin`.

`packrom` lit tous les chemins du XML relativement au XML lui-même ; par
défaut le XML ne contient donc que des noms de fichier : avec `-o obj/game.c`
et `#texture Ship "textures/ship.png"` on obtient `obj/game.xml` avec
`<binary path="game.vbin" />` et `<texture path="ship.vtex" />`, c'est-à-dire
que les `.vbin`/`.vtex`/`.vsnd` sont attendus à côté du XML. Si deux
ressources aboutissent au même nom, la première le garde et la suivante
conserve juste assez de répertoires pour se distinguer : `textures/ship.png`
puis `textures/extra/ship.png` donnent `ship.vtex` et `extra/ship.vtex` (le
second `.vtex` est attendu dans `obj/extra/`). Un jumeau pour la version
optimisée est écrit à côté (`obj/gameOpt.xml`, dont `<binary>` est
`gameOpt.vbin`). `--xml-preserve-paths`
conserve au contraire le chemin de chaque directive tel qu'écrit
(`textures/ship.vtex`), écrit le XML dans le répertoire du *fichier source*
— ou dans son parent, quand la source est dans un répertoire `src/` dont le
parent a (ou, via `-o`, reçoit) un `obj/`, le même endroit que les scripts de
compilation — et fait de `<binary>` le chemin du `.vbin` relatif à celui-ci.

### Musique et effets sonores : `#tone` (V32SYNTH)

`#tone tunes "music/chiptune.tone"` lit un fichier V32SYNTH (instruments, morceaux et effets sonores écrits en MML, le
format que partagent v32lua, v32cc, V32BASIC et v32as), ajoute un `#sound` par forme d'onde utilisée (le WAV est écrit à
côté du `.tone`), place les notes dans une table en ROM et définit `tunes_theme`, `tunes_lead`, ... pour le lecteur de
`v32/synth.hpp` : `synth_play(tunes_theme)`, `synth_sfx(tunes_coin)`, `synth_note(...)` et `synth_update()` une fois
par image. Un morceau coûte 2 mots par note au lieu d'un long VSND. Voir [`docs/SYNTH.fr.md`](docs/SYNTH.fr.md).

### Cartes de tuiles : `#tilemap`

`#tilemap NOM "niveau.tmx" ["Calque"]` lit un calque de tuiles d'une carte [Tiled](https://www.mapeditor.org) (le premier,
sauf si un calque est nommé) et définit `NOM[y][x]`, une table en ROM avec la ligne 0 en haut, et les constantes
`NOM_WIDTH`, `NOM_HEIGHT`, `NOM_TILE_WIDTH` et `NOM_TILE_HEIGHT`. C'est la même ligne que celle qu'accepte v32cc.

```cpp
#tilemap Level "maps/level.tmx"
#tilemap Walls "maps/level.tmx" "walls"

int sum = 0;
for( int y = 0; y < Level_HEIGHT; y++ )
    for( int x = 0; x < Level_WIDTH; x++ )
        sum += Level[y][x];
```

Une case contient le numéro de la tuile dans son jeu de tuiles (`gid - firstgid`) ; une case vide vaut 0, comme la
tuile 0. Les marques de retournement et de rotation sont abandonnées, avec un avertissement (`--warn-error=tilemap`). La
carte est en lecture seule et, comme pour tout tableau ici, les indices ne sont pas vérifiés. Le fichier est cherché comme
celui de `#tone` (à côté du source, puis dans les chemins `-I`) et figure dans la sortie de `-MD`. Les cartes infinies ne
sont pas lues.

Pour v32cc la ligne lui est transmise, avec le chemin réécrit (v32cc 20261224-dev ou plus récent) ; pour le compilateur
officiel les nombres sont écrits dans le C généré sous forme de table en ROM. Dans un programme de plusieurs fichiers,
écrivez la ligne dans chaque `.cpp` qui utilise la carte, ou dans un `.hpp` qu'ils incluent (un `.h`, transmis tel quel,
n'est pas lu pour les indications). Deux lignes `#tilemap` de même nom doivent désigner le même fichier et le même calque.

Une carte déjà convertie en `.vmap` (`tiled2vircon`, ou `MEDIAtoVIRCON map.tmx`) se nomme de la même façon, suivie de sa
taille en tuiles, car le fichier ne contient que les numéros de tuile :

```cpp
#tilemap Ground "ground.vmap" 40 30     // 40 x 30 tuiles
#tilemap Sky "sky.vmap" 40              // 40 de large ; la hauteur est calculée
```

La largeur est nécessaire ; la hauteur, si elle est donnée, est vérifiée. Les deux sont des nombres entiers écrits tels
quels, pas des macros. Donnez les deux : une largeur fausse qui divise le nombre de tuiles donne une carte décalée sans que
cela se voie. Il n'y a ni `NOM_TILE_WIDTH` ni `NOM_TILE_HEIGHT`. Un nombre inférieur à 0 reste tel quel. Une largeur
absente, une taille que les tuiles ne remplissent pas et un fichier qui n'est pas un `.vmap` (vide, ou pas 4 octets par
tuile) sont des erreurs. `tiled2vircon` écrit 0 pour une tuile retournée horizontalement ; les versions jusqu'à la
v26.11.05 écrivent aussi un fichier abîmé à partir d'une carte dont le format de calque de tuiles est Base64 (utilisez CSV,
ou `MEDIAtoVIRCON`). Pour v32cc un `.vmap` demande v32cc 20261229-dev ou plus récent. Si vous avez le `.tmx`, il est plus
simple de nommer celui-là.

### Scripts de compilation

Chaque fois que le XML est écrit, v32c++ écrit aussi `Make.sh` (bash) et
`Make.bat` (Windows), dans le style des projets d'exemple Vircon32, à partir des
mêmes informations : transpiler (v32c++ de nouveau, avec vos options
`-I`/`-D`/`-U`/`-b`/`-g` et `--no-build-scripts`), `compile`, `assemble`,
`png2vircon` pour chaque `#texture`, `wav2vircon` pour chaque `#sound`, et
`packrom`. Ils sont écrits à côté du source, ou dans son répertoire parent quand
le source est dans un répertoire `src/` et que ce parent a (ou, via `-o`, reçoit)
un `obj/` ; tous les chemins sont relatifs à ce dossier, et les scripts s'y placent d'abord. Chaque script vérifie d'abord que les outils utilisés sont dans le `PATH`
(si `v32c++`, `compile`... manque, il s'arrête avec « ERROR: X is needed to build,
but was not found in PATH »). Si
`v32opt` est trouvé à l'exécution, la version optimisée (`v32opt -O3`,
`gameOpt.vbin`, `gameOpt.xml`, `bin/gameOpt.v32`) est aussi produite ; sinon elle
est ignorée avec une note. `NO_OPT` (n'importe quelle valeur) la saute, `V32OPT`
nomme un autre optimiseur et `V32OPT_FLAGS` remplace `-O3`, comme dans les
scripts de v32as, v32cc et v32lua. Un échec dans les étapes optimisées n'est
qu'un avertissement, et un `bin/gameOpt.v32` antérieur est supprimé au début de
chaque compilation. Un `Make.sh`/`Make.bat` que v32c++ n'a pas écrit n'est
jamais écrasé (un avertissement est affiché). `--no-build-scripts` désactive
tout cela, tout comme `-x`.

#### Makefile, autres formats multimédia et messages

Ce qui suit fonctionne de la même façon dans les scripts de construction de v32as, v32cc, v32c++ et v32lua.

* **Quels scripts.** `--build-scripts=sh,bat,make` accepte n'importe lesquels des trois. `sh,bat` sont écrits par défaut avec le XML. `--build-script-dir=DIR` (ou `--build-script-dir DIR`) les place ailleurs. `--titleopt` est accepté comme `--title-opt`. `-MD` / `-MF FICHIER` écrivent un fichier de dépendances pour make. Le compilateur et l'assembleur sont inscrits par leur nom dans les scripts (`--compiler`, `--assembler`).
* **Le Makefile** (GNU make) reprend les étapes de `Make.sh` : `make` construit, `make clean` supprime ce qui a été construit. Il reconstruit ce qui a changé, en suivant les sources, les en-têtes et les bibliothèques. Un `Makefile` sans la marque `Generated by v32c++` n'est jamais remplacé.
* **Variables**, dans l'environnement de `Make.sh` / `Make.bat` ou sur la ligne de `make` : `V32CXX`, `PACKROM`, `PNG2VIRCON`, `WAV2VIRCON`, `MEDIACONV` et `V32OPT` désignent des programmes ; `V32OPT_FLAGS` remplace `-O3` ; `NO_OPT=1` saute la construction optimisée.
* **Textures et sons.** Les `.png` et `.wav` sont convertis par `png2vircon` et `wav2vircon` des DevTools ; [MEDIAtoVIRCON](https://github.com/wedge1020/MEDIAtoVIRCON) les remplace quand le convertisseur officiel est introuvable, ou toujours avec `FORCE_MEDIACONV=1`. Les autres formats (`.jpg`, `.gif`, `.bmp`, `.tga`, `.webp`, ... pour les textures ; `.mp3`, `.ogg`, `.flac`, `.opus`, ... pour les sons) sont convertis par `MEDIAtoVIRCON`, nécessaire seulement à un projet qui déclare un tel fichier. Dans une construction de BIOS, les sons qu'il convertit reçoivent `--bios` (la limite de son du BIOS). Un `.vtex` ou `.vsnd` ne demande aucune conversion.
* **Noms identiques.** Deux fichiers qui donneraient le même fichier converti (`a.png` et `a.jpg` dans un dossier) deviennent `a.vtex` et `a_2.vtex`.
* **Une étape optimisée qui échoue** est un avertissement, et la cartouche normale est tout de même construite (`make` continue aussi). L'ancien `bin/NOMOpt.v32` est supprimé.

Les messages :

```
note: v32opt not used -- skipping the optimized (Opt) build
warning: v32opt failed -- skipping the optimized (Opt) build
warning: the optimized code did not assemble -- skipping the optimized (Opt) build
warning: the optimized cartridge was not packed
ERROR: NAME is needed to build, but was not found in PATH
ERROR: NAME is needed to convert media other than PNG and WAV, but was not found in PATH
```

```
v32c++ ... --build-scripts=sh,bat,make ...
make
make NO_OPT=1
MEDIACONV=/opt/v32/MEDIAtoVIRCON ./Make.sh
```

## Dialectes de sortie

`--target=vircon32` (la valeur par défaut) émet du C Vircon32, avec toutes les
particularités de ce dialecte prises en charge : pas de mot-clé `struct` dans
les références de types, déclarateurs de tableaux et de pointeurs de fonction
inversés, `void main(void)`, `NULL`, pas d'opérateur ternaire ni virgule,
paramètres et retours d'un mot, `&` sur les noms de fonctions, et le reste
catalogué dans [`docs/VIRCON32_QUIRKS.fr.md`](docs/VIRCON32_QUIRKS.fr.md).
`--target=standard` émet à la place du C portable (sans XML ni carte de
débogage), pour utiliser v32c++ comme un traducteur C++ vers C ordinaire ou
pour vérifier la sortie avec `gcc` ; `main` y conserve son type de retour
déclaré.

`--target=v32cc` est du C Vircon32 écrit pour
[v32cc](https://github.com/wedge1020/v32cc) plutôt que pour le compilateur
officiel. v32cc décale déjà les `int` de façon arithmétique, et compare et
divise les valeurs `unsigned` comme non signées ; au lieu des réécritures
`__v32_sar`, `__v32_udiv`/`__v32_umod` et d'inversion du signe dont le
compilateur officiel a besoin, la sortie garde le `>>` signé tel quel et met
une conversion `(unsigned)` sur les opérandes d'un `>>`, `<`, `>`, `<=`,
`>=`, `/` ou `%` non signé, pour que v32cc choisisse l'instruction non signée
quel que soit le type affiché. Tout le reste est identique à
`--target=vircon32`. `--compiler=v32cc` (ou un `V32CXX_COMPILER` commençant
par `v32cc`) l'active sauf si un `--target` est donné.

## Démos

| Démo | Langage | Ce que c'est |
| ---- | ------- | ------------ |
| [`demos/cxx/tempest_32k`](demos/cxx/tempest_32k/README.md) | C++ | un jeu de tir en tube dans le style de TEMPEST, multi-fichiers |
| [`demos/cxx/space_invaders`](demos/cxx/space_invaders/README.md) | C++ | « SPACE INVADERS++ », avec bonus, multi-fichiers |
| `demos/cxx/star_raiders` | C++ | un jeu spatial dans le style de Star Raiders |
| [`demos/cxx/v32io`](demos/cxx/v32io/README.md) | C++ | exemples clavier et souris (nécessitent un périphérique v32io) |
| [`demos/c/rogue`](demos/c/rogue/README.md) | C | Rogue 5.4.4 d'Unix, transpilé à partir de ses sources |
| [`demos/c/spyvsspy`](demos/c/spyvsspy/README.md) | C | un jeu Spy vs Spy en C pur, et une sonde de couverture du C |

`make -C demos` construit chaque démo qui possède un Makefile (chacune a besoin
de `v32c++` et des DevTools dans le `PATH` ; les jeux C++ utilisent aussi
`v32opt` lorsqu'il est installé).

## Documentation

| Document | Ce qu'il couvre |
| -------- | --------------- |
| [`man/fr/man1/v32c++.1`](man/fr/man1/v32c++.1) | la page de manuel : chaque option, le langage, le préprocesseur, l'empaquetage |
| [`man/fr/man3/`](man/fr/man3) | pages de la section 3v32 pour les en-têtes : `v32c++-headers(3v32)` pour commencer, puis `video.hpp`, ..., `v32c++-string`, `v32libc`, `v32curses`, ... |
| [`docs/V32IO.fr.md`](docs/V32IO.fr.md) | prise en charge du clavier et de la souris (`v32/keyboard.hpp`, `v32/mouse.hpp`) |
| [`docs/C_INPUT.fr.md`](docs/C_INPUT.fr.md) | transpiler du C, et la bibliothèque C de `libc/` |
| [`docs/SYNTH.fr.md`](docs/SYNTH.fr.md) | `#tone` et `v32/synth.hpp` : musique et effets sonores avec V32SYNTH |
| [`docs/STRING.fr.md`](docs/STRING.fr.md) | le `std::string` intégré |
| [`docs/GENERICS.fr.md`](docs/GENERICS.fr.md) | `std::array` et `std::vector` |
| [`docs/NATIVE_PASSTHROUGH.fr.md`](docs/NATIVE_PASSTHROUGH.fr.md) | types `native` pour les structures d'en-têtes C |
| [`docs/INLINE_ASSEMBLY_SUPPORT.fr.md`](docs/INLINE_ASSEMBLY_SUPPORT.fr.md) | instructions `asm` |
| [`docs/VIRCON32_QUIRKS.fr.md`](docs/VIRCON32_QUIRKS.fr.md) | toutes les façons dont le C de Vircon32 diffère du C standard, et comment chacune est traitée |
| [`docs/DESIGN_NOTES.md`](docs/DESIGN_NOTES.md) | les rouages internes et tout l'historique du développement (en anglais seulement) |
| [`docs/TRANSPILER_REPORT.md`](docs/TRANSPILER_REPORT.md) | le rapport de lacunes du premier portage de Space Invaders, avec l'état actuel (en anglais seulement) |

Le README et les documents de référence (tous sauf `DESIGN_NOTES.md` et
`TRANSPILER_REPORT.md`) sont disponibles en anglais, en espagnol (`.es.md`) et
en français (`.fr.md`), et les pages de manuel aussi dans `man/es/` et
`man/fr/`.

## Organisation du projet

```
src/            implementation (.c, plus the flex/bison sources)
  lexer.l       flex scanner
  parser.y      bison GLR grammar
  prescan.c     the C++-side preprocessor: include resolution, #define,
                #if, line markers -- runs before the lexer
  macro.c       macro table, expander and #if evaluator for prescan.c
  ast.c         the AST built while parsing
  symtab.c      scoped symbol table (typedef/class/native names, and the
                lexer's qualified-name handling)
  sema.c        semantic analysis: class layouts, out-of-line definition
                matching, name mangling, access control, overload
                resolution, native-type checks
  lower.c       lowering: struct layout, this-injection, calls and
                virtual dispatch, references, new/delete, vtables,
                constructors/destructors, by-value structs, Vircon32
                quirk rewrites (ternary, comma, &function, casts)
  cmode.c       C input (.c files): tags, prototypes, main's parameters,
                variadic calls (docs/C_INPUT.md)
  codegen.c     C code generator (Vircon32 or --target=standard)
  generic.c     std::array<T, N> / std::vector<T> (docs/GENERICS.md)
  stdstring.c   the built-in <string> text (GENERATED from lib/string by
                tools/embed-header.sh; docs/STRING.md)
  cartxml.c     cart-packing XML generation
  debugmap.c    the -g debug map
  pathutil.c    filename-extension helper
  compat.c      the POSIX calls that differ on Windows
  main.c        command line (see "Using it")
inc/            headers for the above, plus:
  driver.h      state shared between the lexer and parser
  v32cxx.h      project identity: VERSION (the single source), AUTHOR, URL
  config.h      build-time configuration: include search paths, their
                environment variables, limits
lib/string      the source of the built-in <string> header
libc/           for C input: a small C library, an 80x24 text terminal on
                the BIOS font, curses, memory-card files
v32/            C++ headers for the Vircon32 C API, plus v32io.hpp,
                keyboard.hpp and mouse.hpp (keyboard and mouse)
c_api/          copies of the Vircon32 SDK's own C headers, for reference
tests/          NNsample.cpp / .c inputs run by `make test` (some
                deliberately invalid); self-checking ones run by
                `make realcheck`; 119sample.{actions,input} is scripted
                v32io input
demos/          example programs, C (demos/c) and C++ (demos/cxx)
docs/           the documents listed above (+ .es.md / .fr.md translations)
man/            man1/v32c++.1, the manual page (`man ./man/man1/v32c++.1`);
                man3/*.3v32, the header pages and their aliases
                (`man -M man 3v32 v32libc`); es/ and fr/, the same pages
                translated (`man -M man/es 3v32 v32libc`); vircon32/, the
                Vircon32 SDK's own pages (emulator and DevTools commands in
                man1/, the C library headers in man3/:
                `man -M man/vircon32 3v32 string.h`)
CMakeLists.txt  the CMake build, install and packaging (see "With CMake")
cmake/          cmake_uninstall.cmake.in, for CMake's `uninstall` target
scripts/        smoke_test.sh and stage_package.sh (the release workflow's
                checks and package layout), install_docs.sh (documentation
                install, for DEST_LANG)
.github/        workflows/release-builds.yml, the build and release workflow;
                release-notes.md, the release page text it publishes
docs/AGENTS.md  notes for AI coding agents working on the project
tools/
  embed-header.sh   regenerates src/stdstring.c from lib/string
  prune-release.sh  removes stale, duplicate and generated files (dry run;
                    --apply uses git rm for tracked ones)
  vircon32/         build-tools.sh (builds the real Vircon32 toolchain
                    into bin/ through v32sim, finding ../v32sim(.git) and
                    ../ComputerSoftware(.git), and writes bin/BUILD-INFO)
                    and check.sh (`make realcheck`; refuses a bin/ without
                    BUILD-INFO); every runner, profiler and debugger is
                    v32sim's
```

(L'arborescence est volontairement laissée en anglais : ce sont les noms et
commentaires des fichiers tels qu'ils figurent dans le dépôt.)

## Installation

Une installation pour tout le système place chaque chose là où une
configuration Vircon32 l'attend. Le binaire et la page de manuel vont là où
vont les commandes et les pages de manuel ; les en-têtes, la bibliothèque C et
les documents vont sous `v32tools/`, le dossier que partagent les outils de la
communauté (les fichiers de v32opt, et les en-têtes de v32lua dans
`v32tools/include/v32lua`), à côté des `DevTools/` officiels :

| | Linux / macOS | Windows (CMake) |
| --- | --- | --- |
| transpileur (`v32c` en est une copie) | `/usr/local/bin/v32c++`, `/usr/local/bin/v32c` | `C:\Program Files\Vircon32\v32tools\v32c++.exe`, `v32c.exe` |
| pages de manuel (celles de v32c++, et celles du SDK Vircon32 de `man/vircon32/`, côte à côte) | `/usr/local/share/man/man1/*.1.gz`, `/usr/local/share/man/man3/*.3v32.gz` (compressées avec gzip ; les alias sont des liens symboliques) | `...\v32tools\docs\v32c++\man1`, `...\man3` |
| en-têtes C++ (`v32/`) | `/usr/local/Vircon32/v32tools/include/v32c++/v32` | `...\v32tools\include\v32c++\v32` |
| bibliothèque C (`libc/`) | `/usr/local/Vircon32/v32tools/include/v32c++/libc` | `...\v32tools\include\v32c++\libc` |
| documentation | `/usr/local/Vircon32/v32tools/docs/v32c++` | `...\v32tools\docs\v32c++` |

L'une ou l'autre compilation s'en charge :

```sh
sudo make sysinstall                          # Linux / macOS
sudo make sysuninstall

sudo cmake --install build                    # any system (prefix: /usr/local,
sudo cmake --build build --target uninstall   #   or C:/Program Files/Vircon32)
```

Le répertoire des en-têtes est compilé dans le transpileur, si bien qu'après
l'installation, `#include <v32/video.hpp>` (ou `<v32/keyboard.hpp>`, ...)
fonctionne depuis n'importe quel répertoire sans `-I`, et l'entrée en C trouve
de la même façon la `libc` installée. Avec CMake, choisissez un autre
emplacement à la configuration
(`cmake -S . -B build -DCMAKE_INSTALL_PREFIX=/opt/vircon32`) et le transpileur
cherchera là ;
`-DV32CXX_INSTALL_INCLUDEDIR=...` (et `BINDIR`, `MANDIR`, `DOCDIR`) déplacent
une seule partie. La désinstallation ne retire que les fichiers propres à
v32c++, puis `v32tools/` (et sous Linux / macOS `Vircon32/`) seulement s'il ne
reste rien d'autre dedans. Sous Windows, ajoutez
`C:\Program Files\Vircon32\v32tools` à votre `PATH`, comme pour les DevTools.

**Langue de la documentation.** Par défaut, les deux compilations installent les
documents dans toutes les langues (`README.md`, `README.es.md`, `README.fr.md`,
`docs/V32IO.fr.md`, ...) et les pages de manuel en anglais ainsi que les pages
traduites dans les arborescences de langue standard (`man/es/` est installé dans
`/usr/local/share/man/es/man1` et `man3`, `man/fr/` dans `.../fr/man1` et
`man3`, de sorte que `man` choisit la langue d'après `LANG`). `DEST_LANG=es` ou
`DEST_LANG=fr` (`sudo make sysinstall DEST_LANG=fr`, ou
`cmake -S . -B build -DDEST_LANG=fr`) installe à la place uniquement cette
langue : le README et les documents traduits sous ces noms simples (avec les
liens entre eux ajustés), à côté des documents qui n'existent qu'en anglais
(`docs/DESIGN_NOTES.md`, ...), et les pages de manuel dans cette langue
directement dans `man1` et `man3`. `DEST_LANG=en` n'installe que les documents
et les pages de manuel en anglais. Les pages du SDK Vircon32 (`man/vircon32/`)
n'existent qu'en anglais et sont toujours installées.

`make install` / `make uninstall` copient à la place uniquement le binaire dans
`~/bin`. Les valeurs d'installation par défaut de la compilation par Makefile
(le répertoire des en-têtes, les noms des variables d'environnement, quelques
limites) se trouvent dans [`inc/config.h`](inc/config.h) ; changez-en une là et
recompilez, ou remplacez-la lors de la construction :

```sh
make CFLAGS="-Wall -Wextra -g -Iinc -MMD -MP -DV32CXX_INCLUDE_PATH='\"/opt/v32tools/include/v32c++\"'"
```

## Gestion des versions

La version est `YYYYMMDD-statut` (`-dev` ou `-release`), le même schéma que
v32lua, et elle vit en un seul endroit : `VERSION` dans
[`inc/v32cxx.h`](inc/v32cxx.h), que `v32c++ --version` affiche. Pour la changer,
modifiez-la là et lancez `make version`, qui l'estampille (avec la date du jour)
dans l'en-tête `.TH` de chaque page de manuel de `man/man1` et `man/man3` qui
nomme v32c++, ainsi que dans celles de `man/es/` et `man/fr/` (avec la date dans
la langue de chacune). Les pages alias et les pages d'autres projets (celles du
SDK Vircon32, dans `man/vircon32/`) sont laissées intactes, et une page déjà à
jour n'est pas réécrite.

## Publications et compilations automatiques

[`.github/workflows/release-builds.yml`](.github/workflows/release-builds.yml)
(sur le modèle de celui de v32lua) ne s'exécute que lorsqu'il est lancé à la
main, depuis l'onglet Actions, comme une exécution `test` ou `release` (rien ne
s'exécute lors d'un push). Les tâches :

| Tâche | Ce qu'elle fait |
| ----- | --------------- |
| Read Version | lit `VERSION` dans `inc/v32cxx.h` ; vérifie que `make version` l'a estampillée dans les pages de manuel (un avertissement pour une exécution `test`, une erreur pour une `release`), que `man/vircon32/` et `man/` ne partagent aucun nom de page, et que chaque page alias mène quelque part |
| Test Against the Vircon32 Toolchain | `make realcheck` (ci-dessus), avec la chaîne d'outils mise en cache entre les exécutions |
| CMake Build, Test and Install | configurer, construire, `ctest`, puis `cmake --install` dans un répertoire temporaire, en vérifiant le binaire, les en-têtes et chaque page de manuel, compressée, les alias en liens (Linux et macOS) |
| Build | Windows (x86_64, arm64), macOS (x86_64, arm64), Linux (x86_64, arm64, Raspberry Pi) et, en option, OpenBSD et Haiku, chacun testé en fumée (`scripts/smoke_test.sh`) et zippé (`scripts/stage_package.sh`) |
| Release | pour une exécution `release` : une publication GitHub `v<VERSION>` pour le commit qui a été construit, avec tous les zips, un `SHA256SUMS.txt` et le texte de [`.github/release-notes.md`](.github/release-notes.md). Elle reste à l'état de brouillon, à relire et publier à la main, sauf si l'exécution a été lancée avec `publish_release` coché, ce qui la publie aussitôt ; une version `-dev` est marquée comme préversion |

**Zips de publication sur votre propre ordinateur.** `make release-build` crée le zip de publication de ce système, le
teste et le place dans `build/dist/`, comme le workflow de publication ; `make release-upload` l'ajoute à la version
publiée sur GitHub, avec sa somme de contrôle (il demande d'abord, et a besoin de `gh`). C'est pour quand GitHub n'a
pas de Mac libre : les zips macOS du workflow sont facultatifs. Sur un Mac, `MAC_ARCH=x86_64` ou `arm64` crée celui de
l'autre type. `make archive` copie aussi ces zips dans `../`.

Un zip de publication se décompresse directement dans `v32tools/`
(`/usr/local/Vircon32/v32tools` ou `<Program Files>/Vircon32/v32tools`) : le
binaire, `include/v32c++/` (`v32/` et `libc/`) et `docs/v32c++/` avec les
documents et les pages de manuel dans `man1/` et `man3/`, celles de v32c++ et
celles du SDK Vircon32 ensemble (`man -M docs/v32c++ 3v32 string.h`). Pour
publier : définissez `VERSION`, lancez `make version`, mettez à jour le texte de
`.github/release-notes.md` (`@VERSION@` y devient la version), faites un commit,
puis lancez le workflow avec `release` ; relisez ensuite le brouillon sur la page
Releases et cliquez sur **Publish release** (ou cochez `publish_release` en
lançant le workflow, pour sauter cette étape).

## Collaboration avec l'IA

Cet outil a été développé en étroite collaboration avec une IA. J'hésite à le
qualifier de « vibe-coded », car j'ai quelques connaissances et une certaine
expérience des bases. Mais je n'aurais certainement pas atteint ce niveau de
fonctionnalité en si peu de temps sans la participation active de l'IA. J'ai
le sentiment d'avoir tenu davantage un rôle de « chef de projet » : dicter la
direction, résoudre les problèmes, déboguer quand il le fallait.

Même si je ne connais peut-être pas chaque recoin du code aussi bien que si je
l'avais entièrement écrit moi-même, j'apprécie l'effet de levier que cela
procure pour créer de nouveaux outils que je peux utiliser en classe, partager
avec la communauté, et concrétiser plus vite mes idées.

Je sais que cela peut franchir, ou constituer, une limite d'un flou/d'une
acceptabilité douteux pour certains. Mais, comme outil de niche dans un
environnement de niche, il est tout aussi facile de l'ignorer.

## Retours

Ceci est construit au grand jour comme un projet pédagogique et partagé avec la
communauté Vircon32 — si quelque chose casse, se transpile mal, ou si vous
aimeriez qu'une fonctionnalité C++ particulière soit priorisée, veuillez ouvrir
un ticket sur <https://github.com/wedge1020/v32cxx>.
