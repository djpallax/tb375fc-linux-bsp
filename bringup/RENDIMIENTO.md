# Rendimiento y consumo

Mediciones del 29 de diciembre de 2026 en Arch con el kernel 7.3.6, la
tablet conectada por USB a un puerto que entrega 500 mA.

## GPU: los programas dibujaban por software

El panel (`mediatek-drm`) y la GPU (Panthor) son dispositivos DRM
separados. KWin anuncia el del panel como principal y Mesa no puede
dibujar con él, así que los clientes Wayland, Xwayland y el propio
`plasmashell` usaban `llvmpipe`. KWin sí usaba la Mali.

La [adaptación hecha para Firefox](plasma-userspace/tb375fc-firefox-render.c)
corrige la selección. Ahora se aplica a toda la sesión con dos archivos:

- [`/etc/environment.d/50-tb375fc-render.conf`](plasma-userspace/etc/environment.d/50-tb375fc-render.conf),
  para lo que inicia systemd de usuario.
- [`/usr/local/bin/Xwayland`](plasma-userspace/usr/local/bin/Xwayland), porque
  KWin tiene capacidades de archivo y el cargador descarta `LD_PRELOAD`
  en los programas que lanza.

Tienen efecto en el siguiente inicio de sesión. Para comprobarlos,
`glxinfo -B` y `eglinfo -B -p wayland` deben mostrar
`Mali-G615 MC6 (Panfrost)`.

glmark2 fuera de pantalla dio 118 puntos por software y 611 con la
Mali, con listas de pruebas distintas; la comparación es orientativa.

## CPU

| Núcleos | Frecuencia máxima | sysbench, un hilo |
| --- | --- | --- |
| cpu0–3 (A510) | 2200 MHz | 523 |
| cpu4–6 (A715) | 3200 MHz | 1277 |
| cpu7 (A715) | 3350 MHz | 1336 |

Los ocho juntos dieron 7248, con 62 °C como máximo. El planificador
consideraba a cpu7 más lento que cpu4–6 por su `capacity-dmips-mhz`; lo
corrige el parche 0006. Las capacidades quedaron en 210, 978 y 1024.

El DTB va dentro de `Image`. En la tablet se cambió solo ese valor en
la imagen que ya usaba, sin recompilar; la anterior quedó como
`/boot/tb375fc-efi/Image.camera`.

## NPU

No hay controlador. `CONFIG_DRM_ACCEL` está desactivado y Linux no trae
uno para la APU de MediaTek. Los proyectos públicos revisados usan
`/dev/apusys` del kernel de Android.

## Reposo

Con el escritorio quieto, la CPU está 99,5 % libre, los núcleos pasan
entre el 92 % y el 100 % del tiempo en `cluster-off` y la GPU queda
suspendida. El consumo lo domina la pantalla: la batería entrega 643 mA
con brillo 80 y 101 mA con brillo 20, además de lo que aporta el USB.
