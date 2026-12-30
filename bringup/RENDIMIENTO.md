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

La pantalla de bloqueo (`kscreenlocker_greet`) sigue usando `llvmpipe`: la
lanza KWin con una ruta fija y sin `LD_PRELOAD`, y `DRI_PRIME` no cambia la
selección. Llegó a gastar 120 s de CPU en menos de 4 minutos.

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

## Modos de energía

[`tb375fc-power`](plasma-userspace/usr/local/bin/tb375fc-power) ofrece la
interfaz de `power-profiles-daemon`, así que Plasma muestra los tres modos
en el ícono de batería. La elección se conserva al reiniciar. Desde una
terminal: `tb375fc-power [power-saver|balanced|performance]`.

| Modo | cpu0–3 / cpu4–6 / cpu7 | GPU | Pantalla en uso |
| --- | --- | --- | --- |
| Máximo | 2200 / 3200 / 3350 MHz | 1400 MHz | 120 Hz |
| Equilibrado | 1800 / 2100 / 2200 MHz | 701 MHz | 120 Hz |
| Ahorro | 1600 / 1500 / 1500 MHz | 443 MHz | 60 Hz |

Son topes: en reposo las frecuencias bajan igual en los tres.

### Recorte por temperatura

El kernel baja la velocidad desde 85 °C, de a un escalón, y llegó a 95 °C
con todo a fondo. El servicio recorta de una vez, sea cual sea el modo:

| Sensor | Límites de equilibrado | Límites de ahorro | Vuelve |
| --- | --- | --- | --- |
| Chip | 85 °C | 90 °C | bajo 72 °C |
| Batería | 43 °C | 48 °C | bajo 40 °C |

Los de batería quedan por debajo de los de fábrica, que reducen la carga a
los 45 °C y la cortan a los 50 °C. El recorte cambia de a un nivel: el
segundo se aplica si medio segundo después del primero sigue el calor. Dura
15 s como mínimo, y el doble cada vez que el calor vuelve enseguida, hasta
4 minutos.

CPU y GPU a fondo durante 60 s, con el USB conectado y el recorte activo:

| Modo | sysbench | glmark2 `terrain` 1080p | Chip |
| --- | --- | --- | --- |
| Máximo (64 s) | 12265 | 75 FPS | 86 °C |
| Equilibrado | 12080 | 75 FPS | 79 °C |
| Ahorro | 9307 | 50 FPS | 60 °C |

Con carga sostenida, el máximo queda en los límites del equilibrado; sirve
para esfuerzos cortos. La batería no pasó de 30,5 °C, pero no se probó una
sesión larga ni un ambiente caluroso.

## NPU

No hay controlador. `CONFIG_DRM_ACCEL` está desactivado y Linux no trae
uno para la APU de MediaTek. Los proyectos públicos revisados usan
`/dev/apusys` del kernel de Android.

## Reposo

Con el escritorio quieto, la CPU está 99,5 % libre, los núcleos pasan
entre el 92 % y el 100 % del tiempo en `cluster-off` y la GPU queda
suspendida. El consumo lo domina la pantalla: la batería entrega 643 mA
con brillo 80 y 101 mA con brillo 20, además de lo que aporta el USB.

## Registro

El journal se guarda en disco y sobrevive a los reinicios, con un tope de
200 MB ([configuración](plasma-userspace/etc/systemd/journald.conf.d/50-tb375fc.conf));
al llegar, borra lo más viejo. Se escribe cada 15 s, así que un corte puede
perder los últimos segundos. Los volcados de programas tienen
[otro tope](plasma-userspace/etc/systemd/coredump.conf.d/50-tb375fc.conf) de
200 MB, y los registros de fallos del kernel se
[borran a los 60 días](plasma-userspace/etc/tmpfiles.d/50-tb375fc-pstore.conf).
Para que se guarden hay que activar `systemd-pstore.service`.

La unidad que vigila la consola USB escribía un tercio del registro; ahora
sólo anota avisos y errores.
