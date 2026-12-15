# Linux para la Lenovo TB375FC

Este repositorio reúne las fuentes y la investigación de la Xiaoxin Pad Pro 12.7,
MediaTek MT8792/MT6897. Probamos una unidad PRC de 12 GiB de RAM y 256 GB de UFS.
Las mediciones corresponden a varias compilaciones con Arch Linux ARM y Plasma.

- [Estado del hardware](README.md#hardware-evidence) y [bitácora de periféricos](bringup/PERIFERICOS.md).
- [Compilación](docs/BUILD.md), [configuración](configs) y [orden de fragmentos DTS](profiles/prc-12g.list).
- [Investigación](docs/research/README.md) y [último estado de cámara](docs/research/CAMERA.md).
- [Procedencia y licencias](THIRD_PARTY.md) y [datos que deben quedar privados](SECURITY.md).

Las ramas `linux-7.3.6-tb375fc` y `linux-7.3.5-tb375fc` contienen los árboles
completos. Desde main también se pueden reconstruir sin cambiar de rama.
El historial público conserva los cambios recuperados y las bases originales
como instantáneas. El firmware, la calibración, las claves y las imágenes
de la tablet quedan fuera del proyecto.

La cámara trasera transmite por CSI-2 y ambos sensores responden. Falta
capturar el primer cuadro en memoria. El último ensayo afectó a la mitad
derecha de la pantalla. Los experimentos quedan separados del perfil de uso diario.

Las notas históricas incluyen comandos específicos de una instalación y
pruebas destructivas. No copies direcciones de memoria, rutas de bloque
ni configuraciones de carga a otra variante sin verificarlas.
