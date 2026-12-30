> Historical lab record for one 12 GiB PRC unit. Paths and device values are examples. See the [current hardware status](../README.md) before using it. Earlier camera bus assignments were superseded by the physical ID measurements.

# Periféricos TB375FC de 12 GiB en Arch Linux ARM

El orden de overlays y el empaquetado del kernel 7.3.5 están en [README.md](README.md).
Las pruebas de esta tabla corresponden a esta unidad. Los valores de calibración y
las imágenes extraídas se guardan en el directorio privado de compilación.

| Periférico | Configuración y puntos de ajuste | Prueba y estado |
|---|---|---|
| Pantalla | `native-display.dtsi` habilita el panel NT36532, el pipeline DRM de MediaTek y DSI dual. Revisar modos en DRM y brillo en `/sys/class/backlight`. | Consola visible en pantalla interna y control de brillo. |
| Táctil | `spi2-touch-enum.dtsi` configura el Novatek en SPI2. La alimentación, reset compartido y firmware de panel se coordinan con `native-display.dtsi` y `display-userspace/`. | Eventos de diez contactos simultáneos. |
| Wi‑Fi | `wifi-prc-12g.dtsi`, módulo MT7921 SoC, calibración de la unidad y `wifi-userspace/`. iwd requiere AF_ALG y DH en `board.config`. | Escaneo 2,4/5 GHz, asociación y SSH por clave en puerto 2222. Un arranque precisó reconectar el perfil guardado. |
| Bluetooth | `bluetooth.dtsi`, `btmtkbeif`, BlueZ y `bluetooth-userspace/`. La dirección local se conserva en `/var/lib/tb375fc/bluetooth-address`. Revisar árbol de módulos si KPP da un símbolo duplicado. | Siete dispositivos BLE y BR/EDR detectados. Servicio activo tras reinicio. Pendientes emparejamiento y perfiles. |
| microSD interna | `microsd.dtsi`: MSDC 11240000, detección GPIO33 activa alta, reguladores MT6368 VMCH/VMC, 25 MHz sin conmutación a 1,8 V. `CONFIG_EXFAT_FS=m`. | SDXC 59,5 GiB, doble lectura directa con hash igual y montaje exFAT en solo lectura. UHS pendiente. |
| Temperatura del SoC | `lvts.dtsi` habilita LVTS con calibración privada de la unidad. Consultar `/sys/class/thermal`. | Zonas térmicas y lecturas bajo carga. |
| GPU | `gpu-prc-12g.dtsi` y `gpu-userspace/`: GPUEB, dominio MFG, firmware CSF y Panthor. | Nodo de render y consulta de VM. Mesa y composición KWin pendientes. |
| Batería y RTC | `battery-monitor.dtsi`: MM8013 por I²C7 y RTC MT6685. Ajustes observables en `/sys/class/power_supply/mm8013`. | Capacidad, salud, tensión, corriente, temperatura y ciclos. `/dev/rtc0` visible. |
| Carga | `charging-pd.dtsi` y `charging-userspace/`: termistor USB, protecciones, UPM6720 antes de MT6375/TCPM, carga directa deshabilitada, contratos fijos de 5 y 9 V. `charge_behaviour` permite inhibir la carga. | Cargador directo a 9 V/2 A negociados, hasta 2,58 A netos en batería. Servicio activo tras reinicio. |
| USB‑C y hub | `usb-c-host.dtsi` habilita MTU3 OTG, xHCI y cambio de rol vía TCPM. `usb-2-only.dtsi` aísla el PHY SuperSpeed. El rol de datos host se negocia conservando el rol eléctrico sink. | Consola ACM en imágenes de dispositivo, carga PD a través del hub. Pendrive, lector y Ethernet enumeraron con cortes. Pendientes estabilidad, USB‑C de datos, SD del hub y HDMI/DP Alt Mode. |

Para cada prueba nueva anotar imagen, configuración, evidencia y lo que quede
pendiente antes de subir el estado a verificado.

## Sensores y audio en prueba

- **Hall de tapa.** `sensors.dtsi` activa el nodo `gpio-keys`. El GPIO1
  usa polaridad activa baja y debounce de 100 ms. El evento esperado es
  `EV_SW/SW_LID`. Se prueba el evento de entrada sin activar suspensión.
  Acelerómetro y giroscopio requieren identificar los sensores publicados
  por el firmware y su transporte antes de habilitarlos.
- **Micrófonos.** `audio-capture.dtsi` habilita AFE MT6897, MTKAIF/ADDA,
  códec MT6368 y VAUD18. Las tres entradas descritas por Lenovo usan
  acoplamiento directo (`mic-type=3`). Hay que identificar los dos
  micrófonos superiores probando la respuesta de cada entrada física.
  Ajustes relevantes: multiplexores ADC/PGA, ganancia de preamplificador
  y rutas de captura UL0.
- **Parlantes.** `audio-full.dtsi` añade I²C6, ETDM4 y los cuatro AW88394
  compatibles con el driver AW88395. Direcciones 0x34–0x37, GPIO78–81 de
  reset y GPIO82 para seleccionar el ACF. Los perfiles ACF provienen de
  `/vendor/firmware` y la resistencia de `persist/factory/aw_cali.bin`
  de esta misma unidad, leído en solo lectura. El límite por falta de
  calibración que aplica el driver se conserva. El mapa físico izquierdo
  y derecho se verificará con un tono de nivel bajo por ranura.

La captura de LineageOS confirma `icm4n607_acc`, `icm4n607_gyro` y
`tcs37013_als`. El módulo Android `sensorhub.ko` importa funciones de
mailbox/IPI y memoria reservada de SCP. El árbol de Lenovo define el SCP
MT6897 y sus buzones, y el `mtk_scp` de este kernel carece de un compatible
para ese SoC. La rotación y la luz ambiental quedan pendientes del
transporte SCP y su exposición por IIO. El nodo Hall ya se registró en
Arch como `gpio-keys` con capacidad `SW_LID`.

La primera imagen de captura llegó al AFE y al códec, pero el driver de
máquina rechazó la ausencia de `audio-routing` con `-EINVAL`.
`audio-capture.dtsi` conserva ahora una ruta dummy para esa prueba.

### Audio validado con `sensors-audio`

- ALSA registró `TB375FC`: DL0/DL1 (PCM 0/1) y UL0/UL1 (PCM 2/3).
  Los cuatro amplificadores reportaron ID `0x2049`. GPIO82 seleccionó
  `aw883xx_acf_yc.bin` y MTKAIF calibró fases 0/1/1, ciclos 3/3/3.
