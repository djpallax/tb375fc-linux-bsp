> Historical lab record for one 12 GiB PRC unit. Paths and device values are examples. See the [current hardware status](../README.md) before using it. Earlier camera bus assignments were superseded by the physical ID measurements.

# Hub USB‑C en la TB375FC

El perfil de Arch `usb-c-dp-drm-7.3.6` usa el mismo conector USB‑C
para cuatro funciones. DisplayPort lleva la imagen, USB 2.0 lleva
los datos del hub, USB Power Delivery (PD) negocia la alimentación
y el lector SD del hub aparece como un dispositivo de almacenamiento
USB. El HDMI del hub recibe la señal DisplayPort y la convierte a HDMI.

## Reconexión en caliente

En la prueba posterior con Linux 7.3.6, el hub permaneció conectado
a la tablet. El registro USB confirmó que el hub principal conservó
su conexión durante la secuencia.

| Función | Resultado con el hub puesto |
| --- | --- |
| Ethernet | Al retirar el cable bajó la portadora y el Wi‑Fi tomó la ruta por defecto. Al reconectarlo, volvió a 100 Mb/s full dúplex, recuperó la IP por DHCP y respondió al router. |
| USB‑A | El pendrive apareció en `1-1.4`, desapareció al retirarlo y volvió a enumerar. La lectura directa de 4 MiB dio el mismo SHA-256 antes y después. |
| USB‑C de datos | El mismo pendrive, con adaptador, apareció en `1-1.2.1`, desapareció y volvió a enumerar. La lectura directa repitió el SHA-256. |
| Carga PD | Con el hub inicialmente alimentado por la tablet, enchufar el cargador y probar ambos USB‑C del hub no inició la carga. La tablet siguió como fuente, TCPM reportó entrada de 0 V y la batería siguió descargando. Queda pendiente comprobar la retirada y reconexión a partir de un contrato de carga activo. |
| HDMI | HPD pasó de 0 a 1, a 0 y de nuevo a 1. DRM habilitó, deshabilitó y volvió a habilitar `DP-1`. El usuario confirmó imagen antes y después. |
| microSD del hub | El lector USB se mantuvo enumerado. Arch detectó la capacidad al insertar la tarjeta, volvió a 0 al retirarla y recuperó la capacidad al reinsertarla. La lectura directa de 4 MiB dio el mismo SHA-256. |

### Observación anterior

En una prueba posterior, enchufar el cargador en el puerto PD
identificado mientras HDMI y Ethernet estaban activos tampoco
inició la carga. Al retirar y volver a conectar el hub, se perdió
todo el árbol USB debajo de xHCI. El kernel registró `Abort failed
to stop command ring: -110` y `HC died; cleaning up`. También
hubo timeouts de UFS en esa ventana. HDMI siguió funcionando
y la tablet reportó rol de datos host.

Desvincular y volver a vincular solo `11200000.usb` recuperó
el hub, el lector y Ethernet sin retirar el conector. El
[script de recuperación](../scripts/recover-hub-xhci.sh) reproduce
esa operación en modo host cuando ya no hay dispositivos USB
debajo del controlador. Es una recuperación manual. Falta
aislar la causa del fallo al cambiar el rol de MTU3.

En la sesión recuperada, solicitar `sink` por
`/sys/class/typec/port0/power_role` envió un `PR_SWAP`. El hub
respondió `Not Supported`, visible en
`/sys/kernel/debug/usb/tcpm-*/log`. Se mantuvo el contrato en que
la tablet entrega 5 V/500 mA. Para aislar PD, falta capturar una
conexión nueva con el cargador en el puerto PD y energizado antes
de conectar el hub a la tablet.

Con el hub ya alimentado al conectarlo, TCPM negoció **9 V/2 A**
y cambió el rol de datos a host mientras la tablet seguía como
consumidora. HDMI volvió. xHCI había quedado inoperativo tras la
desconexión anterior y el script de recuperación restauró Ethernet
sin perder HDMI ni carga. Se comprobó tráfico al router por cable.

Retirar solo el cargador provocó una caída de VBUS y la pérdida de
HDMI y Ethernet. TCPM observó brevemente dos terminaciones Ra,
entró en `AUDIO_ACC_ATTACHED` y se quedó ahí cuando CC cambió a
Rd/Ra. Reconectar PD tampoco sacó al puerto de ese estado.
Se compiló un módulo de prueba que inicia la detección de nuevo
cuando CC deja de coincidir con un accesorio de audio. Se instaló
en `/usr/lib/modules/7.3.6-tb375fc/updates/tcpm.ko` y se verificó
el identificador del módulo cargado tras reiniciar.

Con ese módulo, retirar PD volvió a cortar VBUS, pero TCPM salió
del estado de audio al ver Rd/Ra. La tablet pasó a alimentar el
hub y recuperó HDMI en unos 3 s y enlace Ethernet en unos 9 s
según el registro. xHCI volvió a enumerar el hub por sí solo en
este ciclo. Falta reducir la interrupción.

