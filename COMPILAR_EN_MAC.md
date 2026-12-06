# Compilar Wavethings Autosampler en tu Mac

Con esto compilas la app directamente en tu Mac, en unos minutos, sin esperar a GitHub.
GitHub sigue haciendo las versiones de Windows y Linux (y la de Mac universal) cuando publicas una versión.

## 1. Preparación (solo la primera vez)

**Herramientas de Apple.** Abre el Terminal (Aplicaciones → Utilidades → Terminal), pega esto y pulsa Intro:

```
xcode-select --install
```

Acepta la ventana que aparece y espera a que termine (unos minutos). Si dice que ya están instaladas, perfecto.
No hace falta instalar Xcode completo.

**CMake.** Descarga el instalador para macOS (`.dmg`) de <https://cmake.org/download/> y arrastra **CMake** a
**Aplicaciones**. Si usas Homebrew, el script lo instala solo (`brew install cmake`).

## 2. Compilar

La carpeta del proyecto es la misma que usas en GitHub Desktop (la que tiene `CMakeLists.txt`).

**Con doble clic:** haz doble clic en **`Compilar en Mac.command`**. Se abre una ventana del Terminal que:

1. comprueba que tienes las herramientas de Apple y CMake (y te dice qué falta);
2. la primera vez descarga JUCE (≈1 minuto) y compila todo (unos minutos; las siguientes veces, mucho menos);
3. deja la app en la carpeta **`App`** del proyecto, la firma para tu Mac y la abre.

**`Compilar y probar en Mac.command`** hace lo mismo y además pasa todos los tests (unos minutos más).

**Desde el Terminal** (siempre funciona, también si macOS bloquea el doble clic):

```
cd "ruta/de/la/carpeta/del/proyecto"
bash "Compilar en Mac.command"
```

(Para escribir la ruta, teclea `cd ` con un espacio y arrastra la carpeta del proyecto a la ventana del Terminal.)

Opciones: `bash "Compilar en Mac.command" --tests` (con tests) y `--limpio` (borra la compilación anterior y empieza de cero,
útil si algo se queda raro).

## 3. Si macOS no deja abrir el script

Los archivos que vienen dentro de un ZIP descargado llevan una marca de «descargado de internet», y macOS puede
decir que no se puede abrir porque es de un desarrollador no identificado. Tres soluciones, elige una:

- Ábrelo desde el Terminal con `bash "Compilar en Mac.command"` (no le afecta la marca).
- **Ajustes del Sistema → Privacidad y seguridad**, baja hasta el aviso del script y pulsa **Abrir igualmente**.
- Quita la marca a toda la carpeta del proyecto, una vez (cambia la ruta por la tuya):
  ```
  xattr -dr com.apple.quarantine "ruta/de/la/carpeta/del/proyecto"
  ```

La app compilada en tu Mac no tiene este problema: se abre directamente.

## 4. Si algo falla

El script muestra los errores y guarda todo en `build-mac/compilacion.log`. Envíame ese archivo o las líneas en rojo
y lo corrijo. Las carpetas `build-mac` y `App` no se suben a GitHub (están en `.gitignore`).

## Flujo de trabajo con cada versión nueva

1. Descomprime el ZIP que te paso encima de la carpeta del proyecto.
2. Doble clic en **`Compilar en Mac.command`** → prueba la app de la carpeta `App`.
3. Si va bien: en GitHub Desktop, **Commit to main** → **Push origin** (y el tag si es una versión para publicar).

Tus ajustes, presets de sampleo, presets generados, referencias y asignaciones MIDI se guardan en tu carpeta de usuario,
así que se conservan entre compilaciones.
