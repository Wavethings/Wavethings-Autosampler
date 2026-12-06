#!/bin/bash
# Wavethings Autosampler: compila la app en este Mac.
# Doble clic en Finder (la primera vez: clic derecho -> Abrir).
# Opciones (desde el Terminal):  --tests   compila y pasa los tests
#                                --limpio  borra la compilación anterior y empieza de cero

cd "$(dirname "$0")" || exit 1
PROYECTO="$(pwd)"
BUILD="$PROYECTO/build-mac"
DESTINO="$PROYECTO/App"
APP_NOMBRE="Wavethings Autosampler.app"
LOG="$BUILD/compilacion.log"

TESTS=0
LIMPIO=0
for arg in "$@"; do
    case "$arg" in
        --tests)  TESTS=1 ;;
        --limpio) LIMPIO=1 ;;
    esac
done

naranja() { printf '\033[38;5;208m%s\033[0m\n' "$1"; }
verde()   { printf '\033[32m%s\033[0m\n' "$1"; }
rojo()    { printf '\033[31m%s\033[0m\n' "$1"; }

terminar() {
    echo
    read -r -p "Pulsa Intro para cerrar esta ventana..." _
    exit "$1"
}

clear
naranja "== Wavethings Autosampler: compilar en este Mac =="
echo "Proyecto: $PROYECTO"
echo

# 1. Herramientas de Xcode (compilador, git) -------------------------------------
if ! xcode-select -p >/dev/null 2>&1; then
    rojo "Faltan las herramientas de desarrollo de Apple (Command Line Tools)."
    echo "Se abrirá el instalador de Apple: acepta, espera a que termine"
    echo "y vuelve a hacer doble clic en este archivo."
    xcode-select --install >/dev/null 2>&1
    terminar 1
fi
verde "✓ Herramientas de Xcode: $(xcode-select -p)"

if ! command -v git >/dev/null 2>&1; then
    rojo "No encuentro git (viene con las herramientas de Xcode). Reinstálalas con: xcode-select --install"
    terminar 1
fi

# 2. CMake -------------------------------------------------------------------------
CMAKE=""
for c in "$(command -v cmake 2>/dev/null)" \
         "/Applications/CMake.app/Contents/bin/cmake" \
         "$HOME/Applications/CMake.app/Contents/bin/cmake" \
         "/opt/homebrew/bin/cmake" \
         "/usr/local/bin/cmake"; do
    if [ -n "$c" ] && [ -x "$c" ]; then CMAKE="$c"; break; fi
done

if [ -z "$CMAKE" ]; then
    if command -v brew >/dev/null 2>&1; then
        naranja "No encuentro CMake. Lo instalo con Homebrew..."
        brew install cmake || { rojo "No se pudo instalar CMake con Homebrew."; terminar 1; }
        CMAKE="$(command -v cmake)"
    else
        rojo "Falta CMake."
        echo "Descarga «macOS 10.13 or later» (.dmg) de la página que se va a abrir,"
        echo "arrastra CMake a Aplicaciones y vuelve a hacer doble clic en este archivo."
        open "https://cmake.org/download/"
        terminar 1
    fi
fi
verde "✓ CMake: $("$CMAKE" --version | head -1)"

# 3. Configurar (la primera vez descarga JUCE, ~1 minuto) --------------------------
if [ "$LIMPIO" = 1 ]; then
    naranja "Borrando la compilación anterior..."
    rm -rf "$BUILD"
fi
mkdir -p "$BUILD"
: > "$LOG"

GENERADOR=()
if command -v ninja >/dev/null 2>&1; then GENERADOR=(-G Ninja); fi
ARQUITECTURA="$(uname -m)"   # arm64 (Apple Silicon) o x86_64 (Intel): solo la de este Mac, más rápido

echo
naranja "Configurando (la primera vez descarga JUCE, puede tardar un poco)..."
if ! "$CMAKE" -S "$PROYECTO" -B "$BUILD" "${GENERADOR[@]}" \
        -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_OSX_ARCHITECTURES="$ARQUITECTURA" >>"$LOG" 2>&1; then
    rojo "Error al configurar. Últimas líneas del registro:"
    tail -25 "$LOG"
    echo
    echo "Registro completo: $LOG"
    terminar 1
