# V32SYNTH en v32c++: `#tone` y `v32/synth.hpp`

[Versión en inglés / in English](SYNTH.md) | [Versión en francés / en français](SYNTH.fr.md) <!-- langlinks -->

V32SYNTH es un sintetizador de tonos compartido por las herramientas v32 (v32lua, v32cc, v32c++, V32BASIC, v32as): un
archivo de texto `.tone` contiene instrumentos, canciones y efectos de sonido; el compilador lo convierte en una tabla en
ROM más un sonido corto en bucle por cada forma de onda, y un pequeño reproductor construido sobre la SPU de Vircon32 lo
toca nota a nota, un fotograma cada vez. Una canción ocupa 2 palabras por nota en lugar de los segundos de audio a
44,1 kHz que necesita un VSND. El formato y el reproductor se comportan igual en todas las herramientas, así que un
archivo `.tone` pasa de un lenguaje a otro sin cambios.

## Uso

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

`#tone NOMBRE "archivo"`:

* lee y comprueba el archivo (un error nombra el archivo `.tone` y su línea);
* añade un `#sound` por cada forma de onda que usa el archivo, `v32synth_<wave>`, a partir de `v32synth_<wave>.wav`, un
  archivo que v32c++ escribe junto al `.tone` (solo se reescribe cuando cambian sus bytes). La ruta de la indicación es
  la carpeta del `.tone` tal como la escribiste, así que el XML y los scripts de compilación la tratan como cualquier
  `#sound` tuyo. Cada onda es un solo sonido para todo el programa, y su número va después de las líneas `#sound` que
  hay por encima del `#tone`;
* expande `v32/synth.hpp`, el reproductor (C simple, así que se lee igual en C++ y en la entrada C, archivos `.c`);
* define el banco como una tabla en ROM, `const int v32synth_bank_NAME[] __attribute__((rom))`, y una macro para cada
  nombre del archivo: `NAME_theme` para una canción o un efecto de sonido, `NAME_lead` para un instrumento. Son
  `const int *`, direcciones dentro del banco;
* añade el `.tone` a las dependencias (`-MD`).

`NOMBRE` es un identificador; un programa puede tener varios bancos, cada uno con sus propios nombres. Cuando se enlazan
varios archivos en un programa, escribe el `#tone` en cada archivo que use los nombres (o en una cabecera que incluyan):
el banco se define una vez, y los nombres en cada archivo. Un `NOMBRE` corresponde a un solo archivo `.tone`.

Los dos destinos funcionan: el C generado no usa nada que el compilador original y v32cc lean de forma distinta (ningún
puntero comparado con `NULL`, ningún literal flotante salvo `15.0`), y el audio es el mismo que el de v32lua y v32cc para
el mismo archivo, muestra a muestra, con `--target=v32cc` y con el destino por defecto (comprobado mediante
`v32cc --stock-mode`).

El reproductor usa los canales 4 a 15 de la SPU (8 voces para la música, 4 para los efectos). Deja tus propias llamadas a
`play_sound` / `select_channel`, y tus `v32::Channel`, en los canales 0 a 3.

## Funciones (`v32/synth.hpp`)

| Llamada | Hace |
|---|---|
| `synth_update()` | avanza cada voz un fotograma. Llámala una vez por fotograma. |
| `synth_play(cue)` | inicia una canción (o un efecto) en las voces de música; la canción que sonaba se detiene |
| `synth_sfx(cue)` | inicia una canción o un efecto en las voces de efectos, por turnos (los efectos pueden solaparse) |
| `synth_stop(cue)` | detiene las voces que tocan esa pieza |
| `synth_stop_music()` | detiene las voces de música (los efectos siguen sonando) |
| `synth_playing(cue)` | 1 mientras una voz toca esa pieza, si no 0 |
| `synth_music_playing()` | 1 mientras suena alguna voz de música |
| `synth_note(voice, inst, note, frames, volume)` | una nota: `voice` 1..12, `inst` un instrumento (`NAME_lead`), `note` un número MIDI (60 = do central; 0 libera la voz), `frames` cuánto dura antes de la liberación (0 = sostenida), `volume` 0..15 |
| `synth_volume(v)` | volumen general, 0..15 (por defecto 15) |
| `synth_volume_music(v)` | volumen de las voces de música (1 a 8, canales 4 a 11 de la SPU), 0..15 (por defecto 15) |
| `synth_volume_sfx(v)` | volumen de las voces de efectos (9 a 12, canales 12 a 15 de la SPU), 0..15 (por defecto 15) |
| `synth_volume_voice(voice, v)` | volumen de una voz, 1..12, 0..15 (por defecto 15); otros números de voz se ignoran |

Todas las funciones toman las direcciones que define `#tone`; nada se comprueba en tiempo de ejecución. Al ser funciones
de C, no están en `namespace v32`.

## Costes (v32sim, 20261225)

