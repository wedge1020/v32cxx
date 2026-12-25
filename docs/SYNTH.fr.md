# V32SYNTH dans v32c++ : `#tone` et `v32/synth.hpp`

[Version anglaise / in English](SYNTH.md) | [Version espagnole / en español](SYNTH.es.md) <!-- langlinks -->

V32SYNTH est un synthétiseur de sons partagé par les outils v32 (v32lua, v32cc, v32c++, V32BASIC, v32as) : un fichier
texte `.tone` contient des instruments, des morceaux et des effets sonores ; le compilateur le transforme en une table en
ROM plus un son court en boucle par forme d'onde, et un petit lecteur construit sur la SPU de Vircon32 le joue note par
note, une image à la fois. Un morceau coûte 2 mots par note au lieu des secondes d'audio à 44,1 kHz qu'exige un VSND. Le
format et le lecteur se comportent de la même façon dans tous les outils, si bien qu'un fichier `.tone` passe d'un
langage à l'autre sans changement.

## Utilisation

```cpp
#tone tunes "music/chiptune.tone"      // NAME "file", relative to the source file (or the -I paths)
#title "Synth demo"
#include "input.h"
#include "time.h"

void main()
{
    synth_play( tunes_theme );               // a song from the file
    while( true )
    {
        if( gamepad_button_a() == 1 ) synth_sfx( tunes_coin );
        if( gamepad_button_b() == 1 ) synth_note( 12, tunes_lead, 72, 20, 15 );
        synth_update();                      // once a frame, before end_frame()
        end_frame();
    }
}
```

`#tone NOM "fichier"` :

* lit et vérifie le fichier (une erreur nomme le fichier `.tone` et sa ligne) ;
* ajoute un `#sound` par forme d'onde utilisée par le fichier, `v32synth_<wave>`, depuis `v32synth_<wave>.wav`, un
  fichier que v32c++ écrit à côté du `.tone` (réécrit seulement quand ses octets changent). Le chemin de l'indication est
  le dossier du `.tone` tel que vous l'avez écrit, si bien que le XML et les scripts de construction le traitent comme
  n'importe lequel de vos `#sound`. Chaque onde est un seul son pour tout le programme, et son numéro vient après les
  lignes `#sound` situées au-dessus du `#tone` ;
* développe `v32/synth.hpp`, le lecteur (du C simple, qui se lit donc de la même façon en C++ et en entrée C, fichiers
  `.c`) ;
* définit la banque comme une table en ROM, `const int v32synth_bank_NAME[] __attribute__((rom))`, et une macro pour
  chaque nom du fichier : `NAME_theme` pour un morceau ou un effet sonore, `NAME_lead` pour un instrument. Ce sont des
  `const int *`, des adresses dans la banque ;
* ajoute le `.tone` aux dépendances (`-MD`).