fi

# 4. Compilar ----------------------------------------------------------------------
NUCLEOS="$(sysctl -n hw.ncpu 2>/dev/null || echo 4)"
OBJETIVOS=(--target WavethingsAutosampler)
[ "$TESTS" = 1 ] && OBJETIVOS+=(--target WavethingsTests)

echo
naranja "Compilando con $NUCLEOS núcleos (la primera vez, varios minutos; luego, mucho menos)..."
INICIO=$(date +%s)
# shows only the progress ([ 45%] or [123/456]) and the errors; everything goes to the log
rm -f "$BUILD/.estado"
{ "$CMAKE" --build "$BUILD" --config Release --parallel "$NUCLEOS" "${OBJETIVOS[@]}"; echo $? > "$BUILD/.estado"; } 2>&1 \
    | tee -a "$LOG" \
    | awk '/error:/ { print; fflush(); next }
           match($0, /^\[ *[0-9]+(%|\/[0-9]+)\]/) {
               p = substr($0, RSTART + 1, RLENGTH - 2); gsub(/ /, "", p)
               if (p != last) { print "  " p; fflush(); last = p }
           }'
ESTADO="$(cat "$BUILD/.estado" 2>/dev/null || echo 1)"
if [ "$ESTADO" != 0 ]; then
    echo
    rojo "Error de compilación. Errores encontrados:"
    grep -E "error:" "$LOG" | awk '!visto[$0]++' | head -20
    echo
    echo "Registro completo: $LOG"
    echo "Envíame ese archivo (o las líneas de arriba) y lo corrijo."
    terminar 1
fi
verde "✓ Compilado en $(( $(date +%s) - INICIO )) s"

# 5. Tests (opcional) --------------------------------------------------------------
if [ "$TESTS" = 1 ]; then
    echo
    naranja "Pasando los tests..."
    TESTBIN="$(find "$BUILD" -type f -name WavethingsTests -perm -u+x | head -1)"
    if [ -z "$TESTBIN" ] || ! "$TESTBIN" "$BUILD/test-output" >>"$LOG" 2>&1; then
        rojo "Algún test ha fallado:"
        grep -E "FALLO|FAIL" "$LOG" | head -20
        echo "Registro completo: $LOG"
        terminar 1
    fi
    verde "✓ $(grep -c '\[ok\]' "$LOG") comprobaciones correctas"
fi

# 6. Copiar la app a la carpeta App -----------------------------------------------
APP_ORIGEN="$(find "$BUILD" -type d -name "$APP_NOMBRE" -path "*_artefacts*" | head -1)"
if [ -z "$APP_ORIGEN" ]; then
    rojo "Compilado, pero no encuentro $APP_NOMBRE en $BUILD"
    terminar 1
fi

if pgrep -xq "Wavethings Autosampler"; then
    naranja "La app está abierta: ciérrala para reemplazarla."
    read -r -p "Ciérrala y pulsa Intro para continuar..." _
fi

mkdir -p "$DESTINO"
rm -rf "${DESTINO:?}/$APP_NOMBRE"
ditto "$APP_ORIGEN" "$DESTINO/$APP_NOMBRE"
codesign --force --deep --sign - "$DESTINO/$APP_NOMBRE" >>"$LOG" 2>&1   # firma local: se abre sin avisos

VERSION="$(defaults read "$DESTINO/$APP_NOMBRE/Contents/Info.plist" CFBundleShortVersionString 2>/dev/null)"
echo
verde "✓ Listo: Wavethings Autosampler ${VERSION}"
echo "  $DESTINO/$APP_NOMBRE"
echo "  (Tus ajustes, presets y asignaciones se conservan: están en tu carpeta de usuario.)"

open -R "$DESTINO/$APP_NOMBRE"
open "$DESTINO/$APP_NOMBRE"
terminar 0
