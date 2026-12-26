# Reverv Vocal Felino

## Obtener el VST3 para Windows 11
**Opción A (sin instalar nada):** crea un repositorio en GitHub, sube TODO el contenido de esta carpeta
(incluida la carpeta oculta `.github`), abre la pestaña *Actions*, espera a que termine "VST3 Windows"
y descarga el archivo `ReverbVocalFelino-VST3`.

**Opción B (en tu PC):** instala Visual Studio 2022 ("Desarrollo para el escritorio con C++"), CMake y Git.
En una terminal dentro de la carpeta:

    cmake -B build -A x64
    cmake --build build --config Release

El resultado queda en `build\Felino_artefacts\Release\VST3\`.

## Instalación
Copia la carpeta `Reverv Vocal Felino.vst3` completa en `C:\Program Files\Common Files\VST3\`.

## Cubase
Studio > VST Plug-in Manager > volver a escanear. Insértalo en la pista de voz (categoría Reverb).
En un canal FX (envío), pon Mix al 100 %.

## FL Studio
Options > Manage plugins > Find installed plugins. En el Mixer, elige una ranura de la pista de voz
y selecciona "Reverv Vocal Felino". En una pista de envío, pon Mix al 100 %.

## Uso
Arrastra las perillas (doble clic: valor inicial). El disquete guarda presets en
`Documentos\Reverv Vocal Felino`. La ventana se puede agrandar.
