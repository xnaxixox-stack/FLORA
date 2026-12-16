# Versiones de FLORA

Desde la 0.3.0, cada versión tiene una etiqueta en git (`v0.3.0`) y una página en **Releases** del repo con su
archivo `flora-v0.3.0.fwsc` listo para instalar. La 0.1.0 (commit `c5a96d8`) y la 0.2.0 (`cf116b7`) quedan
anotadas aquí. El número sale en la pantalla al encender y en la página GLOBAL (botón GLO).

Cómo se numera (MAYOR.MENOR.PARCHE):
- **PARCHE** (0.3.0 → 0.3.1): arreglos, nada cambia de uso.
- **MENOR** (0.3 → 0.4): funciones nuevas o cambios en cómo se usa.
- **MAYOR** (0.x → 1.0): cuando FLORA esté probada a fondo en el aparato.

Los sonidos y ajustes guardados se conservan al pasar de una versión a otra.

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