- La carga automática usa `audio-userspace/` y
  `tb375fc-audio.service`. El servicio carga `snd-soc-aw88395`
  explícitamente porque el módulo instalado carece del alias OF.
  Restaura la calibración privada en los controles `AmpN Calib` y
  deja en 0 dB la atenuación adicional de los cuatro amplificadores antes
  de abrir los parlantes. El volumen general se ajusta desde PipeWire.
- Los tonos individuales confirmaron ranuras 1 y 3 a la izquierda y
  2 y 4 a la derecha. Se oyó separación física arriba/abajo. Queda
  pendiente rotular qué ranura corresponde a cada esquina.
- UL0 toma ADC L/R por MTKAIF, con PGA L en AIN0, PGA R en AIN2 y ambos
  preamplificadores a 12 dB. Una captura estéreo S16_LE a 48 kHz entregó
  96.000 tramas y señal en ambos canales. AIN0 y AIN2 son dos
  micrófonos distintos, los mismos que usa el `audio_device.xml` de
  Lenovo; AIN3 no tiene nada conectado. Queda por asociar cada uno con
  su orificio.
- `audio-userspace/usr/share/alsa/ucm2/conf.d/TB375FC/` tiene el perfil
  con el que PipeWire ofrece parlantes y micrófonos. Sube los
  preamplificadores a 24 dB.
- El códec espera 100 ms al abrir la captura: la polarización y la
  corrección de continua tardan hasta 90 ms, y la grabación empezaba con
  un chasquido casi a plena escala. Con la espera el pico inicial queda
  en el ruido de fondo.
- Para instalar el overlay de audio por tar, conservar los propietarios
  y permisos de directorios con `--no-same-owner --no-overwrite-dir`.

## Comparación del hub con LineageOS

La [guía del hub USB‑C](HUB-USB-C.md) describe el perfil activo, las
rutas de código y el fallo de reconexión en caliente.

Las capturas se toman por ADB inalámbrico, con un accesorio por vez.
Se cotejan `dumpsys usb`, los dispositivos en `/sys/bus/usb/devices`,
`sm list-volumes all`, el enlace de red y `dumpsys display`.

- Hub alimentado: USB 2.0 a 480 Mb/s, tablet sink y host de datos.
  Aparecen los hubs 214b:7260, Ethernet 0bda:8152 y lector 1908:0226.
- USB-A: el Verbatim 18a5:0302 montó en 1-1.4.
- USB-C de datos: el mismo Verbatim montó en 1-1.2.1 con adaptador;
  el conector del adaptador ocupó físicamente el espacio del cargador.
- Ethernet: portadora activa, 100 Mb/s full dúplex y DHCP.
- Prueba en Arch: `usb-2-threshold.dtsi` restaura el umbral de
  desconexión USB2 de Lenovo (`mediatek,discth = 9`). Se escribe en
  ACR6[7:4] mediante el driver XSPHY. Se conserva el resto de la
  configuración del perfil USB2 para medir el efecto del umbral.
- Ranura microSD: Lineage informó el disco 8:48 y mostró una notificación
  de detección. No reportó un volumen público montado con esa tarjeta.
  Se dejó el contenido intacto.
- HDMI: Lineage anunció un monitor externo a 1920×1080 y 60 Hz.
  Este trayecto usa DisplayPort Alt Mode y requiere integrar en Arch
  el selector USB/DP del MT6897, el redriver y la salida DRM/DP.

En Arch, la imagen `audio-usb-threshold` sostuvo la topología USB y los
mismos números de dispositivo durante la ventana de 30 s. El Verbatim de
7,5 GiB apareció como disco y dos lecturas directas de 4 MiB dieron el
mismo SHA-256 con carga PD activa. Este ensayo valida el USB-A del hub.
USB-C de datos, transferencia Ethernet y tarjeta del hub siguen
pendientes en Arch. El monitor de Lineage detectó señal, pero el
usuario vio negro en la primera comprobación visual.

## Mesa y preparación para KWin

Mesa 26.3.1-2 en Arch detectó `Mali-G615 MC6 (Panfrost)` en EGL GBM
y surfaceless con OpenGL y OpenGL ES 3.1. El conector MediaTek `DSI-1`
aparece conectado por KMS a 2944×1840 con modos de 144/120/60/30 Hz.
`vulkaninfo --summary` enumeró la Mali mediante PanVK 1.4.363 con
`PAN_I_WANT_A_BROKEN_VULKAN_DRIVER=1` aplicado solo a ese proceso.
El paquete oficial exige esa opción en v11 y advierte que PanVK es
experimental en esta configuración. Para KWin la ruta a probar es
DRM/KMS de MediaTek y EGL/GBM con Panfrost, comprobando el renderer
durante una sesión Wayland real. Plasma y la prueba de suspensión
quedan para la etapa siguiente.

## Plasma Desktop y energía

El DVFS de CPU usa `CONFIG_ARM_MEDIATEK_CPUFREQ_HW=y` y el driver
`mtk-cpufreq-hw` con `schedutil`. Las políticas corresponden a CPU 0–3,
4–6 y 7. Los límites que informa el kernel son 480–2200, 400–3200 y
400–3350 MHz, respectivamente. Una carga breve por clúster mostró subidas
a 2200, 2900 y 3100 MHz y bajadas al retirar la carga. Se conserva la
política de fábrica del kernel, incluidos los límites térmicos existentes.

El panel ofrece cuatro modos fijos y el conector DSI carece de
`vrr_capable`. La primera prueba usó 45 s de inactividad Wayland
antes de bajar a 30 Hz y volvió a 120 Hz con la actividad.
Ambos modos usan el mismo reloj de píxel y cambian el porch vertical.
Esta política usa la inactividad que informa el compositor. El monitoreo
de redibujos y el cambio sin modeset quedan como trabajo de kernel.

### Escritorio validado

- Se instaló Plasma Desktop 6.8.3 con KWin Wayland, SDDM Breeze, Dolphin,
  Konsole, KScreen, PowerDevil, PipeWire/WirePlumber y Plasma Keyboard.
  La actualización de paquetes conservó `linux-aarch64` y los paquetes
  `linux-firmware*` del sistema de pruebas. La sesión inicia con `alarm`
  y autenticación local en SDDM. El teclado táctil se selecciona en
  `kwinrc`, grupo `Wayland`, con
  `InputMethod=/usr/share/applications/org.kde.plasma.keyboard.desktop`
  y `VirtualKeyboardEnabled=true`.
- `org.kde.KWin.supportInformation` confirmó composición OpenGL ES por
  EGL con `Mali-G615 MC6 (Panfrost)`. La escala elegida por Plasma fue
  220 % y el modo activo de la política es 120 Hz.
