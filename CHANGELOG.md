# Versiones de FLORA

Desde la 0.3.0, cada versión tiene una etiqueta en git (`v0.3.0`) y una página en **Releases** del repo con su
archivo `flora-v0.3.0.fwsc` listo para instalar. La 0.1.0 (commit `c5a96d8`) y la 0.2.0 (`cf116b7`) quedan
anotadas aquí. El número sale en la pantalla al encender y en la página GLOBAL (botón GLO).

Cómo se numera (MAYOR.MENOR.PARCHE):
- **PARCHE** (0.3.0 → 0.3.1): arreglos, nada cambia de uso.
- **MENOR** (0.3 → 0.4): funciones nuevas o cambios en cómo se usa.
- **MAYOR** (0.x → 1.0): cuando FLORA esté probada a fondo en el aparato.

Los sonidos y ajustes guardados se conservan al pasar de una versión a otra.

## [0.6.4] - 2026-12-18

- **Monitor MIDI**: cuando el último mensaje no es una nota (un pitch bend, un CC, la presión del MicroFreak),
  muestra cuántas notas han llegado desde que se encendió: NOT A NOTE. NOTES SO FAR: N. Si dice 0, no llegan
  notas (en Ableton: pista MIDI armada, MIDI To el FM-1, teclado de computador activado).

## [0.6.3] - 2026-12-18

- **Monitor MIDI**: si la nota que llega es un botón de acorde (F3 a C4 en modo SPLIT), lo dice: CHORD BUTTON
  (F3-C4): SEE IN KEYS. Sola no suena; hay que tocar además una fundamental o pasar IN KEYS a ROOTS.
- El monitor muestra también el número MIDI de la nota (60 = C4 en FLORA; Ableton y otros DAW la llaman C3).

## [0.6.2] - 2026-12-18

- **SETUP: MIDI, IN KEYS**: SPLIT (como antes: las notas F3 a C4 que llegan son botones de acorde y solas no
  suenan) o **ROOTS** (todas las notas son fundamentales y cada una toca un acorde), para tocar FLORA desde otro
  teclado o sintetizador sin que la octava de F3 a C4 quede muda.
- **Monitor MIDI** en la página MIDI: el último mensaje que entró (USB, BLUETOOTH o JACK, canal, nota o CC) y, si
  no sonó, por qué (otro puerto, otro canal, no es una nota). Antes de recibir nada dice NOTHING YET. Muestra
  CLOCK cuando llega reloj. En la barra, un punto verde «MIDI» se enciende con cada mensaje.
- **OUT CHANNEL** pasa a K4 de MIDI y **THRU** a K3 de SYSTEM (la versión sigue en GLOBAL y al encender).

## [0.6.1] - 2026-12-16

- **SETUP: PANEL**: el brillo de pantalla va de 50 % a 100 % (antes bajaba a 25 %). Por debajo de la mitad, el
  driver de la luz del FM-1 queda apagado entre pulsos casi el tiempo en que se traba, y en algunas unidades
  puede no volver a subir hasta apagar y encender. FLORA vuelve a aplicar el brillo guardado si el aparato lo pierde.
- **Las perillas al cambiar de sentido**: la aceleración (girar rápido avanza de 4 en 4) ya no se aplica al
  devolver la perilla; antes, un giro rápido hacia un lado seguido de uno hacia el otro podía multiplicar el
  regreso.
- **RESET ALL (SYSTEM) y RESET (SAVE)** necesitan 25 clics de K4, rápidos o lentos: un giro rápido ya no borra
  todo por accidente.

## [0.6.0] - 2026-12-16

- **Luces de las teclas**: los LED del FM-1 son de un solo color, así que las teclas de acorde se distinguen por
  brillo: a media luz (más fuertes) y las fundamentales tenues. Se ajusta en SETUP: PANEL.
- **HOME en PLAY abre los ajustes del FM-1** (SETUP), un toque por página, y vuelve a PLAY:
  - **MIDI**: canal de entrada (ANY o 1 a 16), puerto de entrada (ANY, USB, JACK), canal de salida (o OFF) y THRU
    del jack a USB.
  - **CLOCK**: tempo propio o MIDI clock de entrada (USB, JACK o ANY), MIDI clock de salida por USB y Start / Stop
    (de entrada y de salida, con el loop).
  - **PANEL**: brillo de la pantalla (25 % a 100 %), luz de las teclas de acorde y de las fundamentales (OFF, C,
    SCALE, ALL) y el brillo de lo tenue.
  - **SYSTEM**: transposición (±12), afinación (±50 cents), la versión y RESET ALL.
  - **HOME mantenido 1 s** es ahora el pánico (antes era HOME en PLAY).
