# Ghosts'n Demons — Dreamcast

**Dreamcast port by Alfonso M. González "Ryo Suzuki" — [SEGASaturno](https://www.segasaturno.com)**
· Non-commercial fan project / Proyecto de aficionados sin ánimo de lucro ([NOTICE](NOTICE.md))

![Ghosts'n Demons on the Dreamcast](docs/screenshots/title.png)

| | | |
|---|---|---|
| ![Stage 1](docs/screenshots/stage1.png) | ![Stage 2](docs/screenshots/stage2.png) | ![Stage 2 boss](docs/screenshots/boss2.png) |
| ![Stage 3](docs/screenshots/stage3.png) | ![Stage 4](docs/screenshots/stage4.png) | ![Stage 5](docs/screenshots/stage5.png) |

*The Dreamcast version running in an emulator / La versión de Dreamcast en un emulador.*

**[English](#english) · [Español](#español)**

---

## English

*Ghosts'n Demons*, by **BonusJZ**, is a fantastic remake of the WonderSwan *Makaimura*, made with a lot of
personality and a lot of love for the series. A fan game so extraordinary that it deserves a place next to
the games it pays tribute to.

I always wanted to play it on a console, and the Dreamcast looked like a machine that could never hold it.
The game is 91 MB of data made for a PC, where it takes about 205 MB of memory; the console has 16 MB. This
project is the attempt to get it there with nothing cut: every stage, every boss, the endings, the music
and the sound.

**This repository does not contain the game.** You need your own copy, which is free on
[BonusJZ's page](https://bonusjz.itch.io/ghostsn-demons).

A project from **[segasaturno.com](https://www.segasaturno.com)**, the Spanish-language retro gaming
community, online for more than 20 years, with a special fondness for SEGA and its old machines.

> **Beta — testers wanted.** As far as we know, the game can be played from start to finish, but it has
> not been tested in depth on real Dreamcast hardware. If you play it, please open an issue with what you
> found (console or emulator, how you loaded it, and what happened).

### Make your disc

1. Download `Ghosts'nDemons.zip` (the regular, free version, 66 MB) from [the author's page](https://bonusjz.itch.io/ghostsn-demons). Do not extract it.
2. Open the **[disc maker](https://segasaturno-hash.github.io/ghostsndemons-dreamcast/)**, choose the ZIP
   and pick **CDI** (to burn on a CD-R) or **GDI** (GDEMU, MODE, emulators).
3. Play.

Everything runs in your browser, on your computer. Nothing is uploaded. It takes about three minutes and
needs roughly 1 GB of free memory, so use a computer rather than a phone. The port was made and tested
with version 1.8.0 of the game.

### Controls

| Button | Action |
|---|---|
| D-pad / analog stick | Move (down: crouch, up/down: look around) |
| X | Attack (with up: sword) |
| A | Jump (press again in the air: double jump) |
| B | Dodge |
| Y | Gesture (hold it with a direction on the loading screen to pick your starting weapon) |
| L trigger | Show / hide the HUD and scanlines |
| R trigger | Basic shot |
| Start | Pause |
| A+B+X+Y+Start | Soft reset (back to the console menu) |

Everything important is on the face buttons, so an arcade stick works too. The buttons can be changed in
Options > Control options; with a memory card in controller A, options, high scores and the PRO difficulty
unlock are saved (5 blocks). The in-game "How to play" screens explain the moves.

### The problem: 205 MB for a 16 MB console

| | PC | Dreamcast |
|---|---|---|
| Main memory | the game uses about 205 MB | 16 MB |
| Video memory | whatever it takes | 8 MB |
| Sound memory | mixed by the CPU | 2 MB |
| Processor | any modern one | 200 MHz SH-4 |

The game is 4,849 files: 380 character and object models, each with its sprites, sounds and script
programs, and seven worlds with huge backgrounds. OpenBOR loads nearly everything at boot, decodes the
graphics to memory and draws every frame in software.

There was a second problem. The game was made in 2009 for **OpenBOR 3.0 build 2397**, and the source code
of that build no longer exists anywhere: the official repositories are empty before build 3020. Newer
builds behave differently and break the game. The closest thing that survives is a build 2509 kept inside
an old Dingux port.

### What was done

**Result: the whole game on one disc, with the original data converted automatically from the user's own
copy. The goal is 59-60 frames per second at almost every moment of every stage.**

#### 1. An engine that could run it

- **Base:** [OpenBOR 4111 for the Dreamcast](https://github.com/sega-dreamcast/openbor), by SiZiOUS, the
  last official build for the console, on KallistiOS. Build 2509 was tried first on the console: it ran
  out of memory at model 38 of 380. With 4111 it reached 87. Neither got to the title screen.
- **Behaving like 2397.** The differences were found by playing the original on a PC next to the port,
  stage by stage: script commands that changed name, colour cycling in the backgrounds, how characters
  stand on walls and tombstones, backgrounds that wrap, the loading bars, the button layout.

#### 2. Memory: scripts were the real weight

Measured on a PC test build, sprites were only 3-8 MB. The bulk was **script programs**:

| Change | Memory at boot |
|---|---|
| As it comes: one script library of 57 KB compiled again for each of 90 models | 101.7 MB |
| That library compiled once and shared | 43.7 MB |
| Scripts that are the same file shared between models | 38.7 MB |
| Models loaded when their stage starts instead of at boot | 9.8 MB |

Then, on the console itself:

- **Models are released when the stage ends.** The original engine never frees them.
- **Compiled scripts are packed** into blocks after compiling, each instruction is trimmed to 24 bytes,
  more, and the script parser is dropped from memory once everything is compiled.
- **The entity table grows 50 at a time** instead of reserving 150 at once (840 KB).
- **The last boss** (2.3 MB on its own) did not fit after playing the whole game. The fixed cost between
  stages had to go down from 7.9 to 7.1 MB before it did.

#### 3. Graphics: from software to the PowerVR

OpenBOR paints the screen in software and uploads it as one picture. Here the console's graphics chip does
the drawing:

- **Sprites converted beforehand.** The disc maker turns the game's graphics into paletted textures (4 or
  8 bits per pixel) and builds **one package per stage, 33 in all**, holding only what that stage uses.
  The console loads a package straight into video memory, with nothing to decode.
- **Palettes as the game uses them.** Colour changes (armour, hits, bosses) only rewrite a palette.
- **Backgrounds at half size.** Every large background in the game is exact 2x2 pixel art, so it is stored
  at half width and height and drawn doubled: a quarter of the video memory, pixel for pixel the same.
- **Less work per frame.** Sending polygons to the chip cost 5.8 ms per frame; it now costs 1.0 ms. Opaque
  tiles go to the cheap opaque list, small repeated layers are merged when loaded, and layers hidden
  behind others are skipped.
- **Giant sprites.** The scrolling credits are one sprite 1,396 pixels tall, more than a texture allows.
  Cut into strips, that scene went from 25 to 59.6 frames per second.

#### 4. Speed: 200 logic steps per second

OpenBOR runs its game logic 200 times per second. If one step takes more than 5 ms the game falls behind
and never catches up.

- Stage 2 has 80 platforms, each running a script on every step. They are now handled natively, with the
  same result, and rest while nothing touches them.
- Waterfalls, ladders, harpies and rocks only run their scripts when they are doing something. Entities
  far from the screen sleep.
- Platform collisions are sorted by position instead of checking all of them.
- The whole engine is compiled with link-time optimisation: 20-25 % less CPU.

The storm in stage 7, with 100 entities on screen, went from 39 to 59.6 frames per second; the busiest
part of stage 4, with 130, from 47 to 58-59.

#### 5. Sound and disc

- **Effects in the sound chip.** They are converted to ADPCM, kept in sound memory and played by the AICA
  with no CPU cost. Long ones are streamed.
- **Music** is read ahead by a separate thread, so it no longer stutters when the disc is busy.
- **Each model's files sit together on the disc**, so they are read in one go. On a CD-R the game is
  placed towards the outer edge, where the drive reads faster. The image is sized for a 74-minute / 650 MB
  CD-R, so it fits on any CD-R, 650 or 700 MB.

#### 6. The disc maker

The page in [`docs/`](docs) runs the same conversion tools in the browser (Python through Pyodide) and
writes the GDI or CDI itself. The result is identical, byte for byte, to the one made with the command
line tools in [`gnd/tools`](gnd/tools).

### Known issues

- Short pauses (half a second to a second) the first time a large enemy appears.
- Measured in emulators only. A real console is expected to be somewhat slower.
- Only the regular, free version of the game (1.8.0) is supported. The *Supporters Edition* is not: it is a
  different, heavier build that would need its own optimisation work. We may look at it in the future, for
  people who own it.

### Changelog

The disc maker always uses the latest engine: to get these fixes, just make your disc again.

**26 December 2026**

- Fixed: the game stayed on a black screen when the game ended (after losing the last life).
- Fixed: a memory error after finishing a stage that could cause random freezes in maps and menus.
- New: soft reset with A+B+X+Y+Start, which exits to the console menu.
- New: VMU saving (5 blocks, first memory card on controller A): options, high scores and the KING (PRO)
  difficulty unlock, which was never unlocked on Dreamcast before.
- New: Jump Pack vibration when you are hit and when you die (strength not yet tuned on a real console).
- Fixed: sound balance. Sound effects were far too loud compared with the music (about 18 dB more than in
  the PC version) and distorted when several played at once; the music/effects balance now matches PC.
- New default controls: X attack, A jump, B dodge, Y gesture, L trigger HUD/scanlines, R trigger basic
  shot, Start pause. Everything important is on the face buttons, so it also works with an arcade stick.
  Before, the game's main attack was on the R trigger. You can still change them in Options; button
  settings saved with the old layout are reset once.
- Removed the frequency and bits option from the sound menu; it had no effect on Dreamcast (mixing is
  always at 22,050 Hz).

**23 December 2026**

- Fixed: in the intro, Arthur stayed seated when the princess is kidnapped.
- Stage music now starts when loading finishes, not during it.
- The CDI image now fits any CD-R, 650 or 700 MB.

### Layout

```
engine/            OpenBOR 4111 with the Dreamcast and Ghosts'n Demons changes
  dc/              video (PowerVR), native sprites and layers, sound, disc
docs/              the disc maker (GitHub Pages)
gnd/tools/         conversion tools: gnd2dc.py (whole conversion), mkdisc.py (GDI / CDI), ...
gnd/parches/       patches applied to the engine during the port
gnd/scripts-prueba test and build scripts
```

Building needs KallistiOS 2.2: `source ~/dc/kos/environ.sh; cd engine; make BUILD_DC=1 DC_RELEASE=1`.
The original OpenBOR readme is in [README-OpenBOR.md](README-OpenBOR.md).

### Disclaimer

This is a fan project, made by hobbyists in their spare time, for the love of the Dreamcast and of this
series. It is free, it makes no money and it will never be sold. It contains no game data and no material
from Capcom: each user makes the disc from their own copy of BonusJZ's free fan game.

*Ghosts'n Goblins*, *Ghouls'n Ghosts*, *Makaimura*, Arthur and all related names and characters are
trademarks and property of **Capcom Co., Ltd.** This project is not affiliated with, endorsed by or
connected to Capcom, SEGA, BonusJZ, Senile Team or the OpenBOR Team. Those names are used only to say what
the project is about.

This is **homebrew**: unofficial software written by fans for a console that is no longer on sale. It
is not licensed, approved or supported by SEGA. *SEGA* and *Dreamcast* are trademarks of SEGA Corporation.
It was built with free tools (KallistiOS), without SEGA's official development kit.

It is provided as it is, with no warranty of any kind. Use it at your own risk.

### Credits and licence

- **Ghosts'n Demons:** BonusJZ. All the merit of the game is his.
- **OpenBOR:** Senile Team and the OpenBOR Team.
- **OpenBOR for the Dreamcast:** SiZiOUS.
- **KallistiOS:** its authors and contributors.
- **This port:** Alfonso M. González "Ryo Suzuki" ([SEGASaturno](https://www.segasaturno.com)), developed
  with the help of Claude (Anthropic's AI) as a programming assistant.

A non-commercial fan project, made as a hobby. It is free and **must not be sold**, and neither may the
discs made with it. OpenBOR keeps its own licence ([LICENSE](LICENSE)); what we wrote is under a free
non-commercial licence ([LICENSE-PORT](LICENSE-PORT.md)). Full details in [NOTICE.md](NOTICE.md).

---

## Español

*Ghosts'n Demons*, de **BonusJZ**, es un fantástico remake del *Makaimura* de WonderSwan, hecho con mucha
personalidad y mucho amor por la saga. Un fan game tan extraordinario que merece estar al lado de los
juegos que homenajea.

Siempre quise jugarlo en una consola, y Dreamcast parecía imposible que pudiera con él. El juego son 91 MB
de datos hechos para un PC, donde ocupa unos 205 MB de memoria; la consola tiene 16 MB. Este proyecto es
el intento de llevarlo sin recortar nada: todas las fases, todos los jefes, los finales, la música y los
sonidos.

**Este repositorio no contiene el juego.** Necesitas tu propia copia, que es gratuita en la
[página de BonusJZ](https://bonusjz.itch.io/ghostsn-demons).

Un proyecto de **[segasaturno.com](https://www.segasaturno.com)**, la comunidad en español de videojuegos
retro con más de 20 años online y un cariño especial por SEGA y sus viejas máquinas.

> **Beta — se buscan betatesters.** El juego, según creemos, funciona de principio a fin, pero todavía no
> se ha probado a fondo en una Dreamcast real. Si lo juegas, abre una *issue* contando lo que hayas
> encontrado (consola o emulador, cómo lo cargaste y qué pasó).

### Crea tu disco

1. Descarga `Ghosts'nDemons.zip` (la versión normal y gratuita, 66 MB) de [la página de su autor](https://bonusjz.itch.io/ghostsn-demons). No lo descomprimas.
2. Abre el **[generador de discos](https://segasaturno-hash.github.io/ghostsndemons-dreamcast/)**, elige el
   ZIP y marca **CDI** (para grabar en CD-R) o **GDI** (GDEMU, MODE, emuladores).
3. A jugar.

Todo se hace en tu navegador, en tu ordenador. No se sube nada a internet. Tarda unos tres minutos y
necesita más o menos 1 GB de memoria libre, así que mejor en un ordenador que en un móvil. El port se ha
hecho y probado con la versión 1.8.0 del juego.

### Controles

| Botón | Acción |
|---|---|
| Cruceta / stick analógico | Mover (abajo: agacharse; arriba/abajo: mirar alrededor) |
| X | Atacar (con arriba: espada) |
| A | Saltar (otra vez en el aire: doble salto) |
| B | Esquivar |
| Y | Gesto (mantenlo con una dirección en la pantalla de carga para elegir el arma inicial) |
| Gatillo L | Mostrar / ocultar el marcador y las líneas |
| Gatillo R | Disparo básico |
| Start | Pausa |
| A+B+X+Y+Start | Reinicio suave (vuelve al menú de la consola) |

Lo importante está en los botones frontales, así que también sirve un arcade stick. Los botones se pueden
cambiar en Options > Control options; con una tarjeta de memoria en el mando A se guardan las opciones, las
puntuaciones y el desbloqueo de la dificultad PRO (5 bloques). Las pantallas «How to play» del juego explican
los movimientos.

### El problema: 205 MB para una consola de 16 MB

| | PC | Dreamcast |
|---|---|---|
| Memoria principal | el juego usa unos 205 MB | 16 MB |
| Memoria de vídeo | la que haga falta | 8 MB |
| Memoria de sonido | mezcla el procesador | 2 MB |
| Procesador | cualquiera moderno | SH-4 a 200 MHz |

El juego son 4.849 ficheros: 380 modelos de personajes y objetos, cada uno con sus sprites, sus sonidos y
sus programas de script, y siete mundos con fondos enormes. OpenBOR lo carga casi todo al arrancar,
descodifica los gráficos en memoria y dibuja cada imagen por software.

Había un segundo problema. El juego se hizo en 2009 para **OpenBOR 3.0 build 2397**, y el código fuente
de esa versión ya no existe en ningún sitio: los repositorios oficiales están vacíos antes de la 3020.
Las versiones posteriores se comportan distinto y rompen el juego. Lo más cercano que sobrevive es una
2509 conservada dentro de un viejo port para Dingux.

### Qué se hizo

**Resultado: el juego entero en un disco, con los datos originales convertidos automáticamente desde la
copia de cada usuario. El objetivo son 59-60 imágenes por segundo en casi todo momento de todas las
fases.**

#### 1. Un motor que pudiera con él

- **Base:** [OpenBOR 4111 para Dreamcast](https://github.com/sega-dreamcast/openbor), de SiZiOUS, la
  última versión oficial para la consola, sobre KallistiOS. Primero se probó la 2509 en la consola: se
  quedaba sin memoria en el modelo 38 de 380. Con la 4111 llegaba al 87. Ninguna alcanzaba el título.
- **Que se comporte como la 2397.** Las diferencias se encontraron jugando el original en PC al lado del
  port, fase a fase: órdenes de script que cambiaron de nombre, el ciclo de colores de los fondos, cómo se
  apoyan los personajes en paredes y lápidas, fondos que dan la vuelta, las barras de carga, los botones.

#### 2. Memoria: lo que pesaba eran los scripts

Medido en una compilación de pruebas para PC, los sprites eran solo 3-8 MB. El grueso eran los
**programas de script**:

| Cambio | Memoria al arrancar |
|---|---|
| Tal cual: una biblioteca de script de 57 KB compilada de nuevo para cada uno de 90 modelos | 101,7 MB |
| Esa biblioteca compilada una vez y compartida | 43,7 MB |
| Scripts que son el mismo fichero, compartidos entre modelos | 38,7 MB |
| Modelos cargados al empezar su fase y no al arrancar | 9,8 MB |

Después, ya en la consola:

- **Los modelos se liberan al acabar la fase.** El motor original no los suelta nunca.
- **Los scripts compilados se compactan** en bloques, cada instrucción se recorta a 24 bytes, y el
  analizador de scripts se descarta de la memoria cuando todo está compilado.
- **La tabla de entidades crece de 50 en 50** en vez de reservar 150 de golpe (840 KB).
- **El jefe final** (2,3 MB él solo) no cabía después de jugar toda la partida. Hubo que bajar lo que
  queda fijo entre fases de 7,9 a 7,1 MB para que entrara.

#### 3. Gráficos: del software al PowerVR

OpenBOR pinta la pantalla por software y la sube como una sola imagen. Aquí dibuja el chip gráfico de la
consola:

- **Sprites convertidos de antemano.** El generador pasa los gráficos del juego a texturas con paleta (4 u
  8 bits por punto) y hace **un paquete por fase, 33 en total**, con solo lo que esa fase usa. La consola
  carga el paquete directamente en la memoria de vídeo, sin descodificar nada.
- **Paletas como las usa el juego.** Los cambios de color (armadura, golpes, jefes) solo reescriben una
  paleta.
- **Fondos a mitad de tamaño.** Todos los fondos grandes del juego son pixel art 2x2 exacto, así que se
  guardan a mitad de ancho y alto y se dibujan al doble: un cuarto de la memoria de vídeo y el mismo
  resultado punto por punto.
- **Menos trabajo por imagen.** Mandar los polígonos al chip costaba 5,8 ms por imagen; ahora cuesta
  1,0 ms. Las baldosas opacas van a la lista barata, las capas pequeñas repetidas se juntan al cargar y
  las capas tapadas por otras no se dibujan.
- **Sprites gigantes.** Los créditos finales son un solo sprite de 1.396 puntos de alto, más de lo que
  admite una textura. Troceado en tiras, esa escena pasó de 25 a 59,6 imágenes por segundo.

#### 4. Velocidad: 200 pasos de lógica por segundo

OpenBOR ejecuta la lógica del juego 200 veces por segundo. Si un paso tarda más de 5 ms, el juego se
retrasa y ya no se recupera.

- La fase 2 tiene 80 plataformas, cada una con un script en cada paso. Ahora las lleva el motor
  directamente, con el mismo resultado, y descansan mientras nada las toca.
- Cascadas, escaleras, arpías y rocas solo ejecutan su script cuando hacen algo. Las entidades lejos de
  la pantalla duermen.
- Las colisiones con plataformas se ordenan por posición en vez de comprobarlas todas.
- Todo el motor se compila con optimización en el enlazado: 20-25 % menos de procesador.

La tormenta de la fase 7, con 100 entidades en pantalla, pasó de 39 a 59,6 imágenes por segundo; el tramo
más cargado de la fase 4, con 130, de 47 a 58-59.

#### 5. Sonido y disco

- **Efectos en el chip de sonido.** Se convierten a ADPCM, se guardan en la memoria de sonido y los
  reproduce la AICA sin gastar procesador. Los largos van por flujo.
- **La música** la lee por adelantado un hilo aparte, y ya no se entrecorta cuando el lector está ocupado.
- **Los ficheros de cada modelo van juntos en el disco**, para leerlos de una vez. En CD-R el juego se
  coloca hacia el borde exterior, donde el lector lee más rápido. La imagen está medida para un CD-R de
  74 minutos / 650 MB, así que cabe en cualquier CD-R, de 650 o de 700 MB.

#### 6. El generador de discos

La página de [`docs/`](docs) ejecuta en el navegador las mismas herramientas de conversión (Python con
Pyodide) y escribe ella misma el GDI o el CDI. El resultado es idéntico, byte a byte, al que sale con las
herramientas de línea de órdenes de [`gnd/tools`](gnd/tools).

### Problemas conocidos

- Pausas cortas (de medio segundo a un segundo) la primera vez que aparece un enemigo grande.
- Medido solo en emuladores. En una consola real se espera que vaya algo más lento.
- Solo vale la versión normal y gratuita del juego (1.8.0). La *Supporters Edition* no: es una versión
  distinta y más pesada, que necesitaría su propio trabajo de optimización. Quizá la miremos en el futuro,
  para quien la tenga.

### Historial de cambios

El generador siempre monta el disco con el motor más reciente: para tener estos arreglos basta con volver a
crear el disco.

**26 de diciembre de 2026**

- Corregido: el juego se quedaba en negro al terminar la partida (tras perder la última vida).
- Corregido: un error de memoria al acabar una fase que podía dar cuelgues aleatorios en mapas y menús.
- Nuevo: reinicio suave con A+B+X+Y+Start, que sale al menú de la consola.
- Nuevo: guardado en la VMU (5 bloques, primera tarjeta del mando A): opciones, puntuaciones y el desbloqueo
  de la dificultad KING (PRO), que antes no se desbloqueaba nunca en Dreamcast.
- Nuevo: vibración del Jump Pack al recibir un golpe y al morir (fuerza aún sin ajustar en consola real).
- Corregido: equilibrio del sonido. Los efectos sonaban demasiado fuertes respecto a la música (unos 18 dB
  más que en PC) y distorsionaban al coincidir varios; la proporción música/efectos es ahora la de PC.
- Nuevos controles de fábrica: X atacar, A saltar, B esquivar, Y gesto, gatillo L marcador/líneas, gatillo R
  disparo básico, Start pausa. Lo importante queda en los botones frontales, así que sirve también con un
  arcade stick. Antes el ataque principal del juego estaba en el gatillo R. Se pueden seguir cambiando en
  Opciones; los botones guardados con el reparto anterior se restablecen una vez.
- Quitada del menú de sonido la opción de frecuencia y bits, que en Dreamcast no tenía efecto (la mezcla va
  siempre a 22 050 Hz).

**23 de diciembre de 2026**

- Corregido: en la presentación, Arthur se quedaba sentado cuando secuestran a la princesa.
- La música de cada fase empieza al acabar la carga, no durante ella.
- La imagen CDI cabe ahora en cualquier CD-R, de 650 o de 700 MB.

### Estructura

```
engine/            OpenBOR 4111 con los cambios para Dreamcast y para Ghosts'n Demons
  dc/              vídeo (PowerVR), sprites y capas nativos, sonido, disco
docs/              el generador de discos (GitHub Pages)
gnd/tools/         herramientas de conversión: gnd2dc.py (todo el proceso), mkdisc.py (GDI / CDI)...
gnd/parches/       parches aplicados al motor durante el port
gnd/scripts-prueba scripts de compilación y de prueba
```

Para compilar hace falta KallistiOS 2.2: `source ~/dc/kos/environ.sh; cd engine; make BUILD_DC=1 DC_RELEASE=1`.
El readme original de OpenBOR está en [README-OpenBOR.md](README-OpenBOR.md).

### Aviso

Este es un proyecto de aficionados, hecho por hobby en nuestro tiempo libre, por cariño a la Dreamcast y a
esta saga. Es gratuito, no genera ningún ingreso y no se venderá nunca. No contiene datos del juego ni
material de Capcom: cada usuario crea el disco a partir de su propia copia del fan game gratuito de
BonusJZ.

*Ghosts'n Goblins*, *Ghouls'n Ghosts*, *Makaimura*, Arthur y todos los nombres y personajes relacionados
son marcas y propiedad de **Capcom Co., Ltd.** Este proyecto no está afiliado a Capcom, SEGA, BonusJZ,
Senile Team ni el equipo de OpenBOR, ni cuenta con su aprobación ni tiene relación alguna con ellos. Esos
nombres se usan solo para decir de qué trata el proyecto.

Esto es **homebrew**: software no oficial hecho por aficionados para una consola que ya no se vende. No
tiene licencia, aprobación ni soporte de SEGA. *SEGA* y *Dreamcast* son marcas de SEGA Corporation. Está
hecho con herramientas libres (KallistiOS), sin el kit de desarrollo oficial de SEGA.

Se ofrece tal cual, sin garantía de ningún tipo. Úsalo bajo tu responsabilidad.

### Créditos y licencia

- **Ghosts'n Demons:** BonusJZ. Todo el mérito del juego es suyo.
- **OpenBOR:** Senile Team y el equipo de OpenBOR.
- **OpenBOR para Dreamcast:** SiZiOUS.
- **KallistiOS:** sus autores y colaboradores.
- **Este port:** Alfonso M. González "Ryo Suzuki" ([SEGASaturno](https://www.segasaturno.com)), con la
  ayuda de Claude (la IA de Anthropic) como asistente de programación.

Proyecto de aficionados, sin ánimo de lucro, hecho por hobby. Es gratuito y **no se puede vender**, ni
tampoco los discos hechos con él. OpenBOR conserva su propia licencia ([LICENSE](LICENSE)); lo que hemos
escrito nosotros va con una licencia gratuita no comercial ([LICENSE-PORT](LICENSE-PORT.md)). Todos los
detalles en [NOTICE.md](NOTICE.md).