- El servicio de usuario confirmó 30 Hz por inactividad y el regreso a
  120 Hz al tocar. Cada transición produce un negro de aproximadamente
  medio segundo por el cambio de modo. Ajustar el tiempo y los modos en
  `tb375fc-refresh.service`. Para suspender la política en la sesión,
  ejecutar `systemctl --user disable --now tb375fc-refresh.service`.
- Tras actualizar systemd, un getty que arrancó en ttyGS0 sin enlace
  mantuvo el bloqueo de consola de PID 1. Ahora un timer arranca el
  getty solo con el UDC en estado `configured` y lo detiene al
  desconectar. El override `mediatek,force-vbus` se aplica cuando
  arranca el gadget y se limpia al volver a host.

La imagen firmada `plasma-usb-console` recuperó la enumeración con
el cable directo a la PC. La UDC llegó a `configured` y se verificó
una sesión de consola real con el getty condicionado, SDDM activo y
los seis hashes de OrangeFox actualizados.

### Transición de frecuencia sin apagar el panel

En el perfil NT36532 de 120/60/30 Hz coinciden el reloj de píxel,
las temporizaciones horizontales y el comando de frecuencia del panel.
La diferencia está en el porch vertical (26/2076/6176 líneas).
El modeset DRM original reconfiguraba la cadena DSI y producía el negro
visible. Una transición sin corte requiere una ruta atomic específica
para modos compatibles que aplique el porch en ambos enlaces DSI
sin apagar el panel, sincronice el cambio al borde de cuadro y mantenga
la temporización vblank que usa KWin. El perfil de 144 Hz cambia reloj
y queda fuera de la prueba de cambio rápido.

### Cambio rápido validado y ajuste del indicador

El módulo `mediatek-drm` incorpora `seamless_vfp` para el camino de
dos DSI de la TB375FC. El modo atomic normal queda para cambios de
resolución, relojes, conectores y estados de encendido. Para reproducirlo,
compilar los módulos usando la configuración de la imagen activa y
usar `plasma-userspace/etc/modprobe.d/50-tb375fc-vfp.conf` con el módulo
nuevo. La prueba midió ~119,4 → ~29,8 → ~119,4 Hz por vblank. En la
repetición con una ventana arrastrada no se vio parpadeo.

- Automático: `tb375fc-refresh.service` usa 120 Hz con actividad y baja a
  30 Hz tras 2 s de inactividad. Usa 60 Hz durante la reproducción detectada
  por MPRIS en Firefox, Chromium, mpv o VLC. MPRIS también informa audio
  reproducido en los navegadores. Con el módulo `mediatek-drm` actualizado
  y `seamless_vfp=1`, los tres modos pueden cambiar solo el porche vertical
  si coinciden el reloj, las demás temporizaciones y la ruta activa de DSI.
- Manual: pausar el servicio con
  `systemctl --user stop tb375fc-refresh.service` y elegir
  `kscreen-doctor output.DSI-1.mode.2944x1840@30` o
  `kscreen-doctor output.DSI-1.mode.2944x1840@120`.
  Volver al automático con `systemctl --user start tb375fc-refresh.service`.
- Se probó la escala entera de 200 % en lugar del 220 % inicial. Se
  puede modificar en Pantalla y monitor. La muestra en reposo mostró
  más del 99 % de CPU ociosa, sin evidencia de saturación sostenida.
- `battery-soc-prc.dtsi` ajusta el escalado al 92 % crudo observado
  cuando el MT6375 marcó `Full` con corriente neta cero. Antes el
  valor de referencia 88 hacía aparecer 100 % con carga todavía en
  curso. Los límites y protecciones del cargador siguen en su driver.
- Instalados `sudo` y `fastfetch` desde los repositorios de Arch ARM.
  La regla `/etc/sudoers.d/50-alarm`, validada con `visudo`, habilita
  `sudo` para `alarm` con contraseña local.
- La huella de esta unidad está descrita por Lenovo como Goodix en SPI1
  con `goodix_tee`. Queda pendiente el transporte y la interfaz con
  el servicio biométrico. La rotación aún depende del SCP y de IIO.

El perfil firmado `battery-soc-prc` arrancó con el valor 92, el módulo
`seamless_vfp=Y` y el perfil de OrangeFox verificado. Con el cable directo
a la PC, TCPM informó 5 V y capacidad anunciada de 3 A. En la comprobación
posterior, la batería registró +352 mA netos a 4,336 V, con SOC crudo 92.
Queda comprobar el recorrido del indicador durante una descarga.

Para el botón se aplicó `plasma-userspace/configure-power-button.sh`
como usuario `alarm`. PowerDevil usa la acción 128, alternar DPMS,
y solicita bloqueo antes de apagar. El usuario confirmó el apagado
mediante pulsación corta. Quedan por medir el consumo con pantalla
apagada y la suspensión; el estado de suspensión expuesto es `s2idle`.

### Teclas de volumen y descarga

El botón de subir volumen se publica por el PMIC MT6363. El de bajar
volumen está en el keypad MT6897 (registro base 0x1c00e000). El overlay
`volume-down.dtsi` habilita ese nodo y `board.config` integra
`CONFIG_KEYBOARD_MT6779=y`, con el fallback previsto en el DT. El
mapa de Lenovo usa fila 0, columna 0, `KEY_VOLUMEDOWN` (114) y
32 ms de debounce.

Se instaló BlueDevil para la bandeja de Plasma. Wi‑Fi sigue administrado
por iwd; el estado del enlace se comprueba con `iwctl station wlan0 show`.

La imagen con keypad registró `mt6779-keypad`. Evdev capturó cuatro
pulsaciones completas de `KEY_VOLUMEDOWN` y KDE mostró su indicador.
La calibración anterior mostró 99 % cuando Lineage mostraba 92 %.
El perfil `volume-raw-battery` usa una escala 100/100 para presentar
el valor crudo, igual que Lineage. El estado del cargador se consulta
por separado. Un fin de carga puede conservar un porcentaje inferior
a 100 si el medidor entrega ese valor.

#### Regresión de las tres teclas en el perfil DRM 7.3.6

El preprocesado del DTS sin `-undef` expandió el macro `linux` a
`1` en `linux,keymap` y en los dos `linux,keycodes`. Por eso los
drivers `mt6779-keypad` y `mtk-pmic-keys` rechazaron el árbol con
`-EINVAL`. El perfil `usb-c-dp-drm-7.3.6-keys` recompila el mismo
DTS con `-nostdinc -undef -D__DTS__`. El diff del DTS también
muestra los nombres corregidos de dos propiedades del interruptor
de tapa. La imagen firmada conserva la configuración DRM y se
instaló en B con respaldo de la imagen anterior.
Tras reiniciar, ambos controladores se registraron correctamente
y evdev capturó pulsación y liberación de `KEY_VOLUMEDOWN` (114),
`KEY_VOLUMEUP` (115) y `KEY_POWER` (116).