Volver a enchufar PD mantuvo a la tablet como fuente. Con el
cargador ya energizado en el puerto correcto, se solicitó
`sink` escribiendo en `/sys/class/typec/port0/power_role`.
Esta vez el hub aceptó el `PR_SWAP`, se renegociaron 9 V/2 A
y se verificó que seguían HDMI y Ethernet, sin desconexión del
hub USB durante el cambio de rol. El usuario confirmó la carga.
El cambio de rol al reinsertar PD todavía se solicita manualmente.

Si la renegociación de arranque deja a la tablet como fuente y el
hub identificado tiene un contrato PD, `tb375fc-hub-attach.service`
solicita el rol consumidor automáticamente. Lee el rol final porque
el cambio puede interrumpir la escritura sysfs al volver a enumerar.
La solicitud se limita a una cada 20 s para evitar un bucle si el
hub está sin cargador o rechaza la transferencia de alimentación.
En la prueba con el hub puesto durante el reinicio, la solicitud
restauró 9 V/2 A y el adaptador Ethernet volvió a enumerar y recuperó
el enlace en unos 15 s desde la solicitud.

### Reconexión del hub con PD, HDMI y Ethernet

Con los tres cables puestos, el hub puede completar PD y anunciar
DisplayPort mientras la tablet permanece en rol de datos dispositivo.
Se instaló [`tb375fc-hub-attach.service`](hub-userspace/etc/systemd/system/tb375fc-hub-attach.service),
activado al registrar el dispositivo Type-C. Para este hub
(`35a3:0000.0306`), pide el rol host si sigue en dispositivo después
de identificarlo. Si xHCI registró `HC died` desde su último
arranque y no tiene dispositivos USB activos, lo reinicializa.

Al reconectar el hub con PD, HDMI y Ethernet enchufados, el servicio
ejecutó ambas recuperaciones. Se verificaron 9 V/2 A, `DP-1`
conectada, Ethernet a 100 Mb/s y respuesta del router. Al retirar
solo PD, el usuario también observó un corte breve de HDMI y Ethernet
con su teléfono y el mismo hub.

El 23 de noviembre de 2026, el usuario observó que los accesorios
funcionan si ya están enchufados al hub cuando se conecta a la tablet.
Con el hub conectado a Arch, retirar y volver a enchufar el HDMI o el
cargador no restableció su función. La recuperación observada fue
desconectar el hub completo de la tablet y volverlo a conectar con
todo enchufado. Desmontar cualquier volumen activo antes de hacerlo.

La causa todavía está por determinar. Para reproducirla, cambiar un
solo elemento por vez y comparar las señales antes y después del
cambio y de la reconexión completa:

| Cambio | Qué observar |
| --- | --- |
| HDMI | HPD y modo alternativo en Type‑C, estado de DP-1 en DRM y salida en Plasma |
| Cargador | Rol de alimentación, VBUS, contrato PD y estado de carga |
| USB o Ethernet | Árbol USB, alta/baja del dispositivo y, para Ethernet, portadora |
| Tarjeta SD | Presencia del lector USB y alta/baja del medio de almacenamiento |

Si el sistema recibe el cambio y el estado queda desactualizado, revisar
primero la propagación del evento. Si el dispositivo permite consultar
un estado fiable y falta una notificación, evaluar polling acotado a
esa señal. La tabla anterior registra el resultado actual por función.

## Qué maneja cada parte

### Video HDMI

TCPM negocia DisplayPort Alt Mode con el hub. El selector MT6897 asigna
los carriles y el FSA4480 enruta AUX por los pines SBU. AUX permite
leer EDID y entrenar el enlace. El estado HPD informa la presencia
del monitor y llega desde Type‑C al puente DRM. En la prueba de Arch
se usó la asignación D con dos carriles de DisplayPort.

La ruta de imagen del kernel es OVL2_2L → DP_INTF0 → DPTX.
El transmisor usa la secuencia SIP de habilitación de video de Lenovo.
DRM publica `DP-1` y Plasma lo administra junto al panel interno `DSI-1`.
Está verificada la duplicación en el Samsung C24F390 a 1920×1080 a
60 Hz. Quedan por probar el escritorio extendido y el audio HDMI.

- Árbol de dispositivos: [negociación y AUX](usb-c-dp-discovery.dtsi),
  [selector de carriles](usb-c-dp-lanes.dtsi) y [ruta DRM activa](usb-c-dp-drm.dtsi).
  Los fragmentos `usb-c-dp-aux-test.dtsi` y `usb-c-dp-intf-test.dtsi`
  guardan las etapas de diagnóstico.