| Programa | Ciclos por fotograma (de 250.000) |
|---|---|
| una canción de 7 voces y 4 efectos (`chiptune.tone`, `--compiler=v32cc`) | 3.046 de media, 6.582 p95, 8.241 máx. |

Las formas de onda ocupan unos 28 KB del cartucho (16 KB de ellos la onda larga `noise`, solo si algún instrumento la
usa); una canción ocupa 2 palabras por nota.

## Escucha previa

`v32tone` (de v32lua) convierte una canción o un efecto en un WAV sin cartucho, comprueba si un archivo satura, importa
MIDI y convierte una canción en un único VSND cuando prefieres tocarla con `play_sound`:

```
v32tone check  music/chiptune.tone
v32tone render music/chiptune.tone theme theme.wav
v32tone midi   song.mid -o song.tone
```

## El formato `.tone` (formato 1)

Un archivo de texto por líneas. Comentarios: `#` al principio de una línea, o `;` o `//` en cualquier lugar. Los nombres
son letras, dígitos y `_`, y distinguen mayúsculas de minúsculas.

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

Tempo por defecto en pulsos por minuto (por defecto 120) para las canciones que le siguen. Una negra dura `3600 / N`
fotogramas.

### `instrument NAME key=value ...`

| Clave | Valor | Por defecto |
|---|---|---|
| `wave=` | `sine` `triangle` `nestri` `saw` `square` `pulse25` `pulse12` `noise` `pnoise` `epiano` `organ` `strings` `reed` `flute` `brass` `marimba` `choir` (`pulse75` = `pulse25`, `pulse50` = `square`) | `square` |
| `vol=` | 0 a 1 | 0.5 |
| `adsr=` o `env=` | ataque, caída (fotogramas), sostenimiento (0 a 1), liberación (fotogramas) | `0,0,1,4` |
| `vibrato=` o `vib=` | profundidad (semitonos), frecuencia (Hz)[, retardo (fotogramas)] | ninguno |
| `slide=` | semitonos por fotograma (negativo: hacia abajo), desde el inicio de la nota | 0 |
| `detune=` | semitonos (se admiten fracciones) | 0 |
| `pitch=` | una nota (`c3`, `f#5`): todas las notas suenan a esta altura (percusión) | ninguno |
| `arp=` | hasta 4 desplazamientos en semitonos, en ciclo (`0,4,7` = acorde mayor) | ninguno |
| `arpspeed=` | fotogramas por paso del arpegio | 2 |

Los instrumentos se numeran en el orden del archivo (desde 0) a través de todos los bancos de un programa, en el orden de
las indicaciones. Como máximo 255.

### `song NAME [loop] [tempo=N]` ... `end`, `sfx NAME [tempo=N]` ... `end`

Una canción o un efecto de sonido: de una a ocho líneas de canal, `1:` a `8:` (o `A:` a `H:`). Una línea puede seguir en
la línea siguiente con la misma etiqueta. `loop` hace que la canción vuelva a empezar al llegar al final, o en el `$` de
cada línea. Las canciones y los efectos de sonido comparten una sola numeración (desde 0, en el orden del
archivo).

La diferencia: `synth_play` inicia una canción en las voces de música (detiene la canción que sonaba), `synth_sfx` inicia
un efecto en las voces de efectos (varios pueden solaparse, por turnos).

### Líneas de canal: MML

| Orden | Significado |
|---|---|
| `c d e f g a b` | una nota; `+` o `#` sostenido, `-` bemol; luego una duración opcional y puntillos (`c4.`, `e8`) |
| `r` o `p` | silencio, con una duración opcional |
| `n<0..127>[,len]` | un número de nota MIDI (`n60` = do central; `n0` es un silencio) |
| `l<len>` | duración por defecto (`l8` = corcheas; por defecto 4) |
| `o<0..9>`, `>`, `<` | octava (por defecto 4; `o4 a` son 440 Hz), subir, bajar |
| `&` | liga con la nota siguiente (`c4&c16`) |
| `^<len>` | alarga la última nota |
| `v<0..15>` | volumen de la nota (por defecto 15), multiplicado por el volumen del instrumento |
| `q<1..8>` | duración sonora: qué parte de cada nota suena, en octavos (por defecto 8: sostenida hasta la nota siguiente) |
| `MN` `ML` `MS` | normal (q7), legato (q8), staccato (q6); `MF`/`MB` se ignoran |
| `t<bpm>` | tempo a partir de aquí (en este canal) |
| `k<n>` | transporta n semitonos (`k-2`) |
| `@name` o `@<n>` | instrumento por nombre o por número |
| `[ ... ]N` | repite N veces (se pueden anidar) |
| `$` | punto de bucle de una canción en bucle (la línea vuelve a empezar aquí, no en su inicio) |
| `\|` | se ignora (barras de compás para leer mejor) |

Las duraciones se redondean a fotogramas enteros cuando se compila la canción, arrastrando el error de redondeo, así que
los canales se mantienen sincronizados.

### Comprobaciones

