# v32cxx: transpilador de C/C++ para Vircon32

[Versión en inglés / in English](README.md) | [Versión en francés / en français](README.fr.md) <!-- langlinks -->

**Un transpilador de un subconjunto de C/C++ a C, orientado al compilador de C de la
consola de fantasía [Vircon32](https://www.vircon32.com).**

El proyecto es **v32cxx**; construye dos programas, `v32c++` (entrada en C++ o
en C) y `v32c` (el mismo programa, con nombre propio para la entrada en C).

`v32c++` te permite escribir juegos y programas para Vircon32 en un subconjunto
de C++ — clases, herencia, constructores y destructores, funciones virtuales,
sobrecarga de operadores, referencias, `std::string`, `std::vector` — y los
traduce al C que la cadena de herramientas de Vircon32 ya sabe construir. Es el
enfoque que adoptó el `cfront` original de Bjarne Stroustrup en los años 80: en
lugar de compilar C++ directamente a código máquina, traducirlo primero a C y
dejar que un compilador de C existente y de confianza haga el resto. También
lee C puro (incluido el C antiguo de Unix), y se encarga de todo lo que el
dialecto de C de Vircon32 hace de forma distinta.

> **Estado: funcional.** Toda la canalización — preprocesamiento, análisis
> sintáctico, análisis semántico, bajada (*lowering*) y generación de código —
> funciona de principio a fin y se comprueba con el compilador, el ensamblador y
> la consola **reales** de Vircon32 (`make realcheck`: 249 programas compilados
> y ensamblados, 180 de ellos con autocomprobación en tiempo de ejecución en una
> consola sin pantalla). Con él se construyen cinco demos de buen tamaño (tres
> juegos en C++, un port de Rogue y un Spy vs Spy en C puro). Consulta las [Limitaciones
> conocidas](#limitaciones-conocidas) para ver con honestidad lo que falta.

## Por qué existe esto

Cuatro públicos, un solo proyecto:

0. **Una exploración histórica.** La primera implementación de C++ (`cfront`)
   fue un transpilador que funcionaba de manera similar. Emprender algo así ha
   sido muy interesante: ha revelado patrones y una serie de consideraciones que
   de otro modo quizá no habrían salido a la luz.

1. **Una herramienta de enseñanza.** Nació como material para un curso que
   enseña programación de videojuegos en Vircon32, empezando por C puro y
   avanzando hacia C++ y el diseño orientado a objetos. Mostrar a los
   estudiantes *cómo* una función virtual o un constructor se analiza, se
   resuelve y se baja a C puro es tan importante como tener una herramienta que
   funcione — por eso el C generado está pensado para leerse (ver `-vv`).

2. **Una herramienta para la comunidad.** La comunidad de homebrew de Vircon32
   escribe sus juegos en C; esto permite optar por un pequeño subconjunto de
   C++ bien entendido, sin el peso de las plantillas, las excepciones o una STL
   completa.

3. **Una puerta de entrada para C normal.** El compilador de C de Vircon32
   implementa un subconjunto de C con diversas peculiaridades sintácticas (las
   declaraciones de arreglos y la sintaxis de declaración de punteros a función,
   entre otras). Si usas `v32c`/`v32c++` como analizador de entrada, también
   traducirá C normal al dialecto de C de Vircon32 para su compilación,
   reduciendo al mínimo la curva de aprendizaje para empezar a desarrollar.

**No** pretende ser compatible con todo C++ — ver [Deliberadamente fuera del
alcance](#deliberadamente-fuera-del-alcance).

## Contenido

- [Qué soporta](#qué-soporta)
- [Cabeceras de C++ para la API de Vircon32](#cabeceras-de-c-para-la-api-de-vircon32)
- [Gestión de memoria](#gestión-de-memoria)
- [Teclado y ratón: v32io](#teclado-y-ratón-v32io)
- [Limitaciones conocidas](#limitaciones-conocidas)
- [Requisitos](#requisitos) · [Compilación](#compilación) · [Verificación con la cadena de herramientas real](#verificación-con-la-cadena-de-herramientas-real) · [Depuración con v32sim](#depuración-con-v32sim)
- [Uso](#uso) · [Empaquetado del cartucho](#empaquetado-del-cartucho) · [Dialectos de salida](#dialectos-de-salida)
- [Demos](#demos) · [Documentación](#documentación) · [Estructura del proyecto](#estructura-del-proyecto)
- [Instalación](#instalación) · [Versionado](#versionado) · [Comentarios](#comentarios)

## Qué soporta

### Clases y objetos

- `class` y `struct` (la única diferencia es el acceso por defecto),
  `public`/`protected`/`private` (se aplican, también a través de la herencia),
  clases y funciones `friend`, declaraciones adelantadas (`class X;`), clases
  dentro de espacios de nombres.

- **Herencia simple**, con conversiones de puntero y de referencia de derivada
  a base; un `typedef` de una clase también nombra una base (`typedef Base B; class D : public B { D() : B(3) {} };`).

- **Constructores y destructores**, dentro o fuera de la clase; constructores
  sobrecargados; constructores de copia; argumentos por defecto. Listas de
  inicialización de miembros para clases base (`: Base(args)`), miembros
  primitivos (`: x(v)`, en orden de *declaración*, como exige C++) y miembros
  que son objetos (`: mVel(vx, vy)`). Inicializadores de miembros por defecto
  dentro de la clase (`int mLives = 3;`), también para un arreglo de objetos
  (`Counter m[2] = { {1}, Counter(2) };`, o `Holder() : m{ {1}, {2} } {}`:
  cada elemento se construye en su sitio; los que faltan se construyen por
  defecto). Una base con constructor por defecto se construye implícitamente;
  los destructores se encadenan a los miembros y a las bases (también a los
  arreglos miembro, de cualquier número de dimensiones, del último elemento al
  primero).

- Objetos en la pila (`Shape s;`, `Shape s(7);`), como temporales sin nombre
  (`return Vec(x, y);`, `v.push_back(Enemy(1, 2, 3));`), en arreglos
  (construidos y destruidos elemento por elemento, incluidos los arreglos
  miembro; `Enemy a[2] = { Enemy(1), {2} };` construye cada elemento en su
  sitio, como C++17, también con varias dimensiones y en el ámbito de archivo), en el ámbito de archivo (construidos al comienzo de `main`, con los
  argumentos del constructor si se indican, y destruidos, el último primero, cuando `main` termina) y en el montón con `new`/`delete`/`new[]`/`delete[]` (elementos construidos y destruidos; arena o recolector de basura opcionales: véase *Gestión de memoria*).
  Los destructores se ejecutan en cada salida de ámbito: la llave de cierre,
  `return`, `break`, `continue`.

- Funciones **`virtual`** y despacho dinámico mediante vtables, funciones
  virtuales puras (`= 0`), destructores virtuales (`delete` a través de un
  puntero a la base).

- **Sobrecarga de operadores**: aritméticos, de comparación, de asignación
  compuesta, el menos unario y `!`, asignación, `[]`, llamada de función `()`
  (objetos función: `f(5)` sobre un objeto) e `++`/`--` prefijo y posfijo
  (`operator++()` / `operator++(int)` de C++), como miembros o como funciones
  libres, usados con sintaxis natural (`a + b`, `list[i]->draw()`, `++it`,
  `it++`). También `% & | ^ << >>` y `%= &= |= ^= <<= >>=`, `+` `-` `~` unarios,
  `*` y `->` unarios (un puntero inteligente; `p->m` es `(p.operator->())->m`,
  otra vez mientras el resultado sea un objeto con `operator->`), `&&` y `||`
  (se evalúan ambos lados, el izquierdo primero, sin cortocircuito, como en C++)
  y `,`; las cadenas al estilo de flujos (`out << a << b`, de izquierda a derecha)
  funcionan. El `&` unario no se puede sobrecargar (un error lo dice).

- **Operadores de conversión** (`operator int() const`, `operator bool()`,
  `operator Vec2 *()`), dentro o fuera de la clase, también heredados: se
  llaman dondequiera que el objeto se use como un valor de ese tipo — un
  inicializador, una asignación, un `return`, una condición (`if (handle)`,
  `!handle`, `&&`), una conversión explícita (*cast*), un argumento (también al
  elegir entre sobrecargas), aritmética y comparación, un índice. Un
  `operator int()` solo también sirve para un destino `float` o `bool`; con
  varios candidatos y ninguno exacto, informa de una ambigüedad.

- **`override` y `final`** en funciones miembro, y `final` en una clase, se
  comprueban como lo hace C++ (un `override` que no sobrescribe nada,
  sobrescribir una función `final` y derivar de una clase `final` son errores);
  en cualquier otro lugar siguen siendo nombres normales (`int final;`).
  `explicit` se acepta.

- **Sobrecarga** de funciones y métodos, resuelta por número y tipo de
  argumentos; informa de una ambigüedad en lugar de adivinar.

- Objetos **por valor**: una estructura o clase de más de una palabra puede
  pasarse y devolverse por valor; v32c++ la reescribe en los punteros ocultos
  que necesita el C de Vircon32 (`docs/VIRCON32_QUIRKS.es.md` n.º 11).

- **Referencias** — parámetros, valores de retorno, variables locales,
  miembros de datos (`int &r;`, enlazada en la lista de inicialización del
  constructor), `const T &` enlazada a temporales y referencias a punteros
  (`void reset(Node*& p)`, se baja a `Node**`; `Node*& r = p;`, y una función
  puede devolver una).

- `const` (variables, punteros a const, `T * const`, funciones miembro
  `const`) — se acepta y se emite, pero no se aplica.

### El resto del lenguaje

- Espacios de nombres (anidados, con sus objetos globales construidos y destruidos como los del ámbito de archivo, llamadas cualificadas, nombres de C con
  espacio de nombres para las funciones y variables: `v32::draw(int,int,int)` se convierte
  en `v32__draw__int_int_int`, `a::x` en `a__x`; las definiciones fuera de la clase pueden escribirse
  cualificadas, `int a::f(E e) {...}`, `void a::C::m() {...}`, `a::C::C(int x) : v(x) {}`, `a::C::~C() {}`, y significan
  lo que dentro del espacio de nombres: argumentos por defecto de la declaración, sus nombres visibles sin cualificar) y `using`: `using namespace v32;` en el ámbito de
  archivo o en un bloque, `using v32::Keyboard;` y `using Points = int;`. Las
  funciones encontradas mediante una directiva se sobrecargan junto con las que
  están en el ámbito, como en C++.

- Variables locales `auto` y `for` basado en rango (sobre arreglos,
  `std::array`, `std::vector` y cualquier clase con `begin()`/`end()`).

- **`std::string`** (`#include <string>`), y **`std::array<T, N>`** y
  **`std::vector<T>`** (`#include <array>`, `<vector>`) — no son plantillas,
  sino formas fijas que el transpilador expande para cada tipo de elemento.
  Ver [`docs/STRING.es.md`](docs/STRING.es.md) y
  [`docs/GENERICS.es.md`](docs/GENERICS.es.md).

- Todo el lenguaje de sentencias y expresiones de C: `switch` con caída real
  (*fall-through*), `do`/`while`, `goto`, el operador ternario y el operador
  coma (ambos reescritos para el C de Vircon32, que no tiene ninguno), los
  operadores a nivel de bits con la precedencia de C, `sizeof`, conversiones al
  estilo de C y de C++ (`dynamic_cast` con una advertencia: no hay RTTI),
  `enum` (también con ámbito: `enum class Color : int { Red }`, usado como `Color::Red`), `union`, `typedef`, punteros a función en la sintaxis de declaración
  estándar **o** la de Vircon32 (la salida es siempre la que necesita el
  destino; también inicializados en el ámbito de archivo o de un espacio de
  nombres, solos o en arreglos, con un nombre sobrecargado elegido por el tipo
  del puntero), arreglos multidimensionales con tamaños dados por expresiones
  constantes, inicializadores con llaves, literales hexadecimales, octales y
  binarios con sufijos, `nullptr`, concatenación de cadenas adyacentes,
  declaradores múltiples (`int a, *b, c[4];`, y objetos:
  `Point a(1, 2), b(3, 4);`).

- **Funciones variádicas**: `...` con `va_list`, `va_start`, `va_arg` y
  `va_end` de `<cstdarg>`, en funciones libres, espacios de nombres y métodos,
  como en C (ver [`docs/C_INPUT.es.md`](docs/C_INPUT.es.md)). Cada argumento
  extra ocupa una palabra: un `int`, `char`, `bool`, `enum`, puntero o `float`
  — un objeto es un error (pasa un puntero, o el `c_str()` de una cadena). Una
  sobrecarga con `...` queda en último lugar, como en C++.

- Variables locales `static` (movidas al ámbito de archivo con nombres únicos),
  `static` a nivel de archivo, `extern`, `volatile`, `inline`, `register` (se
  aceptan; el C de Vircon32 no tiene ninguno de ellos). `unsigned`, `signed`,
  `short` y `long` son el único tipo `int` de 32 bits (`unsigned` con una
  advertencia); `double` y `long double` son `float`, el único tipo de coma
  flotante de Vircon32. Los campos de bits se aceptan como palabras completas
  con una advertencia, o se rechazan con `--reject-bit-fields`.

- **Ensamblador en línea** con la forma `asm { "..." }` de Vircon32, además del
  `asm("...")` básico de GCC reemitido en esa forma — ver
  [`docs/INLINE_ASSEMBLY_SUPPORT.es.md`](docs/INLINE_ASSEMBLY_SUPPORT.es.md).

- **`native Name;`** declara un tipo definido por una cabecera de C de paso
  directo (`date_info`, `game_signature`) para poder usarlo mediante punteros —
  ver [`docs/NATIVE_PASSTHROUGH.es.md`](docs/NATIVE_PASSTHROUGH.es.md). Los
  nombres de estructuras y de `typedef` de las cabeceras del SDK que v32c++
  puede leer se declaran `native` automáticamente.
  Una estructura de C simple en una cabecera así (enteros, flotantes,
  booleanos, punteros, arreglos de longitud literal: el `malloc_block` del
  SDK) se lee, no solo se nombra, de modo que `b->size`, `b->next`,
  `sizeof(malloc_block)` y los locales por valor funcionan con ella. Una
  estructura que v32c++ no puede seguir sigue siendo opaca.

### Un preprocesador del lado de C++

Antes de analizar, v32c++ hace lo que haría un preprocesador de C++:

- Los `#include` de archivos `.hpp`/`.cpp` se insertan, de forma recursiva, con
  `#pragma once`. La forma con comillas busca junto al archivo que incluye,
  luego en cada directorio `-I`, y después en el directorio actual; la forma
  con ángulos solo en los directorios `-I`. Ambas recurren después a
  `$V32CXX_INCLUDE` y a las cabeceras instaladas en
  `/usr/local/Vircon32/v32tools/include/v32c++` (el valor por defecto,
  definido en [`inc/config.h`](inc/config.h)). Los proyectos de varios
  archivos funcionan de la manera habitual, y los errores indican el archivo en
  que se producen.
- Un `#include` dentro de un cuerpo `{ }` (una función, un bloque `asm { }`)
  se expande justo donde está, para un archivo de cualquier extensión, de
  modo que las tablas generadas (líneas `"integer 1, 2, 3"` para un bloque
  `asm`) o series de sentencias pueden vivir en archivos propios. Una
  cabecera del SDK o un archivo no encontrado ahí sigue pasando tal cual,
  movido al principio de la salida, y v32c++ lo avisa con una advertencia.
- `#define`/`#undef` (de tipo objeto y de tipo función, `#`, `##`,
  `__VA_ARGS__`), `-D`/`-U`, los predefinidos `__V32CXX__`, `__FILE__`,
  `__LINE__`; `#if`/`#ifdef`/`#elif`/... con `defined()`; `#error`,
  `#warning`.
- Los `#include` de `.h` pasan al C generado, **y además** se leen cuando
  v32c++ puede encontrarlos (`$V32CXX_SDK_INCLUDE`, la carpeta `include/` junto
  al `compile` de Vircon32 que esté en tu `PATH`, y después
  `/usr/local/Vircon32/DevTools/include`), de modo que macros del SDK como
  `screen_width` o `color_red` funcionan en tamaños de arreglos y en `#if`, y
  quedan tipadas para la resolución de sobrecargas. `-v` lista las carpetas
  consultadas; `V32CXX_SDK_INCLUDE=` (definida pero vacía) desactiva la búsqueda, como si el SDK no estuviera instalado. Se sigue un `compile` que sea un enlace simbólico. Cuando un `#include` nombra una cabecera del SDK (`misc.h`, `video.h`, ...) que no se encuentra en absoluto, v32c++ ahora avisa, pues un tipo que define (`malloc_block *b;`) se leería si no como una multiplicación.
- Los `#define` pasan al C generado, y las constantes con nombre conservan allí
  sus nombres; las macros que el preprocesador propio de Vircon32 no admite se
  expanden en su lugar. Los números de línea en los diagnósticos y en los mapas
  de `-g` apuntan al archivo y a la línea originales.

### Entrada en C

Un archivo con extensión `.c` se transpila como C: sus propios `#include` de
`.h`/`.c` se expanden, las etiquetas de `struct` tienen su propio espacio de
nombres, los prototipos al estilo K&R que dicen menos que la definición se
unifican, las funciones variádicas funcionan, el puntero nulo es 0 y se acepta
`main(argc, argv)`. Con la pequeña biblioteca de C y curses de `libc/`, eso
basta para construir el juego de Unix Rogue a partir de sus fuentes
(`demos/c/rogue`). Ver [`docs/C_INPUT.es.md`](docs/C_INPUT.es.md).

`v32c` es el mismo programa con un segundo nombre, para C: `v32c game.c` y
`v32c++ game.c` hacen hoy exactamente lo mismo (decide la extensión del
archivo), y `make`/`cmake` construyen e instalan ambos. Los scripts de
compilación llaman al nombre con el que ejecutaste. La salida por defecto de un
archivo C sería él mismo (`game.c` → `game.c`), así que sin `-o` v32c++ escribe
`game-transpiled.c`, y un `-o` que nombre la entrada es un error.

## Cabeceras de C++ para la API de Vircon32

`v32/` contiene cabeceras de C++ en el espacio de nombres `v32::`, una por cada
cabecera del SDK — `video.hpp`, `input.hpp`, `string.hpp`, `time.hpp`,
`audio.hpp`, `math.hpp`, `misc.hpp`, `memcard.hpp` — más **`v32io.hpp`**,
**`keyboard.hpp`** y **`mouse.hpp`** (teclado y ratón, más abajo). Cada
envoltorio del SDK deja pasar su `.h` y añade solo lo que la API de C no puede
expresar bien: enumeraciones tipadas en lugar de `#define`, conjuntos de
sobrecargas (`v32::minimum`, `v32::clamp`, `v32::absolute` para `int` y
`float`), guardas de ámbito RAII para el estado «seleccionado» de la consola
(textura, gamepad, sonido, canal: `TextureScope`, `GamepadScope`,
`SoundScope`, `ChannelScope`, `FrameScope`) y pequeñas clases manejadoras
(`v32::Channel`, `v32::MemoryCard`, `v32::HeapBlock`, `v32::String`,
`v32::Stopwatch`). Todo acceso al hardware sigue pasando por la función de C
real, y los nombres de los envoltorios nunca reutilizan el nombre de una
función de C (`minimum`, no `min`), de modo que la API de C en bruto sigue
siendo invocable junto a ellos.

Úsalas con `-I` apuntando al directorio que contiene `v32/` (`v32c++
-I ruta/a/v32c++ game.cpp`, y luego `#include <v32/video.hpp>`), o instálalas
(ver [Instalación](#instalación)).

## Gestión de memoria

`new`, `new[]` y los búferes de `std::vector` usan el `malloc`/`free` del SDK
salvo que se pida otra cosa. Ese modo por defecto es el `new`/`delete` de
siempre: `delete` ejecuta el destructor y devuelve el bloque a `free`, que lo
une con los bloques libres vecinos, así que un programa no necesita código
extra para reutilizar memoria. Si `malloc` no
encuentra memoria, `new` (y un `std::vector` que hace crecer su búfer) detiene
el programa con "OUT OF MEMORY (new)" en pantalla, o un mensaje en stderr en C
estándar, en vez de devolver `NULL`; `new T[0]` sigue dando un puntero válido.
`--no-new-check` llama a `malloc` directamente, como antes de 20261213-dev. Con `--compiler=v32cc`, el `malloc`/`free`
de la biblioteca de v32cc atiende las mismas llamadas. `--alloc=arena` (desactivado por defecto; sin él
la salida no cambia) toma un bloque de `--heap-words=N` palabras (por defecto
262144) del `malloc` del SDK al comienzo de `main` -- así que un reinicio del
cartucho lo adquiere de nuevo -- y sirve de él toda asignación generada
avanzando un puntero. Nada se libera una por una: `delete` ejecuta el
destructor y conserva el espacio, y `<v32/memory.hpp>` lo devuelve de golpe:

```cpp
#include <v32/memory.hpp>
int level = v32::arena_mark();       // al empezar un nivel o un fotograma
Enemy *boss = new Enemy(3);
std::vector<int> path;               // crece dentro de la arena
v32::arena_release(level);           // se ejecuta el destructor de boss; todo vuelve
```

`arena_mark()`, `arena_release(mark)`, `arena_reset()`, `arena_used()` y
`arena_free()` (en palabras). Los objetos cuya clase tiene destructor quedan
registrados en la arena, y una liberación ejecuta los destructores de los que
siguen vivos, el más nuevo primero; un objeto que ya borraste con `delete` no
se destruye dos veces (ni un arreglo borrado con `delete[]`). Un `std::vector`
que crece asigna de nuevo y copia, y el búfer viejo vuelve solo al liberar;
`std::string` guarda sus caracteres en el objeto y no asigna nada. Quedarse sin
espacio muestra "OUT OF MEMORY (arena full)" en pantalla y se detiene. Tus
propias llamadas a `malloc` y `v32::HeapBlock` no se reencaminan, e incluir
`<v32/memory.hpp>` sin `--alloc=arena` ni `--alloc=gc` es un error de compilación.

### `--alloc=gc`: un recolector de basura

`--alloc=gc` sirve las mismas asignaciones (el mismo gancho, `__v32_alloc` /
`__v32_release`, adquirido al empezar `main`) desde un único montón de
`--heap-words=N` palabras con recolección de basura: un recolector
conservador de marcado y barrido, así que no hace falta hacer `delete` de
nada. `delete` sigue siendo válido, ejecuta el destructor y libera al
instante; un objeto *recolectado* **no** recibe destructor.

```cpp
#include <v32/memory.hpp>
Enemy *boss = new Enemy(3);          // no hace falta delete
...
v32::gc_collect();                   // una vez por fotograma, en un momento tranquilo
```

Las raíces son las variables de ámbito de archivo que pueden contener un
puntero (punteros, objetos, `std::vector`, arreglos de ellos: v32c++ emite la
tabla) y la pila de la máquina desde el puntero de pila hasta su tope, más los
registros. Toda palabra que apunte dentro de un bloque, a su inicio o a
cualquier punto interior (`&obj->member`, un puntero a la mitad de un
`new int[10]`, el búfer de un vector), mantiene vivo el bloque y lo que este
apunta; el propio montón también se examina de forma conservadora. Una
recolección se ejecuta cuando una asignación no encuentra sitio (y entonces se
reintenta), cuando se asignaron `--gc-threshold=N` palabras desde la última
(por defecto, un cuarto del montón) y cuando llamas a `v32::gc_collect()`;
`gc_used()`, `gc_free()` (palabras) y `gc_collections()` informan del estado.
Una recolección completa es una pausa: llama a `gc_collect()` una vez por
fotograma en un momento tranquilo. Quedarse sin espacio tras una recolección
muestra "OUT OF MEMORY (gc heap full)" y se detiene. Límites: un entero que
parece una dirección del montón mantiene vivo un bloque muerto; un puntero oculto al recolector (con XOR) no mantiene nada vivo (uno más allá del final de un arreglo, `p + n` o un `end()`, sí vale: cada bloque tiene una palabra final de más y sigue dentro de su propio bloque); la memoria de `malloc`/`v32::HeapBlock` directos
no se gestiona; no hay finalizadores, y el montón se examina de forma
conservadora (los mapas de punteros precisos por clase quedan para el futuro).
Las funciones `arena_*` no existen con `--alloc=gc`, ni las `gc_*` con
`--alloc=arena`.

## Teclado y ratón: v32io

Tres cabeceras dan a los programas un **teclado** y un **ratón** reales,
divididas igual que los controladores en C de
[v32io](https://github.com/wedge1020/v32io) para Vircon32 que portan,
protocolo por protocolo:

| Cabecera | Clase | De la biblioteca de C |
| -------- | ----- | --------------------- |
| `v32/v32io.hpp` | `v32::IoDevice`: los 11 controles de un gamepad leídos como datos (el núcleo) | `v32io.h` |
| `v32/keyboard.hpp` | `v32::Keyboard`: eventos de teclas, caracteres escritos (mayúsculas y bloqueo de mayúsculas, y caracteres acentuados y de dibujo de cuadros enviados por el dispositivo), teclas mantenidas | `keyboard.h` |
| `v32/mouse.hpp` | `v32::Mouse`: un puntero acotado, movimiento, tres botones | `mouse.h` |

Un programa incluye el o los controladores que necesite; cada uno incluye el
núcleo.

Los programas en C construidos sobre la biblioteca de C de v32c++
(`libc/v32term.h`) también tienen un lector de v32kbd:
`v32term_kbd_attach(port)` indica en qué puerto de mando está el teclado,
`v32term_kbd_getc()` devuelve los caracteres tecleados (con mayúsculas, bloq
mayús y Ctrl), Enter, Retroceso, Tab, Esc y Supr, y `V32KBD_UP` y similares para
las flechas y las teclas F, y `v32term_kbd_down(code)` dice si una tecla está
pulsada. Una vez enganchado y conectado, el `v32term_getkey` por defecto toma
las teclas tecleadas y abre el teclado en pantalla solo al pulsar un botón del
mando. La demo rogue (`demos/c/rogue`) lo usa.

```cpp
#include <v32/keyboard.hpp>
#include <v32/mouse.hpp>

v32::Keyboard keyboard( v32::ThirdGamepadPort );    // "Gamepad 3"
v32::Mouse    mouse( v32::FourthGamepadPort );      // "Gamepad 4"
...
keyboard.probe();  mouse.probe();                   // una vez CADA fotograma
for( int key = keyboard.read(); key > 0; key = keyboard.read() )
    if( keyboard.glyph( key ) > 0 ) text.add( keyboard.glyph( key ) );  // é, ß, ┌ ...
if( mouse.pressed( v32::MouseLeft ) ) click( mouse.x(), mouse.y() );
```

> **⚠ Esto REQUIERE un dispositivo v32io.** La consola no tiene puerto de
> teclado ni de ratón: un dispositivo v32io es un gamepad cuyos controles
> transportan datos de teclado o de ratón, y algo externo a la consola debe
> producirlos — **o bien** el **adaptador de hardware v32io** (un teclado o
> ratón USB en la placa v32io-pico, que funciona con cualquier emulador de
> Vircon32), **o bien** un **DesktopEmulator de Vircon32 modificado** con los
> dispositivos de gamepad `v32kbd`/`v32mouse`: el fork en
> <https://github.com/wedge1020/ComputerSoftware> (**rama `v32io`**), o el
> emulador estándar con los parches del repositorio v32io aplicados. El
> dispositivo *Keyboard* propio del emulador estándar **no** es un teclado
> v32io.

La documentación completa — configuración, la API, los protocolos, el port
desde la biblioteca de C, cómo escribir caracteres acentuados y de dibujo de
cuadros, y cómo probar sin un dispositivo — está en
**[`docs/V32IO.es.md`](docs/V32IO.es.md)**. En
[`demos/cxx/v32io`](demos/cxx/v32io/README.md) hay cinco ejemplos listos para
construir (una máquina de escribir, un programa de dibujo, un monitor de
puertos para comprobar una configuración, un bloc de notas que usa ambos
dispositivos, y un recorrido por todos los glifos de la fuente de la BIOS y
cómo escribirlos).

## Limitaciones conocidas

Comprobadas con el transpilador actual y el compilador real de Vircon32
(noviembre de 2026), no arrastradas de notas anteriores.

**No soportado** (un error claro, salvo indicación contraria):

- Miembros `static` de clases.

- `constexpr`, lambdas, `mutable`, clases anidadas y
  enumeraciones en el ámbito de una clase.

- Un parámetro que sea un arreglo bidimensional (`void f(int g[4][4])`).
- Plantillas, excepciones, RTTI y herencia múltiple: nunca (ver más abajo)

**Comportamiento en 20261129-dev** (detalles en CHANGES.md):

- Un objeto de clase copiado por valor (`T c = a;`, un parámetro por valor, `return local;`) llama al constructor de copia cuando la clase lo declara; el temporal lo destruye quien llama.
- `Base::method()` dentro de un miembro derivado es una llamada directa, no virtual; un ternario de dos punteros derivados asignado a un puntero base se convierte a la base común; un puntero a función elegido con `?:` funciona en una asignación, un inicializador y un miembro de struct.
- Sobrecargas: las conversiones aritméticas (`int`/`bool`/`char`/enum hacia y desde `float`) puntúan por debajo de las promociones y por encima de las conversiones de usuario; la coincidencia exacta siempre gana.
- `--compiler=v32cc` implica el ensamblador `v32as`; las rutas `#texture`/`#sound` se escriben relativas a la carpeta del archivo fuente; las cabeceras del SDK se buscan también junto a un árbol de compilación (`<exe>/../v32`).
- El `this` sin uso de un método se silencia sin opción; `--yield-func=` acepta el nombre del código fuente; ya no se emiten los ayudantes `v32_new_*`/`v32_delete*` sin uso, los prototipos C++ sin llamadas ni `misc.h` (si nada lo usa).
- `NULL` es -1 con el compilador estándar y 0 con `v32cc --target-compat=v32cxx`.
- Siguen sin soportarse, con un error más claro: los miembros `static` de clase, `std::map`/`set`/`list`/`deque`/`queue`/`stack`, una lista entre llaves como argumento (`v.push_back({1, 2, 3})`) y `#include "x.c"` desde C++.

**Soportado con salvedades:**

- **`new` de arreglos** (`new T[n]`) construye por defecto cada elemento, en
  orden; para una clase con destructor, una palabra de cabecera delante de los
  elementos guarda `n`, de modo que `delete[]` los destruye del último al
  primero y libera el bloque. `n` puede ser cero o calcularse en ejecución, y
  `delete[]` de un puntero nulo no hace nada. `delete[]` a través de un puntero a la base sobre un arreglo de derivadas es indefinido (como en C++). `delete[]` tiene que conocer la clase de los elementos para liberar un arreglo de una clase con destructor desde su cabecera: v32c++ deduce el tipo a través de typedefs, miembros, índices, aritmética de punteros, llamadas (también por puntero a función), conversiones, `auto` y `std::vector<T *>`/`std::array<T *, N>`; si aun así no puede (un `void *`) y el programa tiene una clase con destructor, es un error que pide una conversión (`delete[] (T *)p`). **`new T[n]{a, b}`** construye los primeros elementos desde la lista (`{x, y}` llama a un constructor, `T(x)` o un valor simple a uno de conversión o de copia) y construye por defecto el resto (cero para un escalar o una clase sin constructor); la lista puede ser más corta que `n` pero no más larga (en C++ lanza `std::bad_array_new_length`): con un `n` menor en ejecución, v32c++ reserva la longitud de la lista. Sirve en cualquier expresión (se baja a una secuencia con comas sobre un temporal de la función) y con la cabecera de cuenta y `--alloc=arena`/`gc`. Una clase con constructores pero sin uno por defecto exige que `n` sea una constante no mayor que la lista.
- **`goto`** fuera de un ámbito destruye los objetos de clase (y sus arreglos)
  que están vivos allí y no en la etiqueta, el último construido primero, como
  hacen `break` y `return`. Un `goto` que saltaría por encima de la declaración
  de un objeto con destructor (hacia delante en un bloque, o hacia dentro de un
  bloque) es un error, como en C++. Un `goto` a una etiqueta inexistente lo
  detecta el compilador de Vircon32, no v32c++.
- **`>>` de un valor con signo cuesta unas pocas instrucciones.** El
  desplazamiento de Vircon32 es lógico, así que v32c++ reescribe `x >> n` y
  `x >>= n` como un desplazamiento aritmético (`-8 >> 1` es `-4`, como en C).
  Una variable o miembro se escribe expandido en el lugar (unas cinco
  instrucciones en vez de una); cualquier otra cosa pasa por una pequeña
  función auxiliar. Los valores `unsigned`, las constantes y los
  desplazamientos enmascarados por una constante positiva pequeña
  (`(x >> 4) & 15`) siguen siendo una sola instrucción; `--no-signed-shift`
  desactiva la reescritura. `<`, `>`, `/` y `%` de un valor `unsigned` también se hacen
  sin signo (`--no-unsigned-ops` lo desactiva); solo la conversión a flotante por
  encima de `INT_MAX` lo sigue leyendo como negativo. Ver
  `docs/VIRCON32_QUIRKS.es.md` n.º 14.
- **`const` no se aplica** — las infracciones se dejan al compilador de C. La
  entrada en C omite `const` de la salida por completo (el compilador de
  Vircon32 lo hace cumplir donde C no).
- **Las listas entre llaves se escriben completas.** El compilador de Vircon32 escribe
  solo los valores listados, así que un local `P z{};`, `int a[4] = {0};` o `P p{1};`
  conservaría basura de la pila y un puntero omitido no sería `NULL`: v32c++ completa
  cada lista de un array o de un struct sin constructor con el cero de cada hueco, y
  `new P()`, `new P[n]{}` y `: m{}` ponen a cero lo que crean (un miembro puntero, también
  los anidados y los arreglos de ellos, vale `NULL`, que aquí es -1 y no 0). El compilador
  no admite lista entre llaves en una unión: v32c++ la declara y asigna el primer miembro
  (`U u = {1};` es `U u; u.a = 1;`, y una de ámbito de archivo al comienzo de `main`; `{}` pone a
  cero cada palabra), también dentro de structs y arreglos. La inicialización con llaves
  funciona donde funciona una llamada a constructor: `P m{1, 2};` e `int w{5};` como
  valores por defecto en la clase, `: w{5}` / `: p{}` en una lista de inicializadores,
  `new P{1, 2}`, `new Counter{3}`. `new int`, `new int(5)`, `new float{2.5f}` y `new Node*`
  reservan una palabra (también con `--alloc`) y `delete` la libera. `new T[n]()` y `new int[n]()` (`new` de arreglo con inicialización por valor) equivalen
  a `new T[n]{}`. Véase `docs/VIRCON32_QUIRKS.es.md` n.º 31-33.
- **Definiciones y escritura de los tipos.** Una definición calificada necesita una declaración en ese espacio
  de nombres (`int a::zz() {}` sin `zz` en `a`, o `int a::f(float)` cuando `a` solo tiene `f(int)`, es un error,
  como en C++). Toda escritura de un tipo de parámetro (`D` dentro del espacio o por `using`, `a::D`, un typedef)
  es un solo tipo para emparejar y para el nombre en C. Los miembros de
  tipo clase, unión o enum calificados con un espacio de nombres se ponen a cero como los demás (`new H`,
  `H h{}`, `new H[n]{}`).
- **`new` de una unión o de un enum, agregados en `new T[n]{...}`.** `new U`, `new U()`, `new U{}` (toda la unión a cero, palabra por palabra),
  `new U{5}` (el primer miembro), `new U[n]`, `new U[n]{ {1}, {2} }`, `new n::U`, `new E`, `new E(v)`, `new E[n]`, `new E[n]{a, b}`,
  `new E[n]()` (enum simple o `enum class`, en un espacio de nombres o no) y `delete` / `delete[]` pasan por el gancho de asignación. En
  `new T[n]{ T(), T(1, 2) }` / `{ {1, 2}, {} }` de una clase sin constructor, los elementos listados se construyen desde la lista (cero, punteros NULL, lo que omite).
- **Un `::` inicial** (`::x`, `::f()`, `::a::D`, `::a::f()`, `: public ::B`) alcanza el nombre del ámbito de archivo donde un espacio de nombres o un local declara
  uno propio. No se acepta: `::new`, `::delete`, `::operator` (un error lo dice), ni `a::D()` / `::a::D()` como expresión.
- **Operadores fuera de la clase de una clase de un espacio de nombres**: el primer parámetro puede ser un tipo desnudo de ese espacio (`a::C a::C::operator-(D d)`, `operator()`,
  `operator[]`, `operator==`, `operator a::D()`).
- **Un programa C no puede definir lo que definen las cabeceras del SDK.** `misc.h` (añadida por `new` y
  `--alloc`) y `video.h` (añadida por `--alloc`) tienen cuerpos de funciones: una función C del mismo nombre
  (`malloc`, `clear_screen`) es un error que nombra la cabecera; renómbrala o usa `--rename`. El runtime del
  asignador no incluye `time.h`, así que `get_cycle_counter` queda libre. Véase `docs/VIRCON32_QUIRKS.es.md` n.º 38.
- **Los códigos de control en literales de cadena se reescriben**: la cadena
  de herramientas de Vircon32 no puede ensamblar una cadena que contenga los
  códigos 14–31 de la fuente de la BIOS (`┌ ─ ┐ │ ░ ▒ ▓ █` ...) u otros
  códigos de control, `"\025"`. v32c++ traslada ese literal a un arreglo
  global oculto de `char` (`__v32_strN`); `sizeof` y el ensamblador en línea se
  dejan intactos. Ver `docs/VIRCON32_QUIRKS.es.md` n.º 28.
- **Las clases dentro de un espacio de nombres conservan su nombre de C
  simple** (`v32::String` es `String` en el C generado), de modo que un
  programa no puede tener una clase propia con el mismo nombre que una de una
  cabecera que incluya (`String`, `Channel`, `Keyboard`, `Mouse`, ...). Las
  funciones libres y las variables sí tienen su espacio de nombres: una variable
  declarada en un espacio de nombres es `a__x` en el C generado (`a::inner::x` es
  `a__inner__x`; una del ámbito de archivo conserva su nombre), así que `a::x`,
  `b::x` y una `x` de ámbito de archivo son tres variables, como en C++. Una
  declaración `extern` en un espacio de nombres nombra algo definido en otra parte
  (el SDK, un archivo C) y conserva su nombre. `extern` se lee por declaración
  (`extern int a; int b;` en una línea es una de cada, también a través de una
  macro). El C de Vircon32 no tiene `extern` ni enlazador, así que una variable
  `extern` se imprime como una declaración normal, una sola vez: es la variable
  misma si el programa no la define en ningún sitio, y desaparece en la definición
  si la hay (`namespace hw { extern int v; } int v = 3;` es una sola `v`). Una
  variable que definen las cabeceras del SDK (`malloc_first_block` en `misc.h`), vuelta
  a declarar `extern` para nombrarla, no se imprime: la definición de la cabecera es la variable. Los enumeradores de un `enum` de un
  espacio de nombres tienen su espacio de nombres igual (`a::RED` es `a__RED`;
  `a::E::RED`, `using namespace`, `using a::RED`, las etiquetas `case`, los
  tamaños de arreglo y los argumentos por defecto se resuelven; los `enum` del
  ámbito de archivo no cambian). El nombre del *tipo* del `enum` también se califica
  (`a::E` es `a__E`, también en el nombre decorado de una función que lo recibe), así que dos
  `enum` del mismo nombre en espacios de nombres distintos son dos tipos. Los enumeradores de un
  `enum` con ámbito son `Color__Red` (`ns__Color__Red`); un `Red` suelto es un error que dice qué escribir (`'Red' is a scoped enumerator: write 'Color::Red'`) salvo que el nombre
  signifique otra cosa (una variable, una función...), y la
  conversión a `int` se admite sin conversión explícita (más permisivo que C++).
- **Nombre sobrecargado como valor de un puntero a función**:
  `int (*p)(float) = over;` elige la sobrecarga con la firma del puntero; si
  ninguna, o más de una, encaja, es un error, nunca una conjetura. Las funciones
  miembro como valor de puntero no se admiten.
- **`new T*[n]`** (un arreglo de punteros) es almacenamiento simple del tamaño de
  un puntero: sin constructores, sin cabecera de cuenta; `delete[]` lo libera (los
  objetos apuntados siguen siendo del llamador); `new T*[n]{p, q}` asigna los punteros
  de la lista y deja nulos los demás.
- **Sobrecargas y valores de paso directo**: v32c++ no puede ver el tipo del
  resultado de una llamada a la API de C. Una llamada sobrecargada aún se
  resuelve cuando sus demás argumentos lo deciden (`v32::minimum(rand(), 10)`);
  cuando ninguno lo hace (`v32::absolute(rand())`) es un error — guarda antes
  el valor en una variable local tipada.
- **Los tipos `native`** pueden apuntarse pero no crearse; el almacenamiento
  debe venir del lado de C.
- Las **uniones** de más de una palabra no pueden pasarse ni devolverse por
  valor (v32c++ no avisa; lo informa el compilador de Vircon32). Los structs, clases y
  uniones se escriben en orden de dependencia (un tipo después de los que contiene por valor, así que
  `union V { int a; B b; };` vale donde se haya declarado `B`); dos que se contienen
  mutuamente por valor son un error, y toda unión se declara por adelantado para los punteros.
- Los **objetos del ámbito de archivo** (y sus arreglos) se construyen al
  comienzo de `main` y se destruyen cuando termina (después de sus locales, en
  orden inverso), también desde `exit()`/`abort()` de v32libc, cuyo `v32_exit`
  los ejecuta primero (una sola vez). Los objetos declarados dentro de un espacio de nombres (anidados o reabiertos también) se construyen y destruyen con ellos, en orden de código fuente; un programa que no define `main` no construye ninguno. Los miembros de datos `static` de una clase no están soportados (es un error).
- Un `#include` de `.h` que no se encuentra en ningún sitio se pasa tal cual
  cada vez que aparece (el compilador de C informa entonces de que falta).
  `docs/DESIGN_NOTES.md` (solo en inglés) contiene la historia de desarrollo
  más detallada, incluidas las carencias que se han cerrado y cómo.
- **`NULL` en el SDK es `-1`.** v32c++ escribe un `0` usado como puntero nulo
  como `NULL`, lo cual es correcto para todo puntero, también los del SDK
  (`malloc_first_block` es `NULL` antes del primer `malloc`). Solo un entero
  que compares tú mismo (`(int)p == 0`) nota la diferencia.
- **El compilador de Vircon32 descarta las funciones a las que nada llama.**
  Los datos de un bloque `asm { }` de una función que nunca se llama
  desaparecen con ella; llama a la función (o toma su dirección) desde algún
  sitio que permanezca.

- **Entrada en C, enlazar varios archivos** (`docs/C_INPUT.es.md`): los archivos
  se unen en un solo programa, así que una biblioteca es código fuente que se
  vuelve a leer en cada enlace. Los archivos C++ también se enlazan, con solo
  una prueba ligera por ahora; la comprobación de referencias sin definir es
  para C. El paso de las bibliotecas arranca una segunda copia del programa con
  `popen` (`_popen` en Windows, aún sin probar allí).
- **El código para otra CPU no se traduce.** El `asm` escrito para RISC-V (el
  `wfi` de xv6, los accesos a CSR) pasa tal cual; esa función hay que escribirla
  de nuevo para Vircon32.

## Deliberadamente fuera del alcance

Para que el proyecto sea terminable, estos son límites de diseño permanentes,
no «todavía no»:

- Plantillas (los contenedores de arriba son un sustituto a nivel del
  transpilador)
- Excepciones y RTTI
- Herencia múltiple
- La STL completa

## Requisitos

Como mínimo:

- Un compilador de C (gcc o clang) y `make`.

Opcionalmente:

- **flex**
- **bison**, versión 3.x. (En macOS el `/usr/bin/bison` del sistema es GNU
  bison 2.3, congelado por razones de licencia: `brew install bison` y ponlo
  primero en tu `PATH`.)

Construido y probado en Linux y macOS; el flujo de trabajo de lanzamientos (véase
[Lanzamientos y compilaciones automáticas](#lanzamientos-y-compilaciones-automáticas))
también lo construye y le pasa una prueba de humo en Windows (x86_64 y arm64) y
Raspberry Pi y, como extras opcionales, en OpenBSD y Haiku. Para Windows (MinGW / MSYS2), las pocas
llamadas POSIX que necesita el código fuente (`realpath`, `getline`,
`strndup`, `tmpfile`, el separador de `PATH`) pasan por `src/compat.c`, que
tiene una rama para Windows para cada una.

Para construir cartuchos también necesitas las DevTools de Vircon32
(`compile`, `assemble`, `packrom`, además de `png2vircon`/`wav2vircon` para los
recursos) en tu `PATH`.

## Compilación

```sh
git clone https://github.com/wedge1020/v32cxx v32c++
cd v32c++
make            # builds bin/v32c++
make test       # transpiles every sample in tests/ into out/
```

`make test` muestra que cada transpilación tuvo éxito (o, en el caso de las
muestras deliberadamente inválidas, que falló limpiamente).

### Con CMake

Para quienes lo prefieran, `CMakeLists.txt` construye el mismo transpilador a
partir de las mismas fuentes (el Makefile sigue siendo la compilación
principal, y `make realcheck` sigue siendo la comprobación con la cadena de
herramientas real):

```sh
cmake -S . -B build              # Release by default
cmake --build build              # build/v32c++
ctest --test-dir build           # transpile every sample (read from the Makefile's test list)
sudo cmake --install build       # see "Installing"
```

flex y bison se usan cuando se encuentran (`-DV32CXX_REGENERATE_PARSER=OFF` los
omite); en caso contrario, los ya generados `src/parser.c`, `inc/parser.h` y
`src/lexer.c` se compilan tal cual, de modo que una compilación sencilla solo
necesita un compilador de C y CMake 3.10+. En **Windows**, construye con
MinGW-w64 (por ejemplo desde una consola MSYS2 UCRT64,
`cmake -S . -B build -G "MinGW Makefiles"`); MSVC no está soportado (el código
usa `getopt_long` y `<unistd.h>`). `cpack --config build/CPackConfig.cmake`
genera un `.tar.gz` (además de `.deb` / `.rpm` donde estén disponibles
`dpkg-deb` / `rpmbuild`), o un `.zip` en Windows.

## Verificación con la cadena de herramientas real

`make realcheck` va más allá: compila, ensambla y empaqueta cada programa
generado con las herramientas **oficiales** de Vircon32, y luego arranca cada
muestra con autocomprobación en una consola sin pantalla con la BIOS estándar y
una tarjeta de memoria nueva. Construye esas herramientas una vez (aproximadamente
un minuto; necesita `git` y un `g++` con C++17, sin SDL):

```sh
tools/vircon32/build-tools.sh
make realcheck
```

Una muestra con autocomprobación declara `int test_errors = -1;` y guarda allí
su recuento de errores antes de detenerse; la comprobación exige 0 (ver
`tests/94sample.cpp`). Una muestra con un `tests/NNsample.input` a su lado se
reproduce con esa entrada de gamepad guionizada (`tests/119sample.cpp`, la
prueba de v32io, la usa para el tráfico de teclado y ratón).

`tools/vircon32/build-tools.sh [COMPUTERSOFTWARE]` construye los `compile`,
`assemble` y `packrom` oficiales en `tools/vircon32/bin/` (con el
`tools/oracle/build.sh` de v32sim) y escribe `bin/BUILD-INFO`: la ruta de
ComputerSoftware usada, el `HEAD` de git de esa copia, la ruta de v32sim y la
versión del compilador. Antes prueba el compilador nuevo desde un directorio
temporal y se detiene con su mensaje si no encuentra las cabeceras del SDK (en
macOS toda la comprobación necesita un v32sim con las correcciones de macOS:
`SDL_GetBasePath` en el shim del oráculo, sin `sed -i`). `make realcheck`
ejecuta antes `build-tools.sh` si falta `tools/vircon32/bin/BUILD-INFO`, y
`make clean` borra `tools/vircon32/bin`. `make realcheck-v32cc` hace la misma
comprobación a través de v32cc: `make test` con `--target=v32cc` y luego
`V32_CHECK_COMPILER=v32cc tools/vircon32/check.sh`, que compila cada programa
con `v32cc -S` y lo ensambla con `v32as` (ambos del `PATH`, o `V32CC`/`V32AS`;
el `assemble` oficial con `--standard` si falta `v32as`) antes de empaquetarlo y
arrancarlo igual. `137program` (una prueba de una peculiaridad del compilador
oficial) se omite ahí. `tools/vircon32/check.sh` (lo que ejecuta
`make realcheck` tras `make test`) muestra el compilador que usa, **rechaza un
`bin/` sin `BUILD-INFO`** (construido por un `build-tools.sh` antiguo) y pide
reconstruirlo, y avisa si la copia de ComputerSoftware ha avanzado desde la
construcción. Hoy compila y ensambla 249 programas (4 no se empaquetan: sus
recursos `#texture`/`#sound` no están en `tests/`) y ejecuta 180 cartuchos con
autocomprobación, entre ellos las construcciones `--alloc=arena` y `--alloc=gc`
de `tests/real_variants.txt` (`name source flags`, es decir, nombre, fuente y
opciones: añade allí las variantes de una muestra que reserve memoria).
`tools/prune-release.sh [--apply]` es el limpiador de versiones: por omisión
solo simula; lista (y con `--apply` elimina, con `git rm` para lo versionado)
clones antiguos, copias privadas de las herramientas de v32sim, scripts de
construcción, informes de bison y restos de editor.

Ejecutar, perfilar y capturar pantallas de cartuchos es cosa de **v32sim**, el lugar único para ello: `build-tools.sh` y `check.sh` solo llaman a su `tools/oracle/build.sh` (los `compile`, `assemble` y `packrom` oficiales) y a su `tools/v32sim-selfcheck.sh`. Haz que `V32SIM_HOME` apunte a una copia de v32sim (por omisión `../v32sim` junto a este proyecto, y si no `../v32sim.git`). Las fuentes de ComputerSoftware se buscan igual (`../ComputerSoftware`, y si no `../ComputerSoftware.git`, o la ruta dada a `build-tools.sh`); sin ninguna, se clona una en `../ComputerSoftware` en el commit verificado, nunca dentro de este proyecto. `V32_ORACLE=1 make realcheck` ejecuta en cambio las muestras con autocomprobación en la lógica de consola oficial, como segunda opinión.
La carga por fotograma, los ciclos por función, las capturas de pantalla y las
lecturas de RAM que daban `v32prof`, `v32shot` y `v32peek` son ahora
`--frame-stats`, `--profile-*`, `--dump` y los comandos por lotes de v32sim
(`docs/V32IO.es.md` tiene un ejemplo).

El `string.h` de la cadena de herramientas es el `c_api/string.h` del propio
proyecto: `build-tools.sh` lo instala sobre el de las DevTools fijadas, que es
anterior a la corrección del acarreo de redondeo de `ftoa()` que comprueba
`tests/130sample.cpp`.

`tools/v32io-script.py` de v32sim escribe tales guiones a partir de acciones de
teclado y ratón (`docs/V32IO.es.md`). `wav2vircon` también se construye cuando
hay un SDL2 real instalado (`sdl2-config`), para perfilar demos que empaquetan
sonidos.

## Uso

```sh
v32c++ game.cpp                       # writes game.c and game.xml, silently
v32c++ -I path/to/v32c++ -o obj/game.c game.cpp
```

| Opción | Significado |
| ------ | ----------- |
| `-o file.c` | ruta de salida (por defecto: el nombre de la entrada con `.c`; `nombre-transpiled.c` si eso sobrescribiría la entrada, como con un archivo `.c`; una carpeta de salida que no existe se crea) |
| `-c` | no exige un `main` (un fragmento de biblioteca/módulo); con `--target=v32cc` o `standard`, un archivo de un programa transpilado por sí solo y enlazado como objeto (ver `docs/C_INPUT.es.md`, *Transpilar los archivos uno a uno*) |
| `-I dir`, `--include=dir` | añade un directorio a la ruta de búsqueda de `.hpp`/`.cpp` (repetible) |
| `-D name[=value]`, `-U name` | define / elimina la definición de una macro |
| `-v`, `-vv`, `-vvv` | progreso; más comentarios explicativos en el C generado; más volcados del AST, semánticos y de bajada y el registro de notas de bajada |
| `-x`, `--no-xml` | no escribe el XML del cartucho |
| `--xml-preserve-paths` | conserva en el XML las rutas de `#texture`/`#sound` tal como se escribieron, y escribe el XML junto al fuente |
| `--no-build-scripts` | no escribe scripts de compilación (véase más abajo) |
| `--build-scripts[=sh,bat,make]` | cuáles escribir: `Make.sh`, `Make.bat`, un `Makefile` de GNU (por defecto `sh,bat`) |
| `--build-script-dir=DIR` | escribe los scripts en DIR |
| `-MD`, `-MF FICHERO` | escribe un fichero de dependencias para make (por defecto: la salida con `.d`) |
| `--title-opt=TEXTO` | título del cartucho optimizado, como una directiva `#titleopt` (y la anula) |
| `--no-diff-opt-title` | da al cartucho optimizado el mismo título que al normal, sin ` [optimized]` |
| `-b` | transpila una BIOS en lugar de un cartucho |
| `-g` | escribe un mapa de depuración línea de C / línea de C++, `<salida>.c.debug` |
| `--compiler=CMD` | el compilador de C que llaman los scripts de compilación (por defecto `compile`, o `$V32CXX_COMPILER`); `v32cc` recibe `-S --target-compat=v32cxx` y, con `-g`, `-g` |
| `--compiler-style=stock\|v32cc` | fuerza cómo se invoca `--compiler` cuando su nombre no lo dice |
| `--compiler-opt=OPC`, `--assembler-opt=OPC` | una opción más para el compilador de C / el ensamblador en Make.sh y Make.bat, tras las propias de v32c++ (repetible, un argumento cada una); `--compiler=v32cc --compiler-opt=-O1` hace que v32cc escriba las pistas que lee v32opt |
| `--line-markers` | escribe `#line N "file.cpp"` antes de cada función y sentencia del C, para v32cc (ver [Depuración con v32sim](#depuración-con-v32sim)) |
| `--target=vircon32`/`v32` | C de Vircon32 (el valor por defecto) |
| `--target=standard`/`std` | C estándar portable en su lugar |
| `--target=v32cc` | C de Vircon32 para v32cc: `>>` con signo y las comparaciones con signo quedan nativos, y las operaciones sin signo llevan conversiones `(unsigned)` en vez de llamadas auxiliares (lo implica `--compiler=v32cc`) |
| `--reject-bit-fields` | convierte un campo de bits en un error en lugar de una advertencia |
| `--no-signed-shift` | imprime `>>` / `>>=` tal como están escritos (el desplazamiento de Vircon32 es lógico; por defecto un desplazamiento con signo se reescribe para que sea aritmético) |
| `--no-unsigned-ops` | imprime `<`, `>`, `/`, `%` de `unsigned` tal cual (con signo en Vircon32) |
| `--warn-error[=tipo,...]` | convierte las advertencias de v32c++ en errores (sin archivo de salida, estado 1); `--list-warnings` lista los tipos |
| `--yield-points[=N]` | inserta `if (get_cycle_counter() > N) yield();` en funciones, bucles y etiquetas (`--yield-func=`, `--yield-counter=`; `__attribute__((no_yield))` lo evita) |
| `--alloc=malloc\|arena\|gc`, `--no-new-check`, `--heap-words=N`, `--gc-threshold=N` | de dónde sale la memoria de `new`/`new[]`/`std::vector`: el malloc del SDK (por defecto; un `new` sin memoria se detiene con un mensaje, `--no-new-check` lo desactiva), una arena que se libera de golpe o un recolector de basura conservador de marcado y barrido (`<v32/memory.hpp>`); el tamaño del montón en palabras y las palabras asignadas entre recolecciones |
| `--rename viejo=nuevo` | renombra una función/variable en todo el programa (choques con el SDK) |
| `--assembler=CMD`, `--assembler-style=stock\|v32as` | ensamblador que nombran Make.sh / Make.bat (por defecto `$V32CXX_ASSEMBLER`, luego `V32CXX_ASSEMBLER` de config.h, luego `assemble`, o `v32as` si `--compiler` es `v32cc`); un nombre que empiece por `v32as` se invoca con `-B -c` / `-B -b` |
| `--mklib lib.v32a` | escribe un índice de biblioteca sobre los archivos fuente dados (ver `docs/C_INPUT.es.md`, *Bibliotecas*) |
| `-L dir`, `-lname`, `lib.v32a` | enlaza con una biblioteca: solo entran los miembros que el programa necesita |
| `--allow-undefined` | con varios archivos de entrada, convierte en advertencia, y no en error de enlace, una función o variable `extern` que se usa y nunca se define |
| `--silence-unused-args` | empieza toda función que ignora un parámetro (el `this` de un método que no toca ningún miembro, el argumento de un callback) con un `nombre;` suelto, que el compilador de Vircon32 cuenta como uso: sin la advertencia `argument "x" is not used` (se detiene tras 10). Un poco de código por parámetro |
| `--no-inline-containers` | mantiene los accesores de `std::array`/`std::vector` como llamadas |
| `--version` | imprime la versión y termina |

Es silencioso cuando todo va bien, como el compilador de Vircon32 y v32lua; los
errores y advertencias van a la salida de error estándar con el archivo y la
línea, y el estado de salida es distinto de cero ante cualquier error. La
página de manual (`man ./man/es/man1/v32c++.1`) describe cada opción con todo
detalle.

**`-vv`** esparce comentarios en el `.c` generado allí donde la traducción de
C++ a C es menos obvia — vtables, el `this` explícito, en qué se convierten
`new`/`delete`, los destructores llamados al salir del ámbito, las llamadas
virtuales — para que la salida pueda leerse por sí sola (prueba
`tests/32sample.cpp`). Nunca cambia el código en sí. **`-vvv`** añade los
volcados internos y un **registro de notas de bajada**: una línea por cada
lugar donde v32c++ reescribió código para sortear una peculiaridad de Vircon32
(un ternario elevado a `if`/`else`, un `&function` implícito, una conversión
del receptor que descarta `const`) — prueba `tests/71sample.cpp`.

**`-g`** escribe `<salida>.c.debug`, una tabla dispersa
(`c_path,c_line,cpp_path,cpp_line[,function_name]`) que relaciona las líneas
del C generado con el código fuente, según el modelo de los propios mapas de
depuración de Vircon32.

**`-b`** transpila una BIOS: el `<rom>` del XML recibe `type="bios"`, y v32c++
comprueba que haya exactamente un `#texture`, como máximo un `#sound` y una
`void error_handler()`, informando de todas las infracciones a la vez.

## Depuración con v32sim

El compilador oficial de Vircon32 rechaza `#line`, así que con él `-g` solo da el mapa línea de C/línea de C++ de arriba (y su
`<salida>.c.debug` se une al mapa asm/C del propio compilador). `v32cc` respeta `#line`, de modo que con
`--line-markers` (implícito en `-g --compiler=v32cc`) el archivo y la línea de C++ llegan hasta el ensamblador (`;@src game.cpp:42`), hasta
`v32as -g` y hasta **v32sim**, que entonces avanza paso a paso, pone puntos de ruptura (`break game.cpp:42`), lista el código fuente y muestra
trazas por las líneas de C++, y muestra los locales, ya que `v32cc -g` escribe `;@var` por cada local de C que ve:

Un solo comando lo hace todo: `v32c++ -g --compiler=v32cc --assembler=v32as game.cpp` escribe un Make.sh que construye con
archivos de depuración. A mano:

```sh
v32c++ --line-markers game.cpp -o game.c
v32cc -g --target-compat=v32cxx -S game.c -o game.asm      # ;@src game.cpp:N, ;@var, ;@scope
v32as -g game.asm                                           # luego ensambla/empaqueta como siempre
v32sim --source -L src game.v32
```

Un `#line` se escribe solo donde el recuento de líneas del propio compilador de C sería distinto, así que la mayoría de las sentencias
no necesitan ninguno; el código generado no cambia (sin la opción, la salida es idéntica byte a byte a la de antes).
El código que escribe el transpilador sin equivalente en C++ (los reservadores `v32_new_*`, una llamada a destructor al salir de un
ámbito, el epílogo de una función) toma la línea de la sentencia más cercana; la `}` final de una función muestra
la línea siguiente a su última sentencia.

**Nombres que muestra un depurador.** Los locales y parámetros conservan sus nombres de C++. El transpilador escribe además:

| Nombre | Qué es |
| ------ | ------ |
| `this` | el primer parámetro explícito de todo método |
| `Class__method__sig`, `Class__Class__void`, `Class__dtor__void` | un método, constructor (`sig` son los tipos de los parámetros, `void` si no hay) y destructor, como funciones de C |
| `__v32_ret_tmpN`, `__v32_tern_tmpN`, `__v32_ref_tmpN`, `__v32_sret_tmpN` | temporales para un valor de retorno (vivo a través de los destructores), un `?:` extraído, un argumento por referencia |
| `__v32_ctor_arr_iN`, `__v32_mctor_iN` | contadores de bucle que construyen elementos de arreglo / miembros arreglo |
| `__v32_destroy_globals`, `__v32_globals_live`, `__v32_gret_tmp` | la función que destruye los objetos del ámbito de archivo (se llama al terminar `main` y desde `v32_exit`), su indicador de una sola vez y un valor de `return` retenido mientras se ejecuta |
| `__v32_byval_x` | un parámetro de tipo clase pasado por puntero: la función lo copia a un local `x` al entrar |
| `v32_new_Class`, `v32_delete_Class`, `v32_new_arr_T` | ayudantes de `new`, `delete` y `new[]` |

Los nombres que empiezan por `__v32_` son del transpilador, no del programa. v32sim y v32as se saltan los nombres `__` en
`locals`.

## Empaquetado del cartucho

Se escribe un XML de empaquetado del cartucho junto al C generado (`game.xml`),
de modo que `packrom` no necesita un archivo escrito a mano. Cinco
indicaciones en el código fuente lo rellenan, según el modelo de las de v32lua:

```cpp
#title   "My Game"
#titleopt "My Game (fast)"
#version 1.0
#texture Background "background.png"
#sound   jump_sfx   "jump.wav"
```

Un nombre solo puede usarse una vez: dos indicaciones con el mismo nombre (dos
texturas, dos sonidos, o una textura y un sonido) son un error que nombra
ambas líneas. Cada nombre de `#texture`/`#sound` se convierte en un `#define` de su
identificador (0, 1, 2… en orden, contando por separado texturas y sonidos),
utilizable en cualquier lugar donde se admita un entero
(`select_texture( Background )`), y rellena `<textures>`/`<sounds>` del XML en
ese orden con la extensión cambiada a `.vtex`/`.vsnd`. `#title`/`#version`
establecen los atributos de `<rom>` (en caso contrario «Vircon32 Program» /
«1.0»). `#titleopt` (opcional) fija el título en el XML de la versión
optimizada, `gameOpt.xml`; sin él, ese título es el del cartucho con
` [optimized]` añadido (`--no-diff-opt-title` los mantiene iguales). El `<binary path>` del XML es la ruta de `-o` con `.vbin`.

`packrom` lee todas las rutas del XML relativas al propio XML, así que por
defecto el XML contiene solo nombres de archivo: con `-o obj/game.c` y
`#texture Ship "textures/ship.png"` se obtiene `obj/game.xml` con
`<binary path="game.vbin" />` y `<texture path="ship.vtex" />`; es decir,
se espera que los `.vbin`/`.vtex`/`.vsnd` estén junto al XML. Si dos
recursos acaban con el mismo nombre, el primero lo conserva y el segundo
mantiene los directorios justos para distinguirse: `textures/ship.png`
seguido de `textures/extra/ship.png` da `ship.vtex` y `extra/ship.vtex` (el
segundo `.vtex` se espera en `obj/extra/`). Junto al XML se escribe un gemelo
para la compilación optimizada (`obj/gameOpt.xml`, cuyo `<binary>` es
`gameOpt.vbin`). `--xml-preserve-paths` conserva en cambio la ruta de cada directiva tal
como se escribió (`textures/ship.vtex`), escribe el XML en el directorio
del *archivo fuente* —o en su padre, cuando el fuente está en un directorio
`src/` cuyo padre tiene (o, mediante `-o`, recibe) un `obj/`, el mismo lugar
al que van los scripts de compilación— y hace que `<binary>` sea la ruta del
`.vbin` relativa a él.

### Música y efectos de sonido: `#tone` (V32SYNTH)

`#tone tunes "music/chiptune.tone"` lee un archivo de V32SYNTH (instrumentos, canciones y efectos de sonido escritos en
MML, el formato que comparten v32lua, v32cc, V32BASIC y v32as), añade un `#sound` por cada forma de onda que usa (el WAV
se escribe junto al `.tone`), coloca las notas en una tabla en ROM y define `tunes_theme`, `tunes_lead`, ... para el
reproductor de `v32/synth.hpp`: `synth_play(tunes_theme)`, `synth_sfx(tunes_coin)`, `synth_note(...)` y
`synth_update()` una vez por fotograma. Una canción ocupa 2 palabras por nota en lugar de un largo VSND. Ver
[`docs/SYNTH.es.md`](docs/SYNTH.es.md).

### Mapas de tiles: `#tilemap`

`#tilemap NOMBRE "nivel.tmx" ["Capa"]` lee una capa de tiles de un mapa de [Tiled](https://www.mapeditor.org) (la primera,
salvo que se nombre una) y define `NOMBRE[y][x]`, una tabla en ROM con la fila 0 arriba, y las constantes `NOMBRE_WIDTH`,
`NOMBRE_HEIGHT`, `NOMBRE_TILE_WIDTH` y `NOMBRE_TILE_HEIGHT`. Es la misma línea que admite v32cc.

```cpp
#tilemap Level "maps/level.tmx"
#tilemap Walls "maps/level.tmx" "walls"

int sum = 0;
for( int y = 0; y < Level_HEIGHT; y++ )
    for( int x = 0; x < Level_WIDTH; x++ )
        sum += Level[y][x];
```

Cada celda es el número del tile dentro de su tileset (`gid - firstgid`); una celda vacía vale 0, como el tile 0. Las
marcas de volteo y giro se descartan, con un aviso (`--warn-error=tilemap`). El mapa es de solo lectura y, como en
cualquier array aquí, los índices no se comprueban. El archivo se busca como el de `#tone` (junto al fuente y luego en las
rutas `-I`) y aparece en la salida de `-MD`. No se leen mapas infinitos.

Para v32cc la línea se le pasa tal cual, con la ruta reescrita (v32cc 20261224-dev o posterior); para el compilador
oficial los números se escriben en el C generado como una tabla en ROM. En un programa de varios archivos, escribe la línea
en cada `.cpp` que use el mapa, o en un `.hpp` que incluyan (en un `.h`, que pasa sin tocar, no se leen las indicaciones).
Dos líneas `#tilemap` con el mismo nombre deben nombrar el mismo archivo y la misma capa.

Un mapa ya convertido a `.vmap` (`tiled2vircon`, o `MEDIAtoVIRCON map.tmx`) se nombra igual, seguido de su tamaño en
tiles, porque el archivo solo tiene los números de tile:

```cpp
#tilemap Ground "ground.vmap" 40 30     // 40 x 30 tiles
#tilemap Sky "sky.vmap" 40              // 40 de ancho; el alto se calcula
```

El ancho hace falta; el alto, si se da, se comprueba. Los dos son números enteros escritos tal cual, no macros. Escribe los
dos: un ancho equivocado que divida el número de tiles da un mapa torcido sin que se note. No hay `NOMBRE_TILE_WIDTH` ni
`NOMBRE_TILE_HEIGHT`. Un número menor que 0 se queda como está. Falta de ancho, un tamaño que los tiles no llenan y un
archivo que no es un `.vmap` (vacío, o sin 4 bytes por tile) son errores. `tiled2vircon` escribe 0 por un tile volteado en
horizontal; las versiones hasta la v26.11.05 además escriben un archivo dañado a partir de un mapa cuyo formato de capa de
tiles es Base64 (usa CSV, o `MEDIAtoVIRCON`). Para v32cc un `.vmap` necesita v32cc 20261229-dev o posterior. Si tienes el
`.tmx`, es más sencillo nombrar ese.

### Scripts de compilación

Siempre que se escribe el XML, v32c++ escribe también `Make.sh` (bash) y
`Make.bat` (Windows), al estilo de los proyectos de ejemplo de Vircon32, con la
misma información: transpilar (v32c++ de nuevo, con tus opciones
`-I`/`-D`/`-U`/`-b`/`-g` y `--no-build-scripts`), `compile`, `assemble`,
`png2vircon` para cada `#texture`, `wav2vircon` para cada `#sound` y `packrom`.
Se escriben junto al fuente, o en su directorio padre cuando el fuente está en
un directorio `src/` y ese padre tiene (o, por `-o`, recibe) un `obj/`; todas
las rutas son relativas a esa carpeta, en la que los scripts entran primero. Cada
script comprueba antes que las herramientas que usa están en el `PATH` (si falta
`v32c++`, `compile`..., se detiene con «ERROR: X is needed to build, but
was not found in PATH»). Si `v32opt` está
disponible al ejecutar el script, también se hace la versión optimizada
(`v32opt -O3`, `gameOpt.vbin`, `gameOpt.xml`, `bin/gameOpt.v32`); si no, se omite
con un aviso. `NO_OPT` (cualquier valor) la omite, `V32OPT` nombra otro
optimizador y `V32OPT_FLAGS` sustituye a `-O3`, como en los scripts de v32as,
v32cc y v32lua. Un fallo en los pasos optimizados es solo un aviso, y un
`bin/gameOpt.v32` anterior se borra al empezar cada compilación. Un
`Make.sh`/`Make.bat` que v32c++ no escribió nunca se
sobrescribe (se avisa). `--no-build-scripts` lo desactiva todo, igual que `-x`.

#### Makefile, otros formatos multimedia y mensajes

Lo siguiente funciona igual en los scripts de construcción de v32as, v32cc, v32c++ y v32lua.

* **Qué scripts.** `--build-scripts=sh,bat,make` admite cualquiera de los tres. Por defecto se escriben `sh,bat` junto con el XML. `--build-script-dir=DIR` (o `--build-script-dir DIR`) los pone en otro sitio. Se acepta `--titleopt` además de `--title-opt`. `-MD` / `-MF FICHERO` escriben un fichero de dependencias para make. El compilador y el ensamblador quedan escritos en los scripts por su nombre (`--compiler`, `--assembler`).
* **El Makefile** (GNU make) tiene los pasos de `Make.sh`: `make` construye, `make clean` borra lo construido. Reconstruye lo que cambió, siguiendo los fuentes, las cabeceras y las bibliotecas. Un `Makefile` sin la marca `Generated by v32c++` nunca se reemplaza.
* **Variables**, en el entorno de `Make.sh` / `Make.bat` o en la línea de `make`: `V32CXX`, `PACKROM`, `PNG2VIRCON`, `WAV2VIRCON`, `MEDIACONV` y `V32OPT` nombran programas; `V32OPT_FLAGS` sustituye a `-O3`; `NO_OPT=1` omite la construcción optimizada.
* **Texturas y sonidos.** Los `.png` y `.wav` los convierten `png2vircon` y `wav2vircon` de las DevTools; [MEDIAtoVIRCON](https://github.com/wedge1020/MEDIAtoVIRCON) los sustituye cuando no se encuentra el conversor oficial, o siempre con `FORCE_MEDIACONV=1`. Otros formatos (`.jpg`, `.gif`, `.bmp`, `.tga`, `.webp`, ... para texturas; `.mp3`, `.ogg`, `.flac`, `.opus`, ... para sonidos) los convierte `MEDIAtoVIRCON`, que solo necesita un proyecto que declare uno de esos ficheros. En una construcción de BIOS los sonidos que convierte reciben `--bios` (el límite de sonido de la BIOS). Un `.vtex` o `.vsnd` no necesita conversión.
* **Nombres iguales.** Dos ficheros que darían el mismo fichero convertido (`a.png` y `a.jpg` en una carpeta) se escriben como `a.vtex` y `a_2.vtex`.
* **Un paso optimizado que falla** es una advertencia, y el cartucho normal se construye igualmente (`make` también sigue). Se borra el `bin/NOMBREOpt.v32` anterior.

Los mensajes:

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

## Dialectos de salida

`--target=vircon32` (el valor por defecto) emite C de Vircon32, con todas las
peculiaridades de ese dialecto resueltas: sin la palabra clave `struct` en las
referencias a tipos, declaradores de arreglos y de punteros a función
invertidos, `void main(void)`, `NULL`, sin operador ternario ni coma, parámetros
y retornos de una palabra, `&` en los nombres de función, y el resto
catalogado en [`docs/VIRCON32_QUIRKS.es.md`](docs/VIRCON32_QUIRKS.es.md).
`--target=standard` emite en su lugar C portable (sin XML ni mapa de
depuración), para usar v32c++ como un traductor corriente de C++ a C o para
comprobar la salida con `gcc`; allí `main` conserva su tipo de retorno
declarado.

`--target=v32cc` es C de Vircon32 escrito para
[v32cc](https://github.com/wedge1020/v32cc) en lugar del compilador oficial.
v32cc ya desplaza los `int` de forma aritmética y compara y divide los
valores `unsigned` como sin signo, así que en vez de las reescrituras
`__v32_sar`, `__v32_udiv`/`__v32_umod` y de cambio de signo que necesita el
compilador oficial, la salida deja el `>>` con signo tal cual y pone una
conversión `(unsigned)` en los operandos de un `>>`, `<`, `>`, `<=`, `>=`,
`/` o `%` sin signo, para que v32cc elija la instrucción sin signo sea cual
sea el tipo con que se impriman. Todo lo demás coincide con
`--target=vircon32`. `--compiler=v32cc` (o un `V32CXX_COMPILER` que empiece
por `v32cc`) lo activa salvo que se dé un `--target`.

## Demos

| Demo | Lenguaje | Qué es |
| ---- | -------- | ------ |
| [`demos/cxx/tempest_32k`](demos/cxx/tempest_32k/README.md) | C++ | un juego de disparos en tubo al estilo TEMPEST, de varios archivos |
| [`demos/cxx/space_invaders`](demos/cxx/space_invaders/README.md) | C++ | «SPACE INVADERS++», con potenciadores, de varios archivos |
| `demos/cxx/star_raiders` | C++ | un juego espacial al estilo Star Raiders |
| [`demos/cxx/v32io`](demos/cxx/v32io/README.md) | C++ | ejemplos de teclado y ratón (necesitan un dispositivo v32io) |
| [`demos/c/rogue`](demos/c/rogue/README.md) | C | Rogue 5.4.4 de Unix, transpilado a partir de sus fuentes |
| [`demos/c/spyvsspy`](demos/c/spyvsspy/README.md) | C | un juego de Spy vs Spy en C puro, y una sonda de cobertura de C |

`make -C demos` construye cada demo que tenga un Makefile (cada una necesita
`v32c++` y las DevTools en el `PATH`; los juegos en C++ usan además `v32opt`
cuando está instalado).

## Documentación

| Documento | Qué cubre |
| --------- | --------- |
| [`man/es/man1/v32c++.1`](man/es/man1/v32c++.1) | la página de manual: cada opción, el lenguaje, el preprocesador, el empaquetado |
| [`man/es/man3/`](man/es/man3) | páginas de la sección 3v32 para las cabeceras: `v32c++-headers(3v32)` para empezar, luego `video.hpp`, ..., `v32c++-string`, `v32libc`, `v32curses`, ... |
| [`docs/V32IO.es.md`](docs/V32IO.es.md) | soporte de teclado y ratón (`v32/keyboard.hpp`, `v32/mouse.hpp`) |
| [`docs/C_INPUT.es.md`](docs/C_INPUT.es.md) | transpilar C, y la biblioteca de C de `libc/` |
| [`docs/SYNTH.es.md`](docs/SYNTH.es.md) | `#tone` y `v32/synth.hpp`: música y efectos de sonido con V32SYNTH |
| [`docs/STRING.es.md`](docs/STRING.es.md) | el `std::string` incorporado |
| [`docs/GENERICS.es.md`](docs/GENERICS.es.md) | `std::array` y `std::vector` |
| [`docs/NATIVE_PASSTHROUGH.es.md`](docs/NATIVE_PASSTHROUGH.es.md) | tipos `native` para estructuras de cabeceras de C |
| [`docs/INLINE_ASSEMBLY_SUPPORT.es.md`](docs/INLINE_ASSEMBLY_SUPPORT.es.md) | sentencias `asm` |
| [`docs/VIRCON32_QUIRKS.es.md`](docs/VIRCON32_QUIRKS.es.md) | todas las formas en que el C de Vircon32 difiere del C estándar, y cómo se maneja cada una |
| [`docs/DESIGN_NOTES.md`](docs/DESIGN_NOTES.md) | detalles internos y la historia completa del desarrollo (solo en inglés) |
| [`docs/TRANSPILER_REPORT.md`](docs/TRANSPILER_REPORT.md) | el informe de carencias del primer port de Space Invaders, con el estado actual (solo en inglés) |

El README y los documentos de referencia (todos salvo `DESIGN_NOTES.md` y
`TRANSPILER_REPORT.md`) están disponibles en inglés, español (`.es.md`) y
francés (`.fr.md`), y las páginas de manual también en `man/es/` y `man/fr/`.

## Estructura del proyecto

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

(El árbol se deja en inglés a propósito: son los nombres y comentarios de los
archivos tal como están en el repositorio.)

## Instalación

Una instalación para todo el sistema deja todo donde lo espera una
configuración de Vircon32. El binario y la página de manual van donde van los
comandos y las páginas de manual; las cabeceras, la biblioteca de C y los
documentos van bajo `v32tools/`, la carpeta que comparten las herramientas de
la comunidad (los archivos de v32opt, y las cabeceras de v32lua en
`v32tools/include/v32lua`), junto a las `DevTools/` oficiales:

| | Linux / macOS | Windows (CMake) |
| --- | --- | --- |
| transpilador (`v32c` es una copia) | `/usr/local/bin/v32c++`, `/usr/local/bin/v32c` | `C:\Program Files\Vircon32\v32tools\v32c++.exe`, `v32c.exe` |
| páginas de manual (las de v32c++, y las del SDK de Vircon32 de `man/vircon32/`, juntas) | `/usr/local/share/man/man1/*.1.gz`, `/usr/local/share/man/man3/*.3v32.gz` (comprimidas con gzip; los alias son enlaces simbólicos) | `...\v32tools\docs\v32c++\man1`, `...\man3` |
| cabeceras de C++ (`v32/`) | `/usr/local/Vircon32/v32tools/include/v32c++/v32` | `...\v32tools\include\v32c++\v32` |
| biblioteca de C (`libc/`) | `/usr/local/Vircon32/v32tools/include/v32c++/libc` | `...\v32tools\include\v32c++\libc` |
| documentación | `/usr/local/Vircon32/v32tools/docs/v32c++` | `...\v32tools\docs\v32c++` |

Cualquiera de las dos compilaciones lo hace:

```sh
sudo make sysinstall                          # Linux / macOS
sudo make sysuninstall

sudo cmake --install build                    # any system (prefix: /usr/local,
sudo cmake --build build --target uninstall   #   or C:/Program Files/Vircon32)
```

El directorio de cabeceras se compila dentro del transpilador, de modo que tras
instalar, `#include <v32/video.hpp>` (o `<v32/keyboard.hpp>`, ...) funciona
desde cualquier directorio sin `-I`, y la entrada en C encuentra la `libc`
instalada del mismo modo. Con CMake, elige otra ubicación al configurar
(`cmake -S . -B build -DCMAKE_INSTALL_PREFIX=/opt/vircon32`) y el transpilador
buscará allí; `-DV32CXX_INSTALL_INCLUDEDIR=...` (y `BINDIR`, `MANDIR`,
`DOCDIR`) mueven una sola parte. Al desinstalar se eliminan solo los archivos
propios de v32c++, y luego `v32tools/` (y en Linux / macOS `Vircon32/`) solo si
no queda nada más en ellos. En Windows, añade
`C:\Program Files\Vircon32\v32tools` a tu `PATH`, como con las DevTools.

**Idioma de la documentación.** Por defecto, ambas compilaciones instalan los
documentos en todos los idiomas (`README.md`, `README.es.md`, `README.fr.md`,
`docs/V32IO.es.md`, ...) y las páginas de manual en inglés más las traducidas
en los árboles de idioma estándar (`man/es/` se instala en
`/usr/local/share/man/es/man1` y `man3`, `man/fr/` en `.../fr/man1` y `man3`,
de modo que `man` elige el idioma según `LANG`). `DEST_LANG=es` o `DEST_LANG=fr`
(`sudo make sysinstall DEST_LANG=es`, o `cmake -S . -B build -DDEST_LANG=es`)
instala en cambio solo ese idioma: el README y los documentos traducidos con
esos nombres simples (y los enlaces entre ellos ajustados), junto a los
documentos que existen solo en inglés (`docs/DESIGN_NOTES.md`, ...), y las
páginas de manual en ese idioma directamente en `man1` y `man3`.
`DEST_LANG=en` instala solo los documentos y las páginas de manual en inglés.
Las páginas del SDK de Vircon32 (`man/vircon32/`) existen solo en inglés y se
instalan siempre.

`make install` / `make uninstall` copian en cambio solo el binario a `~/bin`.
Los valores por defecto de instalación de la compilación con Makefile (el
directorio de cabeceras, los nombres de las variables de entorno, algunos
límites) viven en [`inc/config.h`](inc/config.h); cámbialos allí y recompila, o
sobrescríbelos al construir:

```sh
make CFLAGS="-Wall -Wextra -g -Iinc -MMD -MP -DV32CXX_INCLUDE_PATH='\"/opt/v32tools/include/v32c++\"'"
```

## Versionado

La versión es `YYYYMMDD-estado` (`-dev` o `-release`), el mismo esquema que
v32lua, y vive en un solo lugar: `VERSION` en [`inc/v32cxx.h`](inc/v32cxx.h),
que es lo que imprime `v32c++ --version`. Para cambiarla, edítala allí y
ejecuta `make version`, que la estampa (con la fecha de hoy) en la cabecera
`.TH` de cada página de manual de `man/man1` y `man/man3` que nombre a v32c++, y
en las de `man/es/` y `man/fr/` (con la fecha en el idioma de cada una). Las
páginas alias y las páginas de otros proyectos (las del SDK de Vircon32, en
`man/vircon32/`) se dejan intactas, y una página que ya está al día no se
reescribe.

## Lanzamientos y compilaciones automáticas

[`.github/workflows/release-builds.yml`](.github/workflows/release-builds.yml)
(según el modelo del de v32lua) se ejecuta solo cuando se inicia a mano, desde
la pestaña Actions, como una ejecución `test` o `release` (nada se ejecuta al
hacer push). Los trabajos:

| Trabajo | Qué hace |
| ------- | -------- |
| Read Version | lee `VERSION` de `inc/v32cxx.h`; comprueba que `make version` la ha estampado en las páginas de manual (una advertencia en una ejecución `test`, un error en una `release`), que `man/vircon32/` y `man/` no comparten ningún nombre de página, y que cada página alias conduce a algún lugar |
| Test Against the Vircon32 Toolchain | `make realcheck` (arriba), con la cadena de herramientas en caché entre ejecuciones |
| CMake Build, Test and Install | configurar, construir, `ctest`, y luego `cmake --install` en un directorio temporal, comprobando el binario, las cabeceras y cada página de manual, comprimida, con los alias como enlaces (Linux y macOS) |
| Build | Windows (x86_64, arm64), macOS (x86_64, arm64), Linux (x86_64, arm64, Raspberry Pi) y, opcionalmente, OpenBSD y Haiku, cada uno con prueba de humo (`scripts/smoke_test.sh`) y comprimido en zip (`scripts/stage_package.sh`) |
| Release | para una ejecución `release`: un lanzamiento de GitHub `v<VERSION>` para el commit que se construyó, con todos los zips, un `SHA256SUMS.txt` y el texto de [`.github/release-notes.md`](.github/release-notes.md). Se deja como borrador para revisarlo y publicarlo a mano, salvo que la ejecución se iniciara con `publish_release` marcado, lo que lo publica de inmediato; una versión `-dev` se marca como prelanzamiento |

**Zips de publicación en tu propio ordenador.** `make release-build` crea el zip de publicación de este sistema, lo
prueba y lo deja en `build/dist/`, como el flujo de trabajo de publicación; `make release-upload` lo añade a la
versión publicada en GitHub, con su suma de comprobación (pregunta antes, y necesita `gh`). Sirve para cuando GitHub
no tiene un Mac libre: los zips de macOS del flujo de trabajo son opcionales. En un Mac, `MAC_ARCH=x86_64` o `arm64`
crea el del otro tipo. `make archive` también copia estos zips a `../`.

Un zip de lanzamiento se descomprime directamente en `v32tools/`
(`/usr/local/Vircon32/v32tools` o `<Program Files>/Vircon32/v32tools`): el
binario, `include/v32c++/` (`v32/` y `libc/`) y `docs/v32c++/` con los
documentos y las páginas de manual en `man1/` y `man3/`, las de v32c++ y las
del SDK de Vircon32 juntas (`man -M docs/v32c++ 3v32 string.h`). Para hacer un
lanzamiento: establece `VERSION`, ejecuta `make version`, actualiza el texto de
`.github/release-notes.md` (`@VERSION@` se convierte en la versión), haz commit
e inicia el flujo de trabajo con `release`; después revisa el borrador en la
página de Releases y pulsa **Publish release** (o marca `publish_release` al
iniciar el flujo de trabajo, para saltarte ese paso).

## Colaboración con IA

Esta herramienta se desarrolló en estrecha colaboración con una IA. Dudo en
llamarla «vibe-coded», ya que tengo cierto conocimiento y experiencia con lo
básico. Pero, ciertamente, no habría logrado este nivel de funcionalidad en tan
poco tiempo si la IA no hubiera participado activamente. Siento que asumí más
bien un papel de «jefe de proyecto»: dictar la dirección, resolver problemas,
depurar cuando hizo falta.

Aunque quizá no conozca cada rincón del código tan bien como si lo hubiera
escrito yo mismo por completo, aprecio el apalancamiento que ofrece para crear
nuevas herramientas que puedo usar en el aula, compartir con la comunidad, y
hacer realidad las ideas con mayor rapidez.

Sé que esto puede cruzar, o ser, una línea de dudosa difusidad/aceptabilidad
para algunos. Pero, siendo una herramienta de nicho en un entorno de nicho,
puede ser igual de fácil ignorarla.

## Comentarios

Esto se construye a la vista de todos como un proyecto de enseñanza y se
comparte con la comunidad de Vircon32 — si algo se rompe, se transpila mal, o
te gustaría que se priorizara alguna característica concreta de C++, por favor
abre una incidencia en <https://github.com/wedge1020/v32cxx>.
