#!/bin/bash
# =====================================================================
# Instala (o actualiza) Mortal Kompa en RetroPie, en el menú PORTS.
#
# Por SSH o desde la consola de la Raspberry (F4 en EmulationStation):
#   curl -fsSL https://raw.githubusercontent.com/jsolaresc/mortal-kompa/retropie/retropie/install.sh | bash
# Para actualizar solo el programa (1 MB), la misma línea terminada en:  | bash -s -- --programa
# Sin internet: copiar el paquete a la Raspberry, descomprimirlo y correr
#   bash retropie/install.sh
# Para sacarlo:  bash /opt/retropie/ports/mortal-kompa/retropie/install.sh --desinstalar
# =====================================================================
main() {
set -euo pipefail
REPO="${MK_REPO:-jsolaresc/mortal-kompa}"; RAMA="${MK_RAMA:-retropie}"
RP="${MK_RETROPIE:-/opt/retropie}"; DEST="$RP/ports/mortal-kompa"; CONF="$RP/configs/ports/mortal-kompa"
fallo() { echo; echo "ERROR: $*" >&2; exit 1; }

[ "$(id -u)" != 0 ] || [ -n "${MK_PRUEBA:-}" ] || fallo "corrélo con tu usuario normal (pi), sin sudo."
[ -d "$RP/supplementary/runcommand" ] || fallo "no encuentro RetroPie en $RP."
PORTS="$HOME/RetroPie/roms/ports"; LANZADOR="$PORTS/Mortal Kompa.sh"

if [ "${1:-}" = "--desinstalar" ]; then
  sudo rm -rf "$DEST"; rm -f "$LANZADOR"; echo "Mortal Kompa desinstalado (tus opciones quedaron en $CONF)."; exit 0
fi

case "$(dpkg --print-architecture)" in
  armhf) BIN=mortal-kompa-armhf ;;
  arm64) BIN=mortal-kompa-arm64 ;;
  *) fallo "este paquete es para Raspberry Pi 2, 3, 4 o 5 (este equipo es $(uname -m))." ;;
esac
grep -qE 'neon|asimd' /proc/cpuinfo || [ -n "${MK_PRUEBA:-}" ] || fallo "el procesador no alcanza (hace falta una Raspberry Pi 2 o más nueva)."

# comprueba que el programa arranque en este sistema (sin abrir la pantalla)
arranca() {
  [ -z "${MK_PRUEBA:-}" ] || return 0
  SALIDA="$("$1" --version 2>&1)" && echo "$SALIDA"
}
SISTEMA="$(. /etc/os-release; echo "$PRETTY_NAME")"

# Arreglo rápido: baja solo el programa (1 MB) y deja el resto como está
if [ "${1:-}" = "--programa" ]; then
  [ -f "$DEST/web/js/main.js" ] || fallo "el juego no está instalado: corré el instalador sin --programa."
  sudo curl -fL --retry 3 "https://raw.githubusercontent.com/$REPO/$RAMA/retropie/bin/$BIN" -o "$DEST/mortal-kompa.nuevo" || fallo "no se pudo bajar. Revisá la conexión y volvé a probar."
  sudo chmod 755 "$DEST/mortal-kompa.nuevo"
  arranca "$DEST/mortal-kompa.nuevo" || { sudo rm -f "$DEST/mortal-kompa.nuevo"; fallo "el programa no arranca en este sistema ($SISTEMA): $SALIDA"; }
  sudo mv "$DEST/mortal-kompa.nuevo" "$DEST/mortal-kompa"
  echo "¡Listo! Ya podés abrir Mortal Kompa desde PORTS."; exit 0
fi

# ¿el paquete ya está descomprimido al lado de este script?
AQUI="$(cd "$(dirname "${BASH_SOURCE[0]:-.}")/.." 2>/dev/null && pwd || true)"
TMP=""; trap '[ -z "$TMP" ] || rm -rf "$TMP"' EXIT
if [ -f "$AQUI/web/js/main.js" ] && [ -f "$AQUI/retropie/shim.js" ] && [ "$AQUI" != "$DEST" ]; then
  ORIGEN="$AQUI"
else
  LIBRE=$(df -Pm "$HOME" | awk 'NR==2{print $4}')
  [ "$LIBRE" -gt 400 ] || fallo "hacen falta 400 MB libres en la tarjeta y hay $LIBRE."
  echo "== Bajando el juego (unos 150 MB, puede tardar unos minutos) =="
  TMP="$(mktemp -d "$HOME/.mortal-kompa.XXXXXX")"; ORIGEN="$TMP"
  curl -fL --retry 3 "https://codeload.github.com/$REPO/tar.gz/refs/heads/$RAMA" | tar xz -C "$TMP" --strip-components=1 --wildcards '*/web/*' '*/retropie/*' \
    || fallo "no se pudo bajar. Revisá la conexión y volvé a probar."
