> Historical lab record for one 12 GiB PRC unit. Paths and device values are examples. See the [current hardware status](../README.md) before using it. Earlier camera bus assignments were superseded by the physical ID measurements.

# Reproducir video acelerado y cambios de estabilidad en la TB375FC

La base probada fue Arch Linux ARM con el árbol TB375FC nativo
`7.3.6-tb375fc` y el perfil de arranque USB-C/DP/pogo. Partí del kernel
de esa imagen y su configuración. El parche se comprobó contra una copia
de ese árbol previa a los cambios.

## Kernel y árbol de dispositivos

1. El árbol completo ya incluye [el parche de Wi‑Fi, TCPM y DRM](../kernel/patches/7.3.6/).
   Compilar con la configuración y el release de la imagen. Los módulos
   probados son `mt7921soc.ko`, `tcpm.ko` y `mediatek-drm.ko`. Si se
   reemplazan en una instalación existente, usar el procedimiento de módulos
   de la [guía de compilación e instalación](../docs/history/BUILD.md).
2. Añadir [los dominios de energía de video](video-power-domains.dtsi) al DTS
   del perfil, recompilar la imagen con ese DTB integrado y firmarla con el
   procedimiento de la misma guía. Mantener los nodos de video deshabilitados
   en el DTB de arranque. La carga tardía evita interferir con la pantalla
   inicializada por el bootloader.
3. Conservar `CONFIG_MTK_MT6897_VCP=m`, `CONFIG_MTK_DVFSRC=m` y
   `CONFIG_VIDEO_MEDIATEK_MT6897_VDEC=m`. Una vez compilado el kernel y
   generado `Module.symvers`, compilar el módulo de [video-overlay](video-overlay)
   con `make -C "$kernel_build" ARCH=arm64 LLVM=1 M="$overlay_src" modules`.
   Incluirlo en los módulos del mismo release, ejecutar `depmod`, instalar
   [el servicio de video y su ejecutable](video-userspace) en el rootfs
   y habilitar `tb375fc-video.service`.
4. Incluir [la configuración de VFP](plasma-userspace/etc/modprobe.d/50-tb375fc-vfp.conf),
   el [servicio de refresco](plasma-userspace/etc/systemd/user/tb375fc-refresh.service)
   y su [ejecutable](plasma-userspace/usr/local/bin/tb375fc-refresh). Habilitar
   el servicio de usuario en Plasma Wayland. La política usa 30 Hz en
   reposo, 60 Hz durante reproducción detectada y 120 Hz con interacción.

## VA-API y Firefox en la imagen

El controlador VA-API se compiló desde
`bsp/lenovo-tb375fc/vaapi/mt6897_va.c` de buntOS, commit
`99dad9201fcf94bba0e5c2d78266f0c936db6d05`. El Makefile de ese directorio
genera `mt6897_vdec_drv_video.so` con las cabeceras ARM64 de libva y
Linux. Instalarlo en `/usr/lib/dri` con el alias relativo
`panthor_drv_video.so → mt6897_vdec_drv_video.so`.

Compilar [la adaptación de selección DRM](plasma-userspace/tb375fc-firefox-render.c)
para ARM64 con las cabeceras de libdrm. En Arch ARM nativo:

```sh
cc -O2 -Wall -Wextra -Werror -fPIC -shared $(pkg-config --cflags libdrm) \
  -o tb375fc-firefox-render.so tb375fc-firefox-render.c -ldl -pthread
```

Incluir la biblioteca en `/usr/local/lib/tb375fc-firefox-render.so`,
el [lanzador](plasma-userspace/usr/local/bin/tb375fc-firefox) en
`/usr/local/bin` y la [preferencia inicial de VP9](plasma-userspace/usr/lib/firefox/defaults/pref/tb375fc-vp9.js)
en la ruta indicada dentro del rootfs. En el lanzador de escritorio
`firefox.desktop`, sustituir el ejecutable inicial de cada `Exec=`
de `/usr/lib/firefox/firefox` por `/usr/local/bin/tb375fc-firefox`,
preservando los argumentos. Al construir una imagen, distribuir estos
archivos en un paquete propio para reaplicar la integración al actualizar
Firefox.

## Comprobación

- Después de arrancar, `vainfo --display drm --device /dev/dri/renderD128`
  debe anunciar `VAProfileVP9Profile0` con `VAEntrypointVLD`.
- En Firefox iniciado desde el menú, reproducir un video SDR VP9
  (`vp09.00`), comprobar 60 Hz y verificar que el proceso decodificador
  abre `/dev/video0`. Comparar cuadros descartados en la misma resolución
  y durante un intervalo equivalente.
- Probar un reinicio con el hub alimentado y conectado, y una transferencia
  prolongada por Wi‑Fi. La ausencia de fallos durante una prueba no ejercita
  las ramas de recuperación.
