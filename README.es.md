# Linux para la Lenovo TB375FC

Este repositorio reúne las fuentes y la investigación de la Xiaoxin Pad Pro 12.7,
MediaTek MT8792/MT6897. Probamos una unidad PRC de 12 GiB de RAM y 256 GB de UFS.
Las mediciones corresponden a varias compilaciones con Arch Linux ARM y Plasma.

- [Preparar el entorno de trabajo](docs/WORKSPACE.md#entorno-de-trabajo).
- [Estado del hardware](README.md#hardware-evidence) y [bitácora de periféricos](bringup/PERIFERICOS.md).
- [Compilación](docs/BUILD.md), [configuración](configs) y [orden de fragmentos DTS](profiles/prc-12g.list).
- [Investigación](docs/research/README.md) y [último estado de cámara](docs/research/CAMERA.md).
- [Procedencia y licencias](THIRD_PARTY.md) y [datos que deben quedar privados](SECURITY.md).

El fork [linux-tb375fc](https://github.com/djpallax/linux-tb375fc) conserva el historial de Linux stable.
Las ramas `tb375fc-7.3.6` y `tb375fc-7.3.5` incluyen los cambios de la tablet.
Los parches del BSP permiten reconstruir ambos árboles desde los tarballs oficiales. El firmware, la calibración, las claves y las imágenes
de la tablet quedan fuera del proyecto.

La cámara trasera transmite por CSI-2 y ambos sensores responden. Falta
capturar el primer cuadro en memoria. El último ensayo afectó a la mitad
derecha de la pantalla. Los experimentos quedan separados del perfil de uso diario.

Las notas históricas incluyen comandos específicos de una instalación y
pruebas destructivas. No copies direcciones de memoria, rutas de bloque
ni configuraciones de carga a otra variante sin verificarlas.
