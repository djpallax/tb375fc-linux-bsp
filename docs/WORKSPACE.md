# Development workspace

Use a Linux host with Git, Python 3, Clang and the device tree compiler
(`dtc`, `fdtget`). See [build dependencies](BUILD.md) for a full build.
Reserve at least 3 GiB for the checkout and extra space for compilation.

```sh
git clone https://github.com/djpallax/tb375fc-linux-bsp.git
cd tb375fc-linux-bsp
scripts/workspace.sh 7.3.6
# Optional second checkout
scripts/workspace.sh 7.3.5 build/linux-7.3.5
```

The BSP stays on main. The helper makes a shallow, single-branch clone under
the ignored build directory. Its origin is [the tablet fork](https://github.com/djpallax/linux-tb375fc)
and upstream is [Linux stable](https://github.com/gregkh/linux). The matching
patches are included already. The helper compares the Git tree with the
[manifest](../kernel/sources.tsv), compiles a synthetic board DT and tests
slot metadata on a temporary file. No device or root privileges are needed.
It refuses to overwrite an existing directory.

| Kernel branch | Upstream tag | Stable commit |
|---|---|---|
| tb375fc-7.3.6 | v7.3.6 | 1a0388846138eda9f6eb4258ff227a223afc2f52 |
| tb375fc-7.3.5 | v7.3.5 | 988117cc1bb17338c586a4e21ade88b5397eac33 |

For example, to start a driver change from the 7.3.6 checkout:

```sh
git -C build/linux switch -c camera/my-change
git -C build/linux log --oneline 1a0388846138eda9f6eb4258ff227a223afc2f52..HEAD
git -C build/linux status --short
git status --short
```

Commit driver changes in build/linux and service, overlay or documentation
changes in the BSP root. Use your own writable fork for contributions.
For deeper upstream history, run `git -C build/linux fetch --unshallow origin`
(large download). If the branch moved, update the BSP or use the pinned
[archive reconstruction](BUILD.md) in a fresh directory. Keep credentials,
live DTs, firmware, calibration and image outputs outside both repositories.

## Entorno de trabajo

Ejecutá el primer bloque para clonar el BSP y preparar el kernel en
`build/linux`. La segunda versión es opcional. Necesitás Git, Python 3,
Clang, dtc y fdtget. El script verifica las fuentes, compila un árbol de
dispositivos de prueba y comprueba la lógica de slots sobre un archivo
temporal. No instala imágenes ni escribe en la tablet.

Los dos repositorios tienen historiales independientes. Usá
`git -C build/linux` para el kernel y `git` en la raíz para el BSP.
El kernel ya contiene los parches. Para trabajar con la cámara leé primero
[el último resultado](research/CAMERA.md) y [la bitácora](../bringup/CAMARA.md).
El [procedimiento de compilación](BUILD.md) explica qué datos de tu unidad
necesitás para generar una imagen. Guardalos fuera de ambos repositorios.