#### Teclado y touchpad del conector de tres pines

El perfil anterior dejaba UART3 (`0x11004000`) deshabilitado. El DTS
de la TB375FC ya describe el accesorio como
`lenovo,tb375fc-pogo-keyboard` con GPIO 26 de detección, 61 de
alimentación, 71 de habilitación de transmisión y 40 de wake.
El controlador `drivers/input/keyboard/oneplus-pogo-kbd.c` ya
incluye la variante Lenovo para el bus de datos de un solo hilo.

El perfil firmado `usb-c-dp-drm-7.3.6-pogo` agrega
[`pogo-keyboard.dtsi`](pogo-keyboard.dtsi) a la imagen que restauró
los botones. Tras reiniciar con el accesorio conectado, el
controlador confirmó el acople y registró `Lenovo Keyboard Pack`
y `Lenovo Keyboard Pack Touchpad`. Los dos controladores de los
botones también se registraron.
El usuario confirmó escritura, movimiento del cursor y clic.

Los LED de silencio y de micrófono los maneja el microcontrolador del
teclado por el mismo bus, sin GPIO del SoC: parámetros `0x28` y `0x29`,
junto al `0x27` de mayúsculas. Los valores salen del servicio de teclado de
Lenovo. El parche 0007 los expone como `pogo-keyboard::mute` y
`pogo-keyboard::micmute`. PipeWire silencia por software y no activa los
disparadores de audio del kernel, así que
[`tb375fc-mute-leds`](plasma-userspace/usr/local/bin/tb375fc-mute-leds)
sigue la salida y el micrófono predeterminados:

```bash
systemctl --user enable --now tb375fc-mute-leds
```

El usuario confirmó que los dos LED funcionan.

La tecla de arriba a la izquierda manda el uso `AC Back` y el teclado no tiene
Esc. El parche 0008 la entrega como `KEY_ESC`.

### Consumo con pantalla apagada

La medición se hizo desenchufada, tomando voltaje y corriente de
`mm8013` una vez por segundo. La primera orden DPMS no mantuvo
`active=0` y se descartó. Con el botón físico se verificaron el
apagado del CRTC y `bl_power=4`. `actual_brightness` conservó el
nivel programado de 75 y por eso se usó el estado del CRTC y
`bl_power` para distinguir las dos fases.
La mediana fue 3,75 W con pantalla encendida y 1,04 W en el tramo
apagado de la misma captura. Otra ventana estable de 24 muestras
apagada dio 0,87 W con un teclado Bluetooth enlazado y Wi‑Fi activo.
`iw dev wlan0 get power_save` confirmó el ajuste estándar activado.
Los controles experimentales `runtime-pm` y `deep-sleep` del MT7921
SoC quedaron en su valor predeterminado 0. Esta prueba mide DPMS,
no suspensión.

Tras grabar `volume-raw-battery`, el registro MM8013 0x2c devolvió
0x005b y tanto sysfs como UPower publicaron 91 %. OrangeFox verificó
los seis hashes. Se mantuvo `seamless_vfp` y el teclado de volumen.

El sondeo de reposo mostró entradas WFI pero cero usos de `cpu-off-l`
y `cluster-off-l` en CPU0, con 28.006 y 308.441 rechazos, respectivamente.
MCUPM tiene driver asociado. El siguiente diagnóstico es verificar el
estado que reporta su firmware y el retorno PSCI en esta variante PRC.
El kernel expone `s2idle` y `iw phy phy0 wowlan show` devolvió
EOPNOTSUPP. Durante la suspensión el enlace se corta; vuelve unos 4 s después.

### Suspensión

El primer intento falló con `mtu3 11201000.usb: ip sleep failed`. Con el
gadget enlazado, `mtu3` baja D+ para suspender y luego espera un estado
que su controlador solo alcanza con D+ activo. El gancho
`suspend-userspace/usr/lib/systemd/system-sleep/tb375fc-usb-gadget`
desenlaza el gadget antes y lo enlaza al volver; la consola serie se
cierra y hay que iniciar sesión otra vez. Corregir `mtu3` lo haría
innecesario.

Con el USB desenlazado, `rtcwake -m freeze` durmió 15 s y
`systemctl suspend` 25 s; la alarma del RTC los despertó a la hora
pedida. Volvieron Wi‑Fi, sensores, pantalla y USB. Después Plasma la
suspendió por su cuenta y el botón de encendido la despertó a los 46 s.

El 29 de diciembre de 2026 la tablet se colgó tres veces al dormir. El
registro de la tercera quedó en ramoops: un SError al despertar, en
`genpd_resume_noirq` → `scpsys_power_on`, tras escribir la primera
compuerta del dominio `cam-main`. Linux enciende ese dominio en cada
despertar, aunque nadie use la cámara, y sus registros necesitan el reloj
`cam` (`CLK_CFG_21`, bit 7). Con ese reloj cerrado, la escritura es un
error de bus.

Se comprobó cerrándolo a mano antes de dormir: el driver anterior dio el
mismo error al primer intento. `tb375fc-camera.c` retiene ahora el reloj
desde que se suspende hasta que los dominios vuelven a quedar apagados.
Linux los apaga después de `resume`, así que soltarlo ahí es temprano.
Con el cambio despertó 9 de 9 veces con el reloj cerrado, también después
de usar las dos cámaras y de decodificar video.
Después durmió 10 minutos seguidos con Firefox abierto y la despertó la
alarma. Enchufada a la PC, la batería ganó 55 mAh en ese tiempo, unos
330 mA. El consumo dormida sin cable sigue sin medirse.

De los otros dos cuelgues no hay traza, así que atribuirlos a lo mismo es
una inferencia. Tampoco se sabe qué cerró el reloj con el driver anterior:
usar la cámara o decodificar un video no bastó en la prueba.

Para depurar, `console_suspend=N` conserva los mensajes, pero hace que el
kernel cambie de consola virtual al dormir. KWin pierde la pantalla y se
cierra con SIGSEGV en casi cada despertar; hay que volver a `Y`.

### Cortes de Wi‑Fi en reposo

Se registró un corte iniciado por la tablet con motivo 4. Tras 30 s sin
tráfico mac80211 consulta al punto de acceso y desconecta si 2 tramas
seguidas quedan sin confirmar, algo posible con señal débil. Es la causa
probable, no reproducida.
`wifi-userspace/etc/modprobe.d/tb375fc-wifi-tolerance.conf` sube el
límite a 10 y conserva el ahorro de energía 802.11.