fi
[ -f "$ORIGEN/retropie/bin/$BIN" ] || fallo "falta el programa en el paquete."

echo "== Instalando en $DEST =="
sudo rm -rf "$DEST.nuevo"
sudo mkdir -p "$DEST.nuevo/retropie" "$CONF"
sudo cp -r "$ORIGEN/web" "$DEST.nuevo/"
sudo cp -r "$ORIGEN/retropie/overlay" "$ORIGEN/retropie/shim.js" "$ORIGEN/retropie/install.sh" "$ORIGEN/retropie/portada.png" "$DEST.nuevo/retropie/"
sudo cp "$ORIGEN/retropie/bin/$BIN" "$DEST.nuevo/mortal-kompa"
sudo chmod 755 "$DEST.nuevo/mortal-kompa"
ldd "$DEST.nuevo/mortal-kompa" | grep -q "not found" && { echo "== Instalando SDL2 =="; sudo apt-get install -y libsdl2-2.0-0; }
# si no arranca, se deja la versión que ya estaba
arranca "$DEST.nuevo/mortal-kompa" || { sudo rm -rf "$DEST.nuevo"; fallo "el programa no arranca en este sistema ($SISTEMA): $SALIDA"; }
sudo rm -rf "$DEST"; sudo mv "$DEST.nuevo" "$DEST"
sudo chown -R "$(id -un):$(id -gn)" "$CONF"

cat > "$CONF/emulators.cfg" <<EOF
mortal-kompa = "env MK_CONFIG=$CONF $DEST/mortal-kompa $DEST"
default = "mortal-kompa"
EOF
mkdir -p "$PORTS"
cat > "$LANZADOR" <<EOF
#!/bin/bash
"$RP/supplementary/runcommand/runcommand.sh" 0 _PORT_ "mortal-kompa" ""
EOF
chmod +x "$LANZADOR"

# Portada y descripción en la lista de PORTS (se respetan los demás juegos)
GL="$PORTS/gamelist.xml"; [ -f "$GL" ] || GL="$HOME/.emulationstation/gamelists/ports/gamelist.xml"
mkdir -p "$(dirname "$GL")"
python3 - "$GL" "$DEST/retropie/portada.png" <<'PY' || echo "AVISO: no pude poner la portada en PORTS (el juego funciona igual)."
import os, shutil, sys
import xml.etree.ElementTree as ET
gl, img = sys.argv[1:]
root = ET.Element("gameList")
if os.path.exists(gl) and os.path.getsize(gl):
    root = ET.parse(gl).getroot()
    shutil.copy2(gl, gl + ".antes-de-mortal-kompa")
g = next((x for x in root.findall("game") if os.path.basename(x.findtext("path") or "") == "Mortal Kompa.sh"), None)
if g is None:
    g = ET.SubElement(root, "game")
for k, v in (("path", "./Mortal Kompa.sh"), ("name", "Mortal Kompa"), ("desc", "Juego de pelea entre amigos y familia. Torre de Batalla, pelea contra la CPU, 2 jugadores y torneo."), ("image", img), ("genre", "Pelea"), ("players", "1-2")):
    e = g.find(k)
    if e is None:
        e = ET.SubElement(g, k)
    e.text = v
ET.ElementTree(root).write(gl + ".tmp", encoding="utf-8", xml_declaration=True)
os.replace(gl + ".tmp", gl)
PY

# PORTS solo aparece en EmulationStation si el sistema está en la lista
for ES in "$HOME/.emulationstation/es_systems.cfg" "${MK_ES:-/etc/emulationstation/es_systems.cfg}"; do
  [ -f "$ES" ] || continue
  grep -q "<name>ports</name>" "$ES" && continue
  sudo cp "$ES" "$ES.antes-de-mortal-kompa"
  sudo sed -i "s#</systemList>#  <system>\n    <name>ports</name>\n    <fullname>Ports</fullname>\n    <path>$PORTS</path>\n    <extension>.sh .SH</extension>\n    <command>bash %ROM%</command>\n    <platform>pc</platform>\n    <theme>ports</theme>\n  </system>\n</systemList>#" "$ES"
done

if command -v vcgencmd >/dev/null; then
  GPU=$(vcgencmd get_mem gpu 2>/dev/null | tr -dc 0-9 || true)
  if [ -z "$(ls /dev/dri/card* 2>/dev/null)" ] && [ -n "$GPU" ] && [ "$GPU" -lt 192 ]; then
    echo; echo "AVISO: la placa de video tiene solo $GPU MB. Poné 256 en: sudo raspi-config > Performance Options > GPU Memory"
  fi
fi
echo
echo "¡Listo! Reiniciá EmulationStation (Start > Quit > Restart EmulationStation)"
echo "y buscá Mortal Kompa en PORTS. Para salir del juego: Select + Start."
}
main "$@"