`NOM` est un identificateur ; un programme peut avoir plusieurs banques, chacune avec ses propres noms. Quand plusieurs
fichiers sont liés en un seul programme, écrivez le `#tone` dans chaque fichier qui utilise les noms (ou dans un en-tête
qu'ils incluent) : la banque est définie une seule fois, les noms dans chaque fichier. Un `NOM` correspond à un seul
fichier `.tone`.

Les deux cibles fonctionnent : le C généré n'utilise rien que le compilateur d'origine et v32cc lisent différemment
(aucun pointeur comparé à `NULL`, aucun littéral flottant sauf `15.0`), et l'audio est le même que celui de v32lua et de
v32cc pour le même fichier, échantillon par échantillon, avec `--target=v32cc` comme avec la cible par défaut (vérifié
via `v32cc --stock-mode`).

Le lecteur utilise les canaux 4 à 15 de la SPU (8 voix pour la musique, 4 pour les effets). Gardez vos propres appels à
`play_sound` / `select_channel`, et vos `v32::Channel`, sur les canaux 0 à 3.

## Fonctions (`v32/synth.hpp`)

| Appel | Effet |
|---|---|
| `synth_update()` | fait avancer chaque voix d'une image. Appelez-la une fois par image. |
| `synth_play(cue)` | lance un morceau (ou un effet) sur les voix de musique ; le morceau en cours s'arrête |
| `synth_sfx(cue)` | lance un morceau ou un effet sur les voix d'effets, à tour de rôle (les effets peuvent se superposer) |
| `synth_stop(cue)` | arrête les voix qui jouent ce morceau |
| `synth_stop_music()` | arrête les voix de musique (les effets continuent) |
| `synth_playing(cue)` | 1 tant qu'une voix joue ce morceau, sinon 0 |
| `synth_music_playing()` | 1 tant qu'une voix de musique joue |
| `synth_note(voice, inst, note, frames, volume)` | une note : `voice` 1..12, `inst` un instrument (`NAME_lead`), `note` un numéro MIDI (60 = do central ; 0 relâche la voix), `frames` sa durée avant le relâchement (0 = tenue), `volume` 0..15 |
| `synth_volume(v)` | volume général, 0..15 (15 par défaut) |
| `synth_volume_music(v)` | volume des voix de musique (1 à 8, canaux 4 à 11 de la SPU), 0..15 (15 par défaut) |
| `synth_volume_sfx(v)` | volume des voix d'effets (9 à 12, canaux 12 à 15 de la SPU), 0..15 (15 par défaut) |
| `synth_volume_voice(voice, v)` | volume d'une voix, 1..12, 0..15 (15 par défaut) ; les autres numéros de voix sont ignorés |

Toutes les fonctions prennent les adresses que définit `#tone` ; rien n'est vérifié à l'exécution. Ce sont des fonctions
C : elles ne sont pas dans `namespace v32`.

## Coûts (v32sim, 20261225)

| Programme | Cycles par image (sur 250 000) |
|---|---|
| un morceau à 7 voix et 4 effets (`chiptune.tone`, `--compiler=v32cc`) | 3 046 en moyenne, 6 582 au p95, 8 241 au maximum |

Les formes d'onde occupent environ 28 Ko de la cartouche (dont 16 Ko pour la longue onde `noise`, seulement si un
instrument l'utilise) ; un morceau coûte 2 mots par note.

## Écoute préalable

`v32tone` (fourni avec v32lua) rend un morceau ou un effet en WAV sans cartouche, vérifie qu'un fichier ne sature pas,
importe du MIDI et convertit un morceau en un seul VSND quand vous préférez le jouer avec `play_sound` :

```
v32tone check  music/chiptune.tone
v32tone render music/chiptune.tone theme theme.wav
v32tone midi   song.mid -o song.tone
```

## Le format `.tone` (format 1)

Un fichier texte organisé en lignes. Commentaires : `#` en début de ligne, ou `;` ou `//` n'importe où. Les noms sont
faits de lettres, de chiffres et de `_`, et distinguent les majuscules des minuscules.

```
tempo 132

instrument lead wave=pulse25 vol=0.6 adsr=1,8,0.6,10 vibrato=0.15,6,12
instrument bass wave=nestri  vol=0.8 adsr=0,4,0.8,3
instrument kick wave=sine    vol=0.8 adsr=0,6,0,0 slide=-1.6 pitch=c3

song theme loop
1: @lead o4 l8 [e g a >c< b a g e]2
2: @bass o2 l8 [c c >c< c a a >a< a]2
3: @kick l4 [c c c c]4
end

sfx coin
1: @lead o6 l32 b >e8
end
```

### `tempo N`

Tempo par défaut en temps par minute (120 par défaut) pour les morceaux qui suivent. Une noire dure `3600 / N` images.

### `instrument NAME key=value ...`

| Clé | Valeur | Par défaut |
|---|---|---|
| `wave=` | `sine` `triangle` `nestri` `saw` `square` `pulse25` `pulse12` `noise` `pnoise` `epiano` `organ` `strings` `reed` `flute` `brass` `marimba` `choir` (`pulse75` = `pulse25`, `pulse50` = `square`) | `square` |
| `vol=` | de 0 à 1 | 0.5 |
| `adsr=` ou `env=` | attaque, déclin (images), maintien (de 0 à 1), relâchement (images) | `0,0,1,4` |
| `vibrato=` ou `vib=` | profondeur (demi-tons), fréquence (Hz)[, délai (images)] | aucun |
| `slide=` | demi-tons par image (négatif : vers le bas), depuis le début de la note | 0 |
| `detune=` | demi-tons (fractions admises) | 0 |
| `pitch=` | une note (`c3`, `f#5`) : toutes les notes sonnent à cette hauteur (percussions) | aucun |
| `arp=` | jusqu'à 4 décalages en demi-tons, en boucle (`0,4,7` = accord majeur) | aucun |
| `arpspeed=` | images par pas d'arpège | 2 |

Les instruments sont numérotés dans l'ordre du fichier (à partir de 0) à travers toutes les banques d'un programme, dans
l'ordre des indications. 255 au plus.

### `song NAME [loop] [tempo=N]` ... `end`, `sfx NAME [tempo=N]` ... `end`

Un morceau ou un effet sonore : d'une à huit lignes de canal, `1:` à `8:` (ou `A:` à `H:`). Une ligne peut se
poursuivre sur la ligne suivante avec la même étiquette. `loop` fait recommencer le morceau à sa fin, ou au `$` de chaque
ligne. Morceaux et effets sonores partagent une seule numérotation (à partir de 0, dans l'ordre du fichier).

La différence : `synth_play` lance un morceau sur les voix de musique (il arrête le morceau en cours), `synth_sfx` lance
un effet sur les voix d'effets (plusieurs peuvent se superposer, à tour de rôle).

### Lignes de canal : MML

| Commande | Signification |
|---|---|
| `c d e f g a b` | une note ; `+` ou `#` dièse, `-` bémol ; puis une durée facultative et des points (`c4.`, `e8`) |
| `r` ou `p` | silence, avec une durée facultative |
| `n<0..127>[,len]` | un numéro de note MIDI (`n60` = do central ; `n0` est un silence) |
| `l<len>` | durée par défaut (`l8` = croches ; 4 par défaut) |
| `o<0..9>`, `>`, `<` | octave (4 par défaut ; `o4 a` vaut 440 Hz), monter, descendre |
| `&` | lie à la note suivante (`c4&c16`) |
| `^<len>` | allonge la dernière note |
| `v<0..15>` | volume de la note (15 par défaut), multiplié par le volume de l'instrument |
| `q<1..8>` | durée sonore : quelle part de chaque note sonne, en huitièmes (8 par défaut : tenue jusqu'à la note suivante) |
| `MN` `ML` `MS` | normal (q7), legato (q8), staccato (q6) ; `MF`/`MB` ignorés |
| `t<bpm>` | tempo à partir d'ici (pour ce canal) |
| `k<n>` | transpose de n demi-tons (`k-2`) |
| `@name` ou `@<n>` | instrument par nom ou par numéro |
| `[ ... ]N` | répète N fois (imbrication possible) |
| `$` | point de boucle d'un morceau en boucle (la ligne recommence ici, pas à son début) |
| `\|` | ignoré (barres de mesure pour la lecture) |

Les durées sont arrondies à des images entières quand le morceau est compilé, en reportant l'erreur d'arrondi, si bien
que les canaux restent synchronisés.

### Vérifications

Le compilateur (et `v32tone check`) refuse une clé, une onde, un instrument ou une commande inconnus, avec le fichier et
la ligne. Il avertit quand les canaux d'un morceau en boucle ont des durées différentes
(`channel 3 is 7.27 s of 14.55 s: it drifts as the song loops`), et `v32tone check` avertit quand le mixage dépasserait
la plage 16 bits de la SPU (la SPU reboucle au lieu d'écrêter, ce qui donne un claquement fort) :
`TOO LOUD: wraps in N samples`.

## Le lecteur

### Ondes

Chaque forme d'onde utilisée par le fichier est un son de la SPU, en boucle de l'échantillon 0 à son dernier échantillon.
La période de boucle de la SPU est `LoopEnd - LoopStart`, donc une onde de période P est stockée sur P + 1 échantillons,
le dernier égal au premier, avec LoopEnd = P. Ondes tonales : P = 256. `noise` : P = 4096 (un LFSR de 15 bits, prise sur
le bit 1 ; la hauteur d'une note de bruit est mise à l'échelle pour que `c8` soit un souffle et `c3` un grondement).
`pnoise` : P = 93 (prise sur le bit 6). Amplitude de crête 8000, si bien que huit voix pleines plus quatre effets au
volume 1 tiennent sur 16 bits dans le cas habituel.

`epiano`, `organ`, `strings`, `reed`, `flute`, `brass`, `marimba` et `choir` sont des ondes douces : un mélange fixe de 14
harmoniques au plus, 257 échantillons comme les autres ondes tonales. Sans arêtes, elles restent douces là où `saw` et les pulses bourdonnent.

### Hauteur

`speed = 2 ^ ((note + detune + slide + arp + vibrato - 69) / 12) * speedA4`, avec `speedA4 = 440 * P / 44100`. Les notes
sont des numéros MIDI (69 = A4 = 440 Hz). Le vibrato est une sinusoïde de la profondeur et de la fréquence données, qui
commence après son délai ; le glissement ajoute sa vitesse à chaque image ; l'arpège avance toutes les `arpspeed`
images.

### Enveloppe et volume

ADSR linéaire en images : attaque de 0 à 1, déclin jusqu'au niveau de maintien, maintien jusqu'à la fin de la durée
sonore de la note, relâchement jusqu'à 0. Volume du canal = niveau x volume de l'instrument x volume de la note (`v`/15)
x volume général x volume du groupe de la voix (musique ou effets) x volume propre de la voix, écrit à chaque image.

### Pas de claquements

Un son qui saute d'une hauteur à une autre produit un claquement. Ce serait le cas d'une note qui commencerait au début de
son onde alors que la précédente sonne encore, d'une note qui s'arrêterait au milieu d'une onde, ou d'une enveloppe courte
qui ferait un grand pas en une seule image. Le lecteur masque donc ces sauts pour les ondes qui n'en ont pas elles-mêmes :
`sine`, `triangle`, `nestri` et les ondes douces.

- La banque contient 65 hauteurs de chacune de ces ondes (une tous les 4 échantillons), et l'onde est enregistrée de façon
  à commencer là où elle passe par zéro en montant.
- Un début de note n'écrit rien dans la SPU : ce que jouait la voix continue jusqu'à ce que `synth_update()` fasse avancer
  la voix dans la même image. La nouvelle onde commence alors (STOP, ASSIGN du son, PLAY ; un son ne peut être assigné
  qu'à un canal arrêté, et PLAY prend l'indicateur de boucle dans le son) à la position où elle est aussi haute que ce
  qu'on a entendu en dernier, dans le même sens si possible. Son attaque part du volume qui sonnait encore, et non de 0.
- Quand le volume d'une voix change de plus de 0,03 en une image, sa position se déplace de la même façon. Si l'onde
  n'atteint cette hauteur nulle part au nouveau volume, le volume de cette image ne baisse que jusqu'à ce que la crête de
  l'onde l'atteigne, et le reste suit aux images suivantes. Si cette image devait finir de nouveau près d'une crête, elle
  joue un peu plus vite, jusqu'au prochain endroit où l'onde est basse. `SPU_ChannelVolume` peut donc dépasser la valeur
  de l'enveloppe pendant trois images au plus.
- Une note finie, ou arrêtée, continue jusqu'à la fin de la période de son onde (`SPU_ChannelLoopEnabled` = 0), un zéro,
  et le canal s'y arrête de lui-même : au plus 256 échantillons de l'onde, moins d'une image pour la plupart des notes.

`saw`, `square`, les impulsions, `noise` et `pnoise` sont faites de sauts : elles commencent, changent et s'arrêtent
aussitôt.

### Cadencement

`synth_update()` fait tout : pour chaque voix, le décompte de la durée sonore, les événements du morceau, l'enveloppe, la
hauteur, puis la vitesse et le volume de la SPU. Les durées des notes sont des images entières (60 par seconde),
arrondies à la compilation du fichier en reportant l'erreur, si bien que les canaux restent synchronisés.