El compilador (y `v32tone check`) rechaza una clave, onda, instrumento u orden desconocidos, con el archivo y la línea.
Avisa cuando los canales de una canción en bucle tienen duraciones distintas
(`channel 3 is 7.27 s of 14.55 s: it drifts as the song loops`), y `v32tone check` avisa cuando la mezcla superaría el
rango de 16 bits de la SPU (la SPU da la vuelta, no recorta, así que se oye un chasquido fuerte):
`TOO LOUD: wraps in N samples`.

## El reproductor

### Ondas

Cada forma de onda que usa el archivo es un sonido de la SPU, en bucle desde la muestra 0 hasta su última muestra. El
periodo de bucle de la SPU es `LoopEnd - LoopStart`, así que una onda de periodo P se guarda como P + 1 muestras, la
última igual a la primera, con LoopEnd = P. Ondas tonales: P = 256. `noise`: P = 4096 (un LFSR de 15 bits, toma en el
bit 1; la altura de una nota de ruido se escala para que `c8` sea un siseo y `c3` un retumbo). `pnoise`: P = 93 (toma
en el bit 6). Amplitud de pico 8000, así que ocho voces completas más cuatro efectos a volumen 1 caben en 16 bits en el
caso habitual.

`epiano`, `organ`, `strings`, `reed`, `flute`, `brass`, `marimba` y `choir` son ondas suaves: una mezcla fija de hasta 14
armónicos, 257 muestras como las demás ondas tonales. No tienen aristas, así que suenan suaves donde `saw` y los pulsos zumban.

### Altura

`speed = 2 ^ ((note + detune + slide + arp + vibrato - 69) / 12) * speedA4`, con `speedA4 = 440 * P / 44100`. Las notas
son números MIDI (69 = A4 = 440 Hz). El vibrato es una sinusoide de la profundidad y la frecuencia dadas, que empieza
tras su retardo; el deslizamiento suma su velocidad en cada fotograma; el arpegio avanza cada `arpspeed` fotogramas.

### Envolvente y volumen

ADSR lineal en fotogramas: ataque de 0 a 1, caída hasta el nivel de sostenimiento, sostenimiento hasta que termina la
duración sonora de la nota, liberación hasta 0. Volumen del canal = nivel x volumen del instrumento x volumen de la nota
(`v`/15) x volumen general x volumen del grupo de la voz (música o efectos) x volumen propio de la voz, escrito en cada
fotograma.

### Sin chasquidos

Un sonido que salta de una altura a otra produce un chasquido. Lo harían una nota que empezara al principio de su onda
mientras la anterior aún sonaba, una nota que se detuviera en mitad de una onda o una envolvente corta que diera un paso
grande en un solo fotograma. Por eso el reproductor oculta esos saltos en las ondas que no tienen saltos propios: `sine`,
`triangle`, `nestri` y las ondas suaves.

- El banco contiene 65 alturas de cada una de estas ondas (una cada 4 muestras), y la onda se guarda de modo que empiece
  donde cruza el cero subiendo.
- Un inicio de nota no escribe nada en la SPU: lo que la voz estaba tocando sigue hasta que `synth_update()` avanza la voz
  en ese mismo fotograma. Entonces empieza la onda nueva (STOP, ASSIGN del sonido, PLAY; un sonido solo puede asignarse a
  un canal detenido, y PLAY toma el indicador de bucle del sonido) en la posición donde está a la misma altura que lo
  último que se oyó, y en el mismo sentido si es posible. Su ataque parte del volumen que aún sonaba, no de 0.
- Cuando el volumen de una voz cambia más de 0,03 en un fotograma, su posición se mueve del mismo modo. Si con el volumen
  nuevo la onda no llega a esa altura en ningún punto, el volumen de ese fotograma baja solo hasta que la cresta de la
  onda la alcance, y el resto sigue en los fotogramas siguientes. Si ese fotograma fuera a terminar otra vez cerca de una
  cresta, suena un poco más rápido, hasta el siguiente punto donde la onda es baja. Así, `SPU_ChannelVolume` puede quedar
  por encima del valor de la envolvente durante tres fotogramas como mucho.
- Una nota que termina, o que se detiene, sigue hasta el final del periodo de su onda (`SPU_ChannelLoopEnabled` = 0), que
  es un cero, y el canal se detiene ahí por sí solo: como mucho 256 muestras de la onda, menos de un fotograma en la
  mayoría de las notas.

`saw`, `square`, los pulsos, `noise` y `pnoise` están hechos de saltos, así que empiezan, cambian y se detienen al
instante.

### Temporización

`synth_update()` lo hace todo: por cada voz, la cuenta atrás de la duración sonora, los eventos de la canción, la
envolvente, la altura, y luego la velocidad y el volumen de la SPU. Las duraciones de las notas son fotogramas enteros
(60 por segundo), redondeadas al compilar el archivo arrastrando el error, así que los canales se mantienen
sincronizados.