- **Más páginas al tocar otra vez un botón**:
  - ENV → **FILTER ENV**: el filtro tiene su propia envolvente ADSR.
  - LFO → **LFO SHAPE** (7 formas, sync al tempo, fade, retrig) → **LFO MOD** (trémolo, paneo, timbre y drift).
  - EDIT → **OSC**: el motor del sonido, la onda, un **sub** una octava abajo y **ruido**.
  - ARP → **ARP 2**: rango de 1 a 4 octavas, acento, humanizar y el sentido del rasgueo.
  - SEL → **SCALE**: los modos (dórico, frigio, lidio, mixolidio, menor, locrio), acordes con séptima automática,
    la octava del bajo y transposición.
- Algunos sonidos aprovechan lo nuevo: DREAM PAD, STRINGS, SUNSET PAD, STRING MACH, BRASS y CHOIR con drift y fade;
  JET PAD y CHIPTUNE con el timbre al tempo; DUB STAB y POLY SYNTH con sub; WURLY con paneo.
- Los guardados de 0.1 a 0.5 se cargan y suenan igual: las funciones nuevas empiezan apagadas.

## [0.5.0] - 2026-12-16

- **Pantalla de inicio animada**: una flor vectorial que se abre, con los pétalos en los colores de las perillas,
  y debajo FLORA y la versión. Dura unos 2 segundos; cualquier tecla o botón la salta.
- **PLAY muestra el teclado del FM-1**: las 8 teclas de acorde como botones con su nombre y su color (DIM, MIN,
  MAJ, SUS, 6, m7, M7, 9), que se iluminan mientras las pulsas (también por MIDI), y las teclas de fundamental
  (C#4 a G5), que se iluminan al pulsarlas. Las notas del acorde llevan un punto en su tecla.

## [0.4.0] - 2026-12-16

- **24 sonidos** (antes 8): SUNSET PAD, TAPE KEYS, LOFI PIANO, WURLY, STRING MACH, BRASS, CHOIR, BELLS, MARIMBA,
  GOSPEL, CHURCH, DUB STAB, REVERSO, SHIMMER, JET PAD y CHIPTUNE.
- **Tipos de efecto**, de cada sonido:
  - Chorus: CLASSIC, ENSEMBLE, FLANGER, ROTARY; con RATE y DEPTH.
  - Delay: PING-PONG, TAPE, LOFI, HIFI, REVERSE; con TIME (1/16 a 1/2, al tempo) y FEEDBACK.
  - Reverb: HALL, ROOM, PLATE, CLOUD, SHIMMER; con DECAY y TONE.
  - Bajo: ROUND, SUB, SAW, SQUARE, FM, PLUCK; con TONE.
- **FX otra vez** recorre los efectos: mezcla → CHORUS → DELAY → REVERB → BASS → PLAY.
- SAVE muestra los sonidos de 8 en 8.
- Los guardados de 0.1 a 0.3 se cargan: tus 8 sonidos y ajustes se mantienen, y suenan igual que antes.

## [0.3.0] - 2026-12-16

- **ARP, SEQ, SEL, GLO y SAVE ahora son páginas**, como FX: un toque entra (el LED queda encendido), otro toque
  o HOME vuelve a PLAY. Cada una muestra sus parámetros y K1 a K4 los cambian:
  - **ARP**: modo, rate, **gate** (largo de las notas, nuevo) y hold. Dibuja cómo suena el acorde en 16 pasos.
  - **SEQ**: tempo, **swing** (nuevo), **largo del loop** (libre, 1, 2, 4 u 8 compases: el loop se cierra solo,
    nuevo) y **metrónomo** (nuevo).
  - **SEL (KEY)**: tonalidad y sus 7 acordes, voicing, modo y nivel del bajo.
  - **GLO (GLOBAL)**: MIDI out, **canal MIDI** (nuevo), tono y espacio, y la versión.
  - **SAVE**: los 8 sonidos con un punto en los que editaste. SAVE otra vez guarda; HOME sale sin guardar.
    Girar K4 hasta el final devuelve el sonido elegido al de fábrica.
- Los botones que están activos (arpegio, metrónomo, bajo, MIDI out, cambios sin guardar) quedan a media luz.
- La versión se ve al encender.

## [0.2.0] - 2026-12-16

- Pantalla nueva: fondo negro, gráficos vectoriales y un color por perilla (K1 azul, K2 verde, K3 blanco,
  K4 naranja).
- FX, ENV, LFO y EDIT se quedan con un toque; ya no hay que mantenerlos apretados. HOME vuelve a PLAY.

## [0.1.0] - 2026-12-16

- Primera versión: máquina de acordes con 8 botones de acorde, voice leading, bajo, rasgueo, arpegios, patrones,
  looper, 8 sonidos con chorus, delay y reverb, MIDI por USB.
