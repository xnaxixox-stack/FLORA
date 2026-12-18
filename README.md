# FLORA: una máquina de acordes para el M-VAVE FM-1

FLORA es un firmware alternativo para el **M-VAVE FM-1** que lo convierte en un instrumento de acordes,
inspirado en el flujo de trabajo de la Orchid (el sintetizador de acordes de Telepathic Instruments, la empresa de Kevin Parker).
Con la mano izquierda eliges el **tipo de acorde** y con la derecha la **fundamental**. FLORA arma el acorde,
lo enlaza suavemente con el anterior (voice leading), le pone un bajo debajo y lo toca como pad, rasgueado, arpegio o
patrón rítmico.

Es un proyecto propio e independiente: no usa código, sonidos ni marca de la Orchid.

Está construido sobre [fm1-base](https://github.com/charlesvestal/fm1-base) (MPL-2.0), la plataforma abierta de la
comunidad para firmwares del FM-1 (pantalla, teclas, LEDs, audio, MIDI, guardado, instalador).

## Cómo se toca

```
 F3   F#3  G3   G#3  A3   A#3  B3   C4  │ C#4 ........................ G5
 DIM  MIN  MAJ  SUS  6    m7   M7   9   │ fundamentales (19 teclas)
 └──── tipo ──────┘  └── extensiones ─┘ │
```

* Mantén pulsados uno o más **botones de acorde** (las 8 teclas graves, que brillan más que las demás) y toca una
  **fundamental**.
  También funciona al revés: primero la fundamental y luego los botones; el acorde cambia en el momento.
* Sin botón de tipo suena **mayor**. **MAJ + MIN** a la vez da **aumentado**.
* Las extensiones se combinan: `MIN + m7 + 9` = **m9**, `MAJ + M7 + 9` = **maj9**, `DIM + m7` = **m7b5**,
  `DIM + 6` = **dim7**, `6 + 9` = **6/9**, `SUS + m7` = **7sus4**.
* **Modo tonalidad (KEY)**: con una tonalidad elegida y sin botón de tipo, cada fundamental toca el acorde
  diatónico de esa tonalidad (en Do: C, Dm, Em, F, G, Am, Bdim). Además, m7 o M7 añaden la séptima diatónica
  (Cmaj7, Dm7, G7, Bm7b5...). Un botón de tipo pulsado siempre manda sobre la tonalidad.
* Si sueltas los botones de acorde un instante antes que la fundamental, el acorde no cambia: FLORA espera 60 ms
  antes de aplicar lo que sueltas.
* El **MIDI de entrada** (USB o TRS) funciona igual: las notas F3 a C4 son botones de acorde y el resto son
  fundamentales. Así puedes tocarlo desde un teclado externo. El canal y el puerto se eligen en **SETUP: MIDI**.
  Con **IN KEYS: ROOTS** todas las notas que llegan son fundamentales (cada tecla del teclado externo toca un
  acorde, también F3 a C4). La página MIDI muestra el último mensaje que llegó (puerto, canal, nota) y por qué
  se ignoró si no sonó (otro puerto, otro canal, no es una nota, o es un botón de acorde). Ojo: FLORA llama
  C4 a la nota 60, que en Ableton se llama C3, así que F3 a C4 aquí es F2 a C3 en Ableton. En la barra se enciende un punto verde «MIDI» cuando llega algo.
* Para conectar otro sintetizador (por ejemplo un MicroFreak): su **MIDI OUT** va a la entrada **TRS** del FM-1.
  Si el otro equipo tiene salida TRS de 3,5 mm, el cable debe ser del mismo tipo (A o B) que el FM-1 espera; si
  tiene DIN de 5 pines, hace falta un adaptador DIN → TRS del tipo correcto. Por USB no funciona aparato con
  aparato: los dos son dispositivos USB y ninguno es host.

### Luces de las teclas

Los LED de las teclas del FM-1 son de **un solo color**, así que FLORA distingue las teclas por **brillo**: las 8
teclas de acorde a media luz (más brillantes) y las de fundamental tenues; la tecla que pulsas, encendida del todo.
Se cambia en **SETUP: PANEL** (HOME): CHORD KEYS (OFF, LOW, HIGH), NOTE KEYS (OFF, solo los C, las notas de la escala
de la tonalidad, o todas) y DIM LIGHTS (cuánto brilla lo tenue, 1 a 8).

### Botones

Los botones de página funcionan todos igual: **un toque entra** en la página (su LED queda encendido, la pantalla
muestra sus parámetros y K1 a K4 pasan a editarlos); **más toques del mismo botón pasan a sus otras páginas** y al
final vuelven a PLAY; **HOME vuelve a PLAY** desde cualquiera. No hay que mantener nada apretado. Los botones de
algo activo (arpegio o hold, metrónomo, bajo, MIDI out, cambios sin guardar) quedan a media luz.

| Botón | 1 toque | 2 toques | 3 toques | 4 toques | 5 toques | luego |
| --- | --- | --- | --- | --- | --- | --- |
| **FX** | FX (mezcla) | CHORUS | DELAY | REVERB | BASS | PLAY |
| **ENV** | ENV (amplitud) | FILTER ENV | PLAY | | | |
| **LFO** | LFO | LFO SHAPE | LFO MOD | PLAY | | |
| **EDIT** | EDIT (filtro) | OSC | PLAY | | | |
| **ARP** | ARP | ARP 2 | PLAY | | | |
| **SEL** | KEY | SCALE | PLAY | | | |
| **HOME** (en PLAY) | SETUP: MIDI | CLOCK | PANEL | SYSTEM | PLAY | |

| Botón | Página | K1 | K2 | K3 | K4 |
| --- | --- | --- | --- | --- | --- |
| (ninguno) | **PLAY** | TEMPO | RATE | TONE | SPACE |
| **FX** | FX | CHORUS | DELAY | REVERB | BASS (nivel) |
| **ENV** | ENV | ATTACK | DECAY | SUSTAIN | RELEASE |
| **LFO** | LFO | VIBRATO | WOBBLE | LFO RATE | LEVEL |
| **EDIT** | EDIT | CUTOFF | RESO | ENV AMT | COLOUR |
| **ARP** | ARP | MODE: CHORD, STRUM, ARP UP, ARP DOWN, ARP U/D, ARP RND, PATTERN | RATE | GATE: largo de las notas (AUTO o 1 a 127) | HOLD: el acorde sigue al soltar |
| **SEQ** | SEQ | TEMPO | SWING | LENGTH del loop: FREE, 1, 2, 4, 8 compases | CLICK: metrónomo (0 apagado) |
| **SEL** | KEY | KEY: OFF, C … B | VOICING | BASS: OFF, ROOT, PULSE | BASS LVL |
| **GLO** | GLOBAL | MIDI OUT | MIDI CH (los acordes; el bajo sale por el siguiente) | TONE | SPACE |
| **SAVE** | SAVE | SOUND | | | RESET: girar hasta el final devuelve el sonido a fábrica |

Las páginas de los toques siguientes:

| Página | K1 | K2 | K3 | K4 |
| --- | --- | --- | --- | --- |
| **FILTER ENV** (ENV ×2) | F.ATTACK | F.DECAY | F.SUSTAIN | F.RELEASE: la envolvente propia del filtro (motor VA); ENV AMT en EDIT dice cuánto mueve |
| **LFO SHAPE** (LFO ×2) | SHAPE: SINE, TRIANGLE, SAW UP, SAW DOWN, SQUARE, S&H, SMOOTH (aleatorio suave) | SYNC: FREE (usa LFO RATE) o al tempo: 4, 2, 1 compás, 1/2, 1/4, 1/4T, 1/8, 1/8T, 1/16 | FADE: entra de a poco en cada nota (0 a 3 s) | RETRIG: vuelve a empezar en cada acorde |
| **LFO MOD** (LFO ×3) | TREMOLO: volumen | PAN: las voces van de lado a lado | TIMBRE: ancho de pulso o desafinación (VA), índice (FM), ladrido (REED), drawbars (ORGAN) | DRIFT: cada voz se desafina sola, lenta, como un sinte analógico |
| **OSC** (EDIT ×2) | ENGINE: VA, FM, REED, ORGAN | WAVE: la onda o el ratio FM | SUB: cuadrada una octava abajo | NOISE: ruido |
| **ARP 2** (ARP ×2) | RANGE: 1 a 4 octavas | ACCENT: tiempos fuertes más fuertes | HUMANIZE: velocidad al azar | STRUM: UP, DOWN, ALT (rasgueo hacia arriba, abajo o alternado) |
| **SCALE** (SEL ×2) | MODE: MAJOR, DORIAN, PHRYGIAN, LYDIAN, MIXOLYDIAN, MINOR, LOCRIAN (la tonalidad de KEY es la tónica) | AUTO 7TH: los acordes de la tonalidad con séptima | BASS OCT: −1, 0, +1 | TRANSP: −12 a +12 |

Con un modo, la tonalidad usa sus acordes: A MINOR da Am, Bdim, C, Dm, Em, F, G; D DORIAN da Dm, Em, F, G, Am,
Bdim, C. Las luces de NOTE KEYS en SCALE marcan esas notas.

### SETUP: los ajustes del FM-1 (HOME en PLAY)

HOME en PLAY abre los ajustes del aparato; cada toque de HOME pasa al siguiente y después vuelve a PLAY. **HOME
mantenido 1 segundo apaga todas las notas** (pánico), en cualquier página. Se guardan con SAVE, junto a todo lo
demás.

| Página | K1 | K2 | K3 | K4 |
| --- | --- | --- | --- | --- |
| **MIDI** | IN CHANNEL: ANY o 1 a 16 | IN PORT: ANY, USB, JACK (TRS) | IN KEYS: SPLIT (F3 a C4 botones de acorde) o ROOTS (todas fundamentales) | OUT CHANNEL: OFF o 1 a 16 (el bajo sale por el siguiente) |
| **CLOCK** | TEMPO FROM: OWN (el propio), USB, JACK o ANY (MIDI clock de entrada) | CLOCK OUT: MIDI clock por USB (24 por negra) | START / STOP: con el clock; de salida, el PLAY del loop manda Start y Stop; de entrada, Start reinicia el loop y el arpegio desde el principio, Stop lo para, Continue lo sigue | TEMPO |
| **PANEL** | SCREEN: brillo de la pantalla, 50 % a 100 % | CHORD KEYS: luz de las teclas de acorde, OFF, LOW, HIGH | NOTE KEYS: luz de las fundamentales, OFF, C, SCALE, ALL | DIM LIGHTS: brillo de lo tenue, 1 a 8 |
| **SYSTEM** | TRANSPOSE: −12 a +12 semitonos | TUNE: −50 a +50 cents | THRU: lo que entra por el jack sale por USB | RESET ALL: girar hasta el final vuelve todo a fábrica (SAVE lo guarda) |

Con un clock de entrada, la barra de arriba dice **EXT** y el tempo que llega; si el clock se detiene más de un
segundo, FLORA vuelve a su propio tempo. El clock de entrada sigue el tempo (promedio de los ticks) y se alinea en
cada Start; no corrige la fase dentro del compás.

En la página **SAVE**, la lista (de 8 en 8) marca con un punto los sonidos que editaste. **SAVE otra vez guarda todo** (los
ajustes y los 8 sonidos) y vuelve a PLAY; HOME sale sin guardar.

Botones directos:

| Botón | Qué hace |
| --- | --- |
| **REC** | Looper: arma la grabación, que empieza con el primer acorde. Otro REC cierra el loop (redondeado a tiempos) y lo reproduce; con un LENGTH fijo se cierra solo. **REC mantenido 1 s**: borra el loop |
| **PLAY** | Para o reanuda el loop |
| **HOME** | En una página: vuelve a PLAY. En PLAY: los ajustes del FM-1 (SETUP). **Mantenido 1 s**: apaga todas las notas (pánico) |
| **OCT− / OCT+** | Registro de los acordes (±2 octavas) |

### Encoders

| Encoder | Qué hace |
| --- | --- |
| **SELECT** | Tonalidad: OFF, C … B (atajo; también en KEY) |
| **ALGO** | Voicing: CLOSE, OPEN, DROP 2, SPREAD (atajo). En EDIT y OSC: forma de onda / ratio FM |
| **PRESET** | Sonido (24) |
| **K1 … K4** | Lo de la página (tabla de arriba) |
| **MASTER** | Volumen |

Al girar rápido, los encoders avanzan de 4 en 4 (las listas, como MODE o KEY, de una en una).

### Sonidos

24 sonidos (PRESET). Cada uno trae su propio chorus, delay y reverb con su tipo, que se pueden cambiar (ver
**Efectos**).

| # | Nombre | Motor | Efectos |
| --- | --- | --- | --- |
| 1 | DREAM PAD | Analógico virtual: 2 sierras desafinadas, filtro de 12 dB, ataque lento | Classic, ping-pong, hall |
| 2 | E.PIANO | FM de 2 operadores con el "golpe" de la púa | Classic, ping-pong, hall |
| 3 | REED KEYS | Piano de lengüetas: seno saturado con "ladrido" y trémolo | Classic, ping-pong, hall |
| 4 | POLY SYNTH | Sierra y cuadrada con envolvente de filtro | Classic, ping-pong, hall |
| 5 | GLASS | Campana FM (ratio 1:3.5) | Shimmer |
| 6 | ORGAN | Drawbars aditivos y trémolo | Rotary |
| 7 | STRINGS | Ensemble de sierras lento y abierto | Ensemble, hall |
| 8 | PLUCK | Cuadradas con filtro corto | Ping-pong |
| 9 | SUNSET PAD | Pad de sierras ancho y lento | Ensemble, tape, cloud |
| 10 | TAPE KEYS | E.piano con vibrato de cinta | Tape, room |
| 11 | LOFI PIANO | Piano FM apagado | Lofi, room oscuro |
| 12 | WURLY | Lengüetas con mucho ladrido y trémolo | Hifi, room |
| 13 | STRING MACH | Máquina de cuerdas de los 70 | Ensemble fuerte, hall |
| 14 | BRASS | Metales de sintetizador, ataque con filtro | Hall |
| 15 | CHOIR | Coro de cuadradas con vibrato | Ensemble, plate |
| 16 | BELLS | Campanas FM largas | Hifi 1/4., shimmer |
| 17 | MARIMBA | Mazo FM corto | Room |
| 18 | GOSPEL | Órgano con un drawbar más | Rotary rápido, hall |
| 19 | CHURCH | Órgano lento | Cloud largo |
| 20 | DUB STAB | Acorde corto con filtro resonante | Tape 1/4 con mucha realimentación |
| 21 | REVERSO | Pad con delay al revés | Reverse 1/2, hall |
| 22 | SHIMMER | Pad brillante | Ensemble, shimmer |
| 23 | JET PAD | Pad con flanger lento | Flanger |
| 24 | CHIPTUNE | Cuadrada sin filtro | Lofi 1/8 |

### Efectos

**FX** entra en la mezcla (cuánto de cada efecto). **FX otra vez** recorre los efectos uno por uno:
CHORUS → DELAY → REVERB → BASS → y vuelve a PLAY. HOME sale en cualquier momento. Los puntos arriba a la derecha
dicen dónde estás. En cada efecto, **K1 es el tipo** y K2 la cantidad:

| Efecto | K1 TYPE | K2 | K3 | K4 |
| --- | --- | --- | --- | --- |
| **CHORUS** | CLASSIC (dos voces), ENSEMBLE (tres, tipo máquina de cuerdas), FLANGER (barrido con realimentación), ROTARY (altavoz giratorio) | MIX | RATE (0.05 a 6.4 Hz) | DEPTH |
| **DELAY** | PING-PONG (de lado a lado), TAPE (cinta: vaivén y saturación), LOFI (11 kHz y pocos bits), HIFI (limpio), REVERSE (los ecos al revés) | MIX | TIME: 1/16, 1/8T, 1/8, 1/8., 1/4T, 1/4, 1/4., 1/2 (al tempo) | FEEDBACK |
| **REVERB** | HALL, ROOM (corta), PLATE (brillante y densa), CLOUD (larga y oscura), SHIMMER (la cola sube una octava) | MIX | DECAY | TONE (oscuro a brillante) |
| **BASS** | ROUND, SUB (seno), SAW (ácido, con resonancia), SQUARE, FM, PLUCK (corto) | LEVEL | PLAY: OFF, ROOT, PULSE | TONE (filtro) |

Los tipos de chorus, delay y reverb son de cada sonido y se guardan con él; el bajo es uno para todos. El bajo va
de E1 a D#2. Hasta 10 voces de polifonía más el bajo.

### Pantalla

Al encender, una flor vectorial se abre con FLORA y la versión debajo (unos 2 segundos; cualquier tecla la salta).

Fondo negro, gráficos vectoriales y un color por perilla: **K1 azul, K2 verde, K3 blanco, K4 naranja**. Cada
gráfico usa el color de la perilla que lo mueve, y abajo hay cuatro diales con esos colores, el valor y su nombre.
Arriba, la página actual, el tempo, HOLD, el estado del loop y el nombre del sonido.

| Página | Qué se ve |
| --- | --- |
| **PLAY** | El **nombre del acorde** en grande (Am7, Cmaj9, Bm7b5…), sus notas y el bajo; el **teclado del FM-1**: las 8 teclas de acorde como botones de color que se encienden mientras las pulsas, y las teclas de fundamental, que se encienden al pulsarlas (las notas del acorde, un punto en su tecla); modo, tonalidad, voicing, octava, los pasos del arpegio y la barra del loop |
| **FX** | Onda del chorus, ecos del delay que decaen, anillos de la reverb y la barra del bajo |
| **ENV** | La envolvente ADSR dibujada, cada tramo del color de su perilla |
| **LFO** | El vibrato y el wobble animados, un punto que corre a la velocidad del LFO y el nivel |
| **EDIT** | La curva del filtro con el cutoff, el pico de resonancia, la flecha del env amount y la forma del oscilador |
| **ARP** | El modo y el rate, y cómo suena el acorde en 16 pasos (piano roll), con el gate y el swing |
| **SEQ** | El tempo, el metrónomo marcando los tiempos, el swing en corcheas y los compases del loop |
| **KEY** | La tonalidad y sus 7 acordes (I ii iii IV V vi vii), el voicing en un pentagrama y el bajo |
| **GLOBAL** | MIDI out y su canal, el tono y el espacio, y la versión de FLORA |
| **SAVE** | Los 8 sonidos, cuáles editaste, y la barra de RESET |
| **FILTER ENV** | La envolvente del filtro, como ENV |
| **LFO SHAPE** | Dos ciclos de la forma, la rampa del FADE, el SYNC y el LFO en vivo a la derecha |
| **LFO MOD** | Cuatro pistas (trémolo, pan, timbre, drift) con un punto que se mueve con el LFO |
| **OSC** | El motor y la onda dibujada, el SUB debajo y el ruido como polvo |
| **ARP 2** | Las notas del arpegio por octava, los acentos en verde y el sentido del rasgueo |
| **SCALE** | La tonalidad y el modo sobre una octava de teclas: la tónica en amarillo, la escala en azul |
| **MIDI, CLOCK, PANEL, SYSTEM** | Cuatro filas: el ajuste y su valor en grande |

Es un diseño propio, inspirado en la claridad de las pantallas de sintes como el OP-1; no usa nada de Teenage
Engineering.

## Archivos

| Archivo | Qué es |
| --- | --- |
| `app/flora_engine.c/.h` | El motor: teoría de acordes, voice leading, modos de interpretación, looper, sintetizador, bajo y efectos. C99 puro, solo `float` y sin llamadas a la plataforma |
| `app/app.c/.h` | La capa del FM-1: teclas, botones, encoders, pantalla, LEDs, MIDI y guardado (API `plat.h` de fm1-base) |
| `app/fm1.toml` | Configuración de compilación de fm1-base |
| `app/words.tsv` | Palabras para el lector de pantalla |
| `app/tests/basic.txt` | Script para el simulador de fm1-base |
| `app/host_test/` | Pruebas propias que se ejecutan en un ordenador sin fm1-base (ver abajo) |
| `base/` | fm1-base, como submódulo fijado a un commit |
| `build.sh`, `tests/run_tests.sh` | Compilar y probar |
| `.github/workflows/build.yml` | Compilación del `.fwsc` en GitHub Actions, y las releases de cada versión |
| `CHANGELOG.md` | Las versiones y qué cambió en cada una |
| `app/docs/flora_demo.wav` | Demo renderizada: la progresión Fmaj7 – Em7 – Dm9 – Cmaj9 en los 8 sonidos y modos, y después el looper |

## Versiones

Cada versión publicada está en **Releases** (columna derecha del repo en GitHub), con su archivo listo para
instalar: `flora-v0.3.0.fwsc`. Qué cambió en cada una está en [CHANGELOG.md](CHANGELOG.md). Para saber qué versión
tiene tu FM-1, mira la pantalla al encender o las páginas GLOBAL (botón GLO) y SYSTEM (HOME). Para volver a una versión anterior,
instala el `.fwsc` de esa versión.

Para publicar una versión nueva: subir el número en `app/app.h` (`FLORA_VERSION`), añadirla arriba en
`CHANGELOG.md` y subirlo a `main`. GitHub Actions compila, crea la etiqueta (`v0.4.0`) y la release con su `.fwsc`.
Un push que no cambia el número no toca la release ya publicada.

## Compilar e instalar

### La forma fácil: GitHub Actions

Cada push a `main` ejecuta el workflow **Build firmware** (`.github/workflows/build.yml`). Usa el toolchain de JieLi
fijado por fm1-base, compila el paquete, pasa las pruebas y deja el resultado en **Actions → Build firmware →
Artifacts → `flora-firmware`**: `flora.fwsc` (lo que se instala), `flora.bin`, `firmware.json` y las capturas y el
audio del simulador. También se puede lanzar a mano con *Run workflow*.

### En tu ordenador (Linux x86-64; en macOS, fm1-base usa Docker o podman)

```bash
git clone --recursive https://github.com/xnaxixox-stack/FLORA
```

```bash
cd FLORA/base && tools/setup_toolchain.sh --only jieli,ac79-sdk,node && uv sync --frozen && cd ..
```

```bash
./build.sh
```

Esto genera `app/build/flora.fwsc`. Para probarlo antes en el simulador de fm1-base:

```bash
./build.sh --host && app/build/host/flora_host app/tests/basic.txt app/build/host
```

Para instalarlo en el FM-1, conectado por USB:

```bash
python3 base/tools/fm1_install.py app/build/flora.fwsc
```

También puedes usar M-Flasher o el instalador web de fm1-base.

### Antes de instalar (importante)

* Haz una **copia de seguridad** y ten a mano el firmware oficial `FM-1.fwsc` y el actualizador M-UPGRADE de
  M-VAVE para volver atrás.
* La comunidad recomienda volver al firmware oficial antes de pasar de un firmware alternativo a otro, o usar
  [TransitFM1](https://quixotic7.github.io/TransitFM1/).
* Los FM-1 más nuevos tienen el chip de flash **UC25HQ80 (`0xB36014`)**, que a algunos firmwares les da problemas.
  fm1-base contempla los dos chips, pero comprueba cuál tiene el tuyo.
* **FLORA no se ha probado en hardware real.** El motor y la lógica del panel están probados en un ordenador (abajo).
  La compilación para el chip, el consumo de CPU real y la pantalla deben comprobarse en el aparato.

## Pruebas en el ordenador

`app/host_test/` contiene pruebas que no dependen de fm1-base. Solo necesitan un compilador de C:

```bash
SKIP_SIM=1 sh tests/run_tests.sh
```

Sin `SKIP_SIM=1`, el script además compila FLORA en el simulador de fm1-base y ejecuta `app/tests/basic.txt`.

* `test_engine`: intervalos y nombres de 26 acordes (incluido el modo tonalidad), voice leading en una progresión de
  8 acordes (como mucho 5 semitonos de movimiento total), looper, hold, el retardo al soltar los botones, los
  efectos y el LFO al máximo en los 4 motores (sin NaN ni saturación), los modos de escala, AUTO 7TH, TRANSPOSE,
  BASS OCT, el tempo externo con Start y Stop, y escribe `flora_demo.wav`.
* `test_app`: compila `app.c` contra una plataforma simulada y comprueba las teclas (Am a Am7), el modo tonalidad,
  ARP, HOLD, la octava, todas las páginas y sus toques, el filtro de canal MIDI, IN KEYS: ROOTS, el monitor MIDI, el THRU, el clock de entrada (120
  BPM) y de salida (24 por negra), las luces de las teclas, el brillo de pantalla, el looper desde el panel, SAVE,
  la recuperación tras reiniciar y la carga de guardados de 0.1 a 0.5.

## Licencia

MPL-2.0, igual que fm1-base.
