# Mortal Kompa en RetroPie (Raspberry Pi 2 / 3 / 4)

El mismo juego de `web/` (el de la app de Google TV), sin navegador: un programa
chico (`src/`) ejecuta ese JavaScript con QuickJS y dibuja con la placa de video de
la Raspberry (SDL2 + OpenGL ES 2). Aparece en **PORTS**.

## Instalar o actualizar (en la Raspberry, por SSH o con F4)

    curl -fsSL https://raw.githubusercontent.com/jsolaresc/mortal-kompa/retropie/retropie/install.sh | bash

Para cambiar solo el programa (1 MB) sin bajar todo de nuevo, la misma línea terminada en `| bash -s -- --programa`.
Funciona desde Raspbian Jessie (RetroPie 4.3, SDL 2.0.5). Si el juego se cae, `/dev/shm/runcommand.log` dice en qué paso.

Después, en EmulationStation: Start > Quit > Restart EmulationStation.
Sin internet: descomprimir el paquete en la Raspberry y correr `bash retropie/install.sh`.

## Jugar
- Joysticks: los que reconoce SDL, y si no, lo que configuraste en EmulationStation.
  Abajo patada · izquierda puño · derecha a distancia · arriba especial · R1 cubrirse.
- **Select + Start**: salir a EmulationStation. Teclado: como en la web; ESC vuelve.
- Opciones > Resolución: Automática arranca en 720p y baja a 540p si va lento.
- No tiene online (necesita WebRTC, que solo está en los navegadores).

## Si algo falla
El registro queda en `/dev/shm/runcommand.log`. Con `MK_STATS=1` muestra los cuadros por segundo.

## Tocar el código
- `preparar_medios.py`: rehace `overlay/` (videos en MPEG-1, imágenes achicadas) si cambian
  la intro, los escenarios o las fotos de selección de `web/`.
- `compilar.sh`: compila `bin/` para la Pi desde cualquier Linux (`pip install ziglang`).
- `shim.js`: el "navegador" mínimo que ve el juego. Si `web/js` empieza a usar algo nuevo
  del navegador, se agrega ahí.

Código de terceros: QuickJS-ng (MIT), stb_image / stb_truetype y dr_libs (dominio público / MIT),
pl_mpeg (MIT), SDL_GameControllerDB (zlib), símbolos de DejaVu Sans.