- Kernel: `drivers/usb/typec/mux/mt6897-usb-dp.c` y `fsa4480.c` en
  ese mismo directorio. `drivers/gpu/drm/mediatek/mtk_dp.c` maneja
  DPTX y HPD, `mtk_dpi.c` programa DP_INTF0 y `mtk_drm_drv.c` /
  `mtk_crtc.c` integran la salida en DRM. La ruta y sincronización
  están en `drivers/soc/mediatek/mt6897-mmsys.h` y `mtk-mutex.c`.

### Datos USB

MT6375 y TCPM gestionan el conector. MTU3 cambia entre dispositivo
USB (por ejemplo, la consola ACM por cable directo) y anfitrión.
En modo anfitrión, xHCI enumera el hub y los dispositivos detrás de
él. Los roles de datos y alimentación son independientes. Con el
cargador en el hub, la tablet puede ser anfitrión USB y consumir
energía al mismo tiempo.

El perfil usa USB 2.0 para los datos del hub. El ensayo anterior
`audio-usb-threshold` validó lecturas repetibles de un pendrive
USB-A con carga PD. En la prueba posterior también se validó
la lectura y reconexión por USB-C de datos en Arch.

- Árbol de dispositivos: [OTG y roles](usb-c-host.dtsi),
  [perfil USB 2.0](usb-2-only.dtsi) y [umbral del PHY](usb-2-threshold.dtsi).
- Kernel: `drivers/usb/typec/tcpm/`, `drivers/usb/mtu3/`,
  `drivers/usb/host/xhci-mtk.c`, `drivers/phy/mediatek/phy-mtk-xsphy.c`
  y `drivers/usb/storage/`.

### Carga

El cargador entra por el puerto PD del hub. TCPM, a través del
controlador MT6375, negocia el contrato de alimentación. El circuito
de carga y el medidor de batería reportan su estado a Linux mediante
`/sys/class/power_supply`. Se registró un contrato de 9 V/2 A en
un ensayo previo con el hub.

- Árbol de dispositivos: [carga a 5 V](charging-5v.dtsi),
  [USB PD](charging-pd.dtsi) y [medición de batería](battery-soc-prc.dtsi).
- Servicio y comprobaciones de arranque: [charging-userspace](charging-userspace/).
  Controladores de referencia en el kernel: `drivers/usb/typec/tcpm/tcpci_mt6375.c`
  y `drivers/power/supply/`.

### SD del hub y microSD interna

El lector del hub apareció como USB `1908:0226` en LineageOS.
En Arch se verificaron detección, retirada y lectura directa de
una tarjeta microSD de 1,84 GiB. El montaje de un sistema de
archivos queda pendiente. Revisar el árbol USB y
`lsblk` para distinguir la presencia del lector de la tarjeta.

La ranura integrada de la tablet pertenece al controlador MMC
MediaTek. Su configuración vive en [microsd.dtsi](microsd.dtsi)
y su driver en `drivers/mmc/host/mtk-sd.c`.

### Ethernet del hub

El adaptador Realtek `0bda:8152` cuelga del árbol USB. Con el cable
de red conectado antes de enchufar el hub, Arch reconoció el adaptador
con `r8152` como `enu1u1`, negoció 100 Mb/s full dúplex y obtuvo
una dirección por DHCP. La prueba se hizo con Linux 7.3.6.

Al principio, NetworkManager y systemd-networkd pidieron DHCP al
mismo tiempo y asignaron dos direcciones a la interfaz. La regla
[`10-tb375fc-r8152.network`](plasma-userspace/etc/systemd/network/10-tb375fc-r8152.network)
en `/etc/systemd/network/` deja las interfaces de ese driver bajo
NetworkManager. Tras recargar networkd se comprobó una sola dirección
y una ruta por defecto Ethernet con prioridad sobre el Wi‑Fi, que
siguió conectado.

Se verificaron 24 MiB en cada sentido entre la PC y la tablet por
SSH a la dirección Ethernet, con SHA-256 coincidente y aumento de
los contadores RX/TX de `enu1u1`. El caudal medido fue de 88 Mb/s
en cada sentido. La reconexión del cable con el hub puesto se
verificó en la prueba posterior.

El código está en `drivers/net/usb/r8152.c` y `cdc_ether.c`.
Cuando `lsusb` o `ethtool` no estén instalados, se puede revisar
el dispositivo y la portadora con `networkctl status enu1u1`,
`ip -br link`, `nmcli device show enu1u1` y los atributos
`carrier`, `speed` y `duplex` en `/sys/class/net/enu1u1/`.

## Código e imagen que se probaron

Los paths del kernel de esta guía son relativos a
`kernels/linux-tb375fc-native-7.3.6/` en el espacio de trabajo.
La configuración compilada está en
`builds/tb375fc-mainline/native-arch-7.3.6/.config` y la imagen
firmada en `builds/tb375fc-mainline/signed/usb-c-dp-drm-7.3.6/boot.img`.
La [bitácora de periféricos](PERIFERICOS.md) conserva las mediciones
y los perfiles anteriores.