### Rotación de Plasma y diagnóstico Wi‑Fi

Se instaló el acceso **Pantalla horizontal** en el lanzador de Plasma,
con acciones para las dos orientaciones verticales y la invertida.
Desde una terminal de la sesión también se puede usar
`tb375fc-rotate left`, `tb375fc-rotate right` o `tb375fc-rotate normal`.
Se comprobó el cambio de geometría de 1472×920 a 920×1472 y la vuelta
a horizontal. El cambio se limita a la salida interna DSI-1.

Para rotación automática se localizó el código de Lenovo en
`drivers/misc/mediatek/sensor/2.0/sensorhub`: primero debe funcionar
la notificación READY de SCP, luego los dos canales IPI de control y
notificación, y finalmente el FIFO de memoria compartida para publicar
el acelerómetro por IIO. Arch aún carece de atributos `in_accel_*` en
esta unidad. Una matriz de orientación de udev solo se puede validar
cuando existan muestras reales. [Código de referencia de Lenovo](https://github.com/mt8792/android_kernel_lenovo_mt8792-modules/tree/6.1.138/drivers/misc/mediatek/sensor/2.0/sensorhub)

La captura Wi‑Fi mostró intentos de autenticación sin respuesta antes
de DHCP. El punto de acceso anuncia SAE y PSK. Se probó temporalmente
deshabilitar SAE y se restauró el archivo original de iwd al terminar.
Se conservó el acceso por consola USB.

El apagado completo con diez segundos de espera recuperó la asociación
en 5 GHz. Se agregó una parada ordenada a las unidades de los radios
para que iwd y BlueZ liberen sus interfaces antes de descargar los
módulos, con Bluetooth antes de Wi-Fi. En el reinicio normal de prueba,
el journal confirmó la parada de ambas unidades y Arch recuperó la IP
y el acceso por SSH. Ambos servicios volvieron a quedar activos y el
ahorro de Wi-Fi siguió habilitado. La bandeja de Plasma todavía carece
de integración con la gestión de red actual por iwd.

### Icono de Wi‑Fi de Plasma

Se instaló `plasma-nm` y se habilitó `NetworkManager.service`.
La configuración de `plasma-userspace/etc` mantiene iwd como backend
y conserva sus perfiles y su lógica de conexión automática.
En `/etc/iwd/main.conf`, cambiar `[General] EnableNetworkConfiguration`
de `true` a `false` entrega DHCP y rutas a NetworkManager. Se conserva
systemd-resolved para DNS. La unidad de NetworkManager se ordena después
del servicio del radio y de iwd. La política de ahorro de Wi‑Fi sigue
habilitada.

Para aplicar en otra instalación, instalar `networkmanager` y
`plasma-nm`, copiar los dos archivos de configuración de
`plasma-userspace/etc`, ajustar iwd y, desde una consola local,
ejecutar `systemctl daemon-reload`, `systemctl restart iwd` y
`systemctl enable --now NetworkManager`. Volver a iniciar sesión en
Plasma o reiniciar `plasma-plasmashell.service` desde la sesión de
usuario. En esta tablet se verificaron la asociación, SSH, DNS,
`power_save: on` y el registro de `org.kde.plasma.networkmanagement`
en la bandeja.

### Captura del acelerómetro y del lector de huellas en Lineage

La prueba de Lineage con Aphelion 6.1.183 identificó el acelerómetro
`icm4n607_acc` y registró muestras reales en `dumpsys sensorservice`.
El acelerómetro y el giroscopio se exponen a Android por
`/dev/hf_manager`. El controlador SCP usa el nodo `scp@1c400000` y
las interrupciones de mailbox 747–750 del GIC. El arranque confirmó
`secure_access_scp` y `secure-dump` habilitados antes del evento
`SCP_EVENT_READY`. El aviso sobre `IPI_IN_SCP_READY_0` también
aparece en el arranque funcional, por lo que ese aviso por sí solo
no identifica un fallo.

El mapa observado en la unidad de 12 GiB reserva 128 KiB desde
`0x8ed00000`, 8.800 KiB de memoria compartida desde `0x8f000000`
y 11.264 KiB desde `0xbf300000`. Aphelion mapea también el segmento
de firmware desde `0xbfa00000`, dentro de la última reserva.
En Arch 7.3.5 se comprobaron dos dispositivos IIO, MT6363 y
`thermal-sensor-usb-conn`, y la ausencia de acelerómetro. El paquete
`iio-sensor-proxy` ya está instalado. El primer hito del port es
obtener READY con las reservas y el arranque seguro del coprocesador
y después validar las muestras antes de habilitar la rotación desde
la configuración de pantalla de Plasma.

El DTB activo de Arch reserva `0xbf600000–0xbfdfffff` para VCP.
En Lineage, VCP está en `0xbeb00000–0xbf2fffff` y SCP ocupa
`0xbf300000–0xbfdfffff`. La reserva de VCP de Arch se superpone
con SCP, incluido el segmento de firmware de Lineage en
`0xbfa00000`. Antes de arrancar SCP hay que verificar qué
direcciones entregan LK y el firmware seguro en B. El mapa de
Lineage por sí solo no permite reasignar VCP para Arch.

El lector lateral de huellas es O-Film Goodix GF3956. Lineage inicia
el HAL AIDL `IFingerprint/default` y el daemon Goodix. El DT de
referencia declara `mediatek,finger-goodix` en SPI1, CS0, a 8 MHz,
y `mediatek,goodix-fp` con reset GPIO134, IRQ GPIO8 y alimentación
de 3 V. El nodo de Android es `/dev/goodix_fp`. La ruta SPI se
declara como `goodix_tee`, así que para un port a Linux hay que
verificar qué operaciones delega al entorno de ejecución seguro
antes de evaluar un backend para fprintd. Se capturaron servicios,
controladores y metadatos del hardware. No se consultaron huellas
ni datos de inscripción.

Se verificó el mapa con `scripts/check-scp-layout.py` sobre los DTB
capturados de OrangeFox A y B y sobre el DTB activo de Arch. Los tres
coinciden en el intervalo de VCP y ninguno reserva los dos intervalos
SCP bajo 0x90000000. El conflicto aparece también en A cuando se
arranca recovery. El VCP figura deshabilitado en el DTB de Arch,
pero eso solo indica que Linux no enlaza su driver. El verificador
también pasó sobre un DTB de prueba con las tres reservas de Lineage.
Su resultado positivo comprueba el mapa fijo, no el estado del
firmware ni su autorización para arrancar SCP.

#### Reservas del slot A en la imagen de Arch

El 29 de diciembre de 2026 se comparó el DTB incluido en la imagen EFI
de Arch con el que usa LineageOS desde A. El de Arch conservaba las
reservas de LK B, pero GRUB está en `boot_a` y arranca con LK A. Once
zonas que LK A reserva, 60 MiB en total, figuraban como RAM común:
SCP, VCP (`0xbeb00000`), APU, ADSP, CCU y tablas de la GPU. La reserva
anterior de VCP en `0xbf600000` quedaba dentro del firmware del SCP.
No se había registrado ningún fallo atribuible a esto.

`scripts/merge-lk-reservations.py` agrega las reservas que faltan a
partir del FDT privado del slot. Para esta unidad se usó con
`--drop mblock-33-me_vcp_reserved@bf600000`. La imagen se volvió a
enlazar con ese DTB y arrancó. Linux dejó las once zonas fuera de su
RAM y `check-scp-layout.py` aprobó el DTB. Wi-Fi, GPU, la salida de
audio y la decodificación VP9 por VCP funcionaron, sin errores de
kernel nuevos respecto del arranque anterior.

`expdb` muestra que LK A carga y valida el firmware del SCP antes de
entrar a UEFI. Esa lectura corresponde a arranques de LineageOS con el
mismo `boot_a`.

El análisis del `vendor.img` de Lineage confirmó que `libgf_hal.so`
usa `/dev/goodix_fp` y que su biblioteca cliente `libgf_ca.so`
usa `/dev/teei_fp`. El registro de arranque confirma que
`teei_daemon` inicializa Microtrust TEE. El módulo `gf_tee.ko`
aporta el enlace SPI y depende de `spi-mt65xx` y
`mtk_disp_notify`. Portear ese módulo por sí solo dejaría
pendiente el cliente seguro. El GF3956 no figura en la lista de
dispositivos de libfprint y no se cambió la configuración de PAM.
[Dispositivos compatibles con libfprint](https://fprint.freedesktop.org/supported-devices.html)

### Diagnóstico de HDMI en Arch

Con el hub y HDMI conectados, TCPM negoció 9 V/2 A y descubrió
DisplayPort SVID `0xff01`, modo 1, VDO `0x00000c05`. El rol de
datos observado fue dispositivo y el eléctrico, consumidor.
El modo del hub permaneció inactivo incluso al cargar
`typec_displayport`. El kernel solo registró DSI-1 en DRM.

Se compiló un DTB de diagnóstico con `usb-c-dp-discovery.dtsi`,
aplicado después de `usb-c-host.dtsi`. Declara la capacidad local
DisplayPort y agrega a I²C7 el FSA4480 de dirección 0x43 para AUX/SBU.
Se comprobaron el VDO y los enlaces recíprocos del grafo en el DTB.
La prueba fue de compilación. Queda integrar el selector de carriles
de 0x10005600 y el trayecto de imagen MT6897 con DP_INTF
(0x1400b000), DPTX (0x11e10000) y un conector DRM capaz de leer EDID.
El selector de Lenovo usa el bit 18 para orientación y el 19 para
cuatro carriles. [Selector de USB y DisplayPort de Lenovo](https://github.com/mt8792/android_kernel_lenovo_mt8792-modules/blob/6dc0f94cc230f0853adb7a7d00a579f7b8ca16c4/drivers/misc/mediatek/typec/mux/usb_dp_selector.c)

El perfil `usb-c-dp-discovery` se recompiló sobre
`volume-raw-battery` y se grabó solo en `boot_b`. Se verificaron
la firma AVB, la lectura completa de la partición y los seis hashes
del perfil. La imagen anterior quedó respaldada. Tras reiniciar,
Arch volvió por SSH, registró el SVID local `ff01` en `port0.0`
y enlazó el FSA4480 con su driver I²C. DRM sigue mostrando DSI-1
como única salida. La siguiente prueba mide la negociación al
conectar el hub y el monitor.

Con el monitor conectado, el hub anunció DisplayPort pero la tablet
quedó inicialmente en rol de datos dispositivo. Se cargó
`typec_displayport` y se solicitó el cambio de rol con
`echo host > /sys/class/typec/port0/data_role` como root.
TCPM completó DR_SWAP, Enter Mode y DP Configure. Se verificó
`active=yes`, asignación D (dos carriles) y `hpd=1`, conservando
9 V/2 A como consumidor. La negociación funciona por solicitud
manual. DRM todavía publica solo DSI-1 y el monitor quedó negro.
Falta integrar el selector de carriles y el trayecto DP del MT6897.

El perfil `usb-c-dp-lanes` añade el selector MT6897 al puerto
SuperSpeed mediante `usb-c-dp-lanes.dtsi`. Se compila con
`CONFIG_TYPEC_MUX_MT6897_USB_DP=m`, se instala el módulo
`mt6897-usb-dp.ko` para el mismo release y se ejecuta `depmod`.
El módulo usa el mapa del controlador de pines y solo actualiza
los bits 18 y 19 del registro 0x600.

La imagen se firmó, grabó en B y verificó por lectura y por los
seis hashes del perfil. Arch arrancó con el hub conectado y enlazó
el selector. Se verificó orientación inversa y asignación D con
valor `0x00040000`. Al seleccionar C temporalmente, el registro
pasó a `0x000c0000`. Al volver a D recuperó `0x00040000` y
HPD siguió en 1. El monitor todavía carece de un conector DRM.

El DPTX de Lenovo programa la polaridad AUX dentro del transmisor
en 0x360c bit 15 y 0x3680 bit 0 además del FSA4480. Esa configuración
debe acompañar la prueba de AUX en ambas orientaciones. El dominio
`MT6897_POWER_DOMAIN_DP_TX` ya figura en el kernel con control
0xeb4. Falta integrar el transmisor con ese dominio y validar su
inicialización frente a la variante de Lenovo antes de leer el
DPCD y EDID. Después queda unir DP_INTF al pipeline DRM con HDMI
conectado por el hub.

El perfil `usb-c-dp-aux-test` añade DPTX y su dominio de energía
al DTB de `usb-c-dp-lanes`. Fue firmado, grabado en B y verificado
por lectura. El módulo de prueba es `mtk_dp.ko`, compilado para
`7.3.5-tb375fc`. En la imagen de diagnóstico se carga a mano
después de confirmar `active=yes` y `hpd=1`. Se usa
`aux_test_orientation=1` para conector normal y `2` para inverso.
Al terminar la prueba de lectura, el módulo apaga el transmisor.

La secuencia inicial agotó el tiempo de espera tanto con polaridad
normal como inversa. Con la inicialización PHY de MT6897, el timeout
AUX de Lenovo y el HPD del USB-C aplicado al transmisor se pudo leer
DPCD 1.4 y el bloque base de EDID del Samsung C24F390. El bloque pasó
la validación de firma y checksum y declara 1920×1080 a 60 Hz.

Con `phy_mtk_dp` cargado, el parámetro adicional
`aux_test_pattern=1` entrena el enlace y activa las barras del
generador DPTX. El registro confirmó entrenamiento con dos carriles
a HBR2 y activación del patrón de 1920×1080. Al quitar el módulo
se apaga el generador. Este modo todavía carece de una salida
de escritorio en DRM.

El usuario comprobó que el patrón de 1080p dejó el Samsung en negro.
El mismo monitor despertó al conectar el teléfono. Al descargar y
volver a cargar el transmisor, el proveedor PHY dejaba un lookup
obsoleto y el segundo probe provocó un oops. Se corrigió
`phy-mtk-dp.c` para retirar ese lookup antes de liberar el PHY.
La recarga requiere validar el módulo corregido tras un arranque
limpio. La siguiente variante de patrón usa 720p y registra el
estado de los carriles después de activar el generador.

Se comprobó que el PHY corregido permite recargar el transmisor.
El patrón de 720p también dejó el monitor negro. Después de
habilitarlo, DPCD devolvió `77 00 01 00 00 00`, con los dos carriles
entrenados y alineados. El reloj `dp` indicaba 148,5 MHz en Arch,
con cero consumidores activos. La secuencia experimental de M/N
no produjo temporización útil. La comparación pendiente con
Lineage debe hacerse con una imagen visible en el monitor.

Con imagen visible en Lineage, el kernel registró
`mtk_dp_intf_prepare: succesed enable dp_intf clock`, seleccionado
`DP_INTF` como fuente de video y programó 1920×1080 a 60 Hz con
totales de 2200×1125. El transmisor midió un reloj de píxeles de
148 MHz y un reloj DP_INTF de 37 MHz, valores redondeados en la
traza. La ruta externa MT6897 de Lenovo parte de OVL2_2L y llega
a DP_INTF0 pasando por DLO_ASYNC5, DLI_ASYNC2 y las conexiones
de PQ, COMP y MERGE. En Arch el enlace físico permaneció alineado
mientras el monitor seguía negro. Ambas mediciones se hicieron
con el mismo hub y Samsung C24F390.

El perfil `usb-c-dp-intf-test` añade al diagnóstico los registros
de DP_INTF0, sus relojes de motor y salida y el dominio de DIS0.
Selecciona TVDPLL/16 como padre de `dp`, comprueba que da 37,125 MHz
y configura las temporizaciones de 1080p60 medidas en Lineage.
El patrón se genera en DP_INTF0 y DPTX toma esa entrada.
El módulo libera los relojes y restaura el padre anterior al salir.
Se usa el módulo PHY corregido para permitir recargas. Este perfil
prueba la salida del bloque DP_INTF0 con el hub real antes de
conectar un CRTC de DRM. La compilación y la firma son offline,
por lo que la salida del patrón todavía requiere prueba física.

`usb-c-dp-intf-test` se grabó desde Arch en B con respaldo de
la imagen anterior. Tras el reinicio se verificaron el DTB activo,
la consola USB y los seis hashes. Con el hub conectado, Arch
validó EDID, activó el reloj de DP_INTF0 a 37.124.986 Hz y mantuvo
los dos carriles HBR2 alineados después de activar las barras.
DPTX seleccionó la entrada DP_INTF0 y midió un reloj de píxeles
de aproximadamente 148,9 MHz. La lectura del transmisor confirma
temporización, con verificación visual pendiente.

El Samsung siguió sin señal visible durante la prueba de DP_INTF0.
El reloj y la alineación del enlace se mantuvieron. Se descargó
el módulo y se verificó la liberación de ambos relojes de salida
y del dominio DPTX. La integración del flujo de píxeles con un
CRTC de DRM sigue pendiente.

El 23 de noviembre, con el hub alimentado por la tablet y el conector
en orientación normal, el modo DP se activó automáticamente con
asignación D y HPD alto. El módulo original reprodujo la falta de señal
a pesar de leer el EDID y entrenar dos carriles a HBR2.

Se cambió únicamente la llamada de silenciamiento del transmisor para
el perfil experimental MT6897. La secuencia de Lenovo usa el subcomando
SIP `0x21`, repite el comando y el estado en el tercer argumento y pasa
`0xfefd` en el cuarto. Con el módulo nuevo, el registro mostró estado
SIP `0/80` al habilitar video y el usuario confirmó barras visibles a
1080p60 en el Samsung C24F390. El módulo se probó por carga temporal
sobre el mismo DTB. El escritorio todavía expone solo DSI-1.

Para la salida de escritorio, el DT debe separar DP_INTF0 del transmisor
y enlazarlos como componentes DRM. El segundo CRTC necesita la ruta
externa de MT6897, que Lenovo inicia en OVL2_2L y cruza por DLO_ASYNC5 y
DLI_ASYNC2 hasta DP_INTF0. El controlador actual solo describe la ruta
del panel interno. El puente DisplayPort necesita recibir el estado HPD
y la orientación del puerto Type-C al conectar o retirar el hub.

#### Salida de escritorio verificada en Linux 7.3.6

El perfil `usb-c-dp-drm-7.3.6` integra OVL2_2L, DP_INTF0 y DPTX
como salida DRM independiente. El fragmento `usb-c-dp-drm.dtsi`
conecta el puente al puerto USB-C para recibir HPD y orientación.
El controlador conserva la llamada SIP de Lenovo que habilitó el
patrón de prueba.

La imagen firmada se instaló en B con respaldo del kernel anterior.
Primero se comprobó por consola serie que arrancan el panel interno y
el escritorio con DP-1 desconectada. Al sustituir el cable directo por
el hub, TCPM activó DisplayPort con asignación D y HPD alto. Plasma
habilitó DP-1 a 1920×1080 a 60 Hz como réplica de DSI-1 y el usuario
confirmó el escritorio en el Samsung. La verificación cubre video
duplicado con ese hub; audio HDMI, escritorio extendido y otros
adaptadores quedan por probar.

### Cortes de los radios y estado de Bluetooth en Plasma

En arranques anteriores el watchdog de MT7921 SoC registró
`TX stalled` con paquetes pendientes y reinició Wi‑Fi. El parche
local de `mt7921/soc.c` agrega el estado de interrupciones y la
cola RX de TX-free justo antes del reinicio. Se instaló solo el
módulo en `/usr/lib/modules/7.3.5-tb375fc/updates/mt7921soc.ko`,
con respaldo en `/var/tmp/tb375fc-radio/mt7921soc.previous.ko`,
se ejecutó `depmod -a` y se reinició. Este parche permite
diagnosticar otro corte. El mecanismo de reinicio sigue igual.
La primera prueba después del cambio recibió los 120 ecos del
router con Bluetooth encendido.

BlueDevil tenía guardado el adaptador apagado. Se guardó el estado
encendido y se añadió el drop-in de `bluetooth.service` que ordena
el servicio antes de `user@1000.service`. En el apagado el orden
se invierte, lo que permite a BlueDevil guardar el estado antes de
que BlueZ apague el adaptador. El drop-in se validó con
`systemd-analyze verify --man=no`. La prueba con el teclado requiere
la sesión de Plasma iniciada y el accesorio conectado.
[Código de persistencia de BlueDevil](https://github.com/KDE/bluedevil/blob/master/src/kded/devicemonitor.cpp)

La prueba adicional transfirió 24 MiB en cada sentido por SSH y
ambas transferencias completaron. Una conexión SSH nueva agotó
su tiempo de espera durante la carga, pero volvió a responder
después. El journal de esa sesión no registró `TX stalled` ni
`TX diag`. La tablet quedó conectada al Wi-Fi y con el controlador
Bluetooth encendido en SDDM. El corte de TX observado en los
arranques previos todavía necesita una captura del módulo nuevo.

Con Plasma iniciado se volvió a verificar que Bluetooth estaba
encendido. No había accesorios conectados al momento de la lectura.
No se registraron nuevos `TX stalled`, `TX diag` ni errores HCI
de hardware o timeout en ese arranque. Sí hubo una desasociación
local y una reconexión a otro BSSID unos 37 segundos después.
NetworkManager registró `no-secrets` durante la reactivación.
Ese episodio es distinto de los reinicios TX del arranque anterior.

#### Causa de los `TX stalled` y corrección

El 29 de diciembre de 2026 se leyeron los contadores del planificador
DMASHDL (`0x7c026140` y `0x7c026180`) por debugfs. Cada trama EAPOL,
que va por la cola de voz, sumaba una página al grupo 0 y la restaba
del grupo 2. El driver usa un solo anillo de datos y todo se cobra al
grupo 0, pero la tabla del fabricante devuelve las colas de voz al
grupo 2. El tope del grupo 0 es de 512 páginas. En los tres últimos
cortes registrados, los tokens pendientes coincidían con los
descriptores que el WFDMA todavía no había leído.

El parche `0004` de la serie 7.3.6 asigna todas las colas al grupo 0.
El mismo cambio escrito a mano en `0x7c026060` a `0x7c02606c` detuvo la
pérdida antes de compilar. Con el módulo nuevo se enviaron 2000 tramas
CS7 (50 sin respuesta), 1500 tramas de 1400 bytes en otras colas (una
sin respuesta) y 18 segundos de TCP en ambos sentidos. El contador
volvió a cero y no hubo `TX stalled`. Tras un reinicio del chip por
debugfs la red volvió en unos 18 segundos. Falta observar la
estabilidad durante horas. La serie 7.3.5 conserva la tabla anterior.

Los rechazos con estado 1 y 15 en la red de prueba eran otro problema:
la clave guardada en Arch era incorrecta. Al cargarla de nuevo, la
tablet se asoció.
Los seis hashes de B volvieron a pasar. La
[guía para continuar](../docs/history/BUILD.md) documenta fuentes,
compilación, grabación y el punto de partida de cámara.

## Arranque del SCP en Arch, 29 de diciembre de 2026

Con las reservas del slot A en el DTB, el SCP arranca desde Linux. El
módulo de diagnóstico `bringup/scp-probe` lee el estado con `start=0` y
libera el núcleo con `start=1`. No debe cargarse de forma automática.

| Observación | Resultado |
|---|---|
| Antes de liberarlo | Estado, PC y registros generales en cero |
| Reloj `CLK_VLP_SCP` | 26 MHz |
| SMC `0xc2000232(1, 1)` y `0xc2000528(3, 0)` | Ambas devuelven 0 |
| Buzón 1 a los 1,2 s | Pin 25, READY, con `0x200000`; pin 22, registro |
| Medio minuto después | El núcleo sigue activo, sin watchdog |

El PC también vale cero cuando el núcleo duerme, con estado `0xf`. Para
saber si ya fue liberado hay que leer el registro general 1, que pasa a
valer `0x8f000000`. El módulo de diagnóstico usa el PC, así que solo es
fiable en el primer arranque. No se probó la suspensión con el SCP activo
ni volver a ponerlo en reset.

### Acelerómetro, giroscopio y luz por IIO

`bringup/scp-sensors` contiene el controlador del SCP y un módulo que
agrega su nodo al árbol en ejecución. El servicio de
`bringup/sensors-userspace` carga ambos. Se compilan como módulos
externos contra el kernel instalado, igual que `video-overlay`.

El controlador libera el núcleo, espera READY, saluda al centro de
sensores, le indica las seis zonas de memoria compartida y pide la lista.
Respondieron 19 sensores. Tres se exponen por IIO:

| Sensor | Medición |
|---|---|
| `icm4n607_acc` | 9,89 m/s² en Z con la tablet acostada boca arriba |
| `icm4n607_gyro` | Entrega muestras; no se comparó con una referencia |
| `tcs37013_als` | Cambia con la luz; no se comparó con un luxómetro |

`iio-sensor-proxy` 3.9 los detecta sin configuración. En posición
horizontal normal la gravedad cae sobre X, por lo que el nodo lleva una
`mount-matrix` de 90 grados. Con ella coincidieron la orientación
detectada y la rotación de Plasma en las cuatro posiciones.

Cada sensor se enciende con la primera lectura y se apaga a los cinco
segundos sin lecturas. El controlador nunca apaga el SCP: su descarga lo
deja en marcha y la recarga lo reconoce. READY del centro de sensores
llega una sola vez por arranque del SCP.

En el primer reinicio el controlador liberó el SCP y recibió READY, pero
abandonó porque el núcleo no aceptó en 20 ms el pedido de mantenerse
despierto. El límite pasó a 1 s, el del controlador de Lenovo. Con eso
los sensores respondieron sin reiniciar, y en el arranque siguiente el
servicio inició el SCP desde cero en 2 s. Tras una suspensión siguió
respondiendo. El
servicio deja una marca en `/var/lib/tb375fc/sensors-starting` mientras
arranca; si el equipo se cuelga ahí, el siguiente arranque lo omite.
