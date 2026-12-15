> Historical lab record for one 12 GiB PRC unit. Paths and device values are examples. See the [current hardware status](../../README.md) before using it. Earlier camera bus assignments were superseded by the physical ID measurements.

# TB375FC · guía de continuidad del 22 de noviembre de 2026

**Primera tarea:** recuperar los periféricos existentes del perfil de Arch
antes de sumar la cámara. La última imagen experimental arrancó, pero su
DTB dejó deshabilitados SPI2 y los radios. No se grabó nada durante esta
auditoría. La tablet no respondió por USB, ADB, fastboot ni por el SSH
conocido, así que el estado posterior al último registro queda por confirmar.

## Qué cambió desde la guía anterior

| Archivo o artefacto | Cambio comprobado |
| --- | --- |
| `configs/board.config` | Media/V4L2 y OV13B10 integrados al kernel para el ensayo |
| `mt6897-lenovo-tb375fc.dts` | Habilita I²C de cámara y proveedores de clocks. Aún no instancia sensores |
| `drivers/media/i2c/ov13b10.c` | Agrega match OF `ovti,ov13b10`. No confirma que la unidad traiga ese sensor |
| `mt6897-tb375fc-camera.dtsi` y `_test-camera.dts` | Material de referencia y ensayo. El fragmento apunta a recursos aún pendientes |
| `scripts/boot-trial-b.sh` | Cambió a `getvar all` con reintentos y agregó el modo `check` |
| `builds/tb375fc-mainline/experimental-media/signed-camera/boot.img` | Imagen de cámara identificada por SHA-256 `[local digest]`. Verificada la firma y extraído el DTB de la imagen. La sesión previa reportó que arrancó |
| `experimental-media/signed/boot.img` | Otra imagen del ensayo, anterior. Elegí por hash y contenido del DTB, no por el nombre `boot.img` |

## P0 · regresión de periféricos confirmada en la imagen

El DTB incluido en `signed-camera/boot.img` coincide byte por byte
con `experimental-media/tb375fc-diagnostic.dtb`. Comparado con
`private/hdmi/usb-c-dp-intf-test.dtb` bajo
`builds/tb375fc-mainline`, los siguientes nodos pasaron de
`okay` a `disabled`.

| Función afectada | Nodo bajo `/soc` |
| --- | --- |
| Táctil Novatek | `spi@11012000` |
| Wi‑Fi / connsys / Bluetooth | `wifi@18000000`, `consys@18001000`, `bluetooth@18800000` |
| TCPC y carga / bus de batería y AUX | `i2c@11f01000`, `i2c@11d02000` |

También se perdieron habilitaciones del perfil anterior para DSI,
GPU, audio y tecla de bajar volumen. El árbol todavía contiene
`touchscreen@0` y la configuración del kernel conserva
`CONFIG_TOUCHSCREEN_NOVATEK_NVT_SPI=m`. Con SPI2 deshabilitado, el
controlador no enumera el táctil y recargar el módulo no lo corrige.
La falta de `wlan0` se registró en la sesión previa. El efecto de los
otros cambios se debe medir al recuperar acceso.

**Próxima prueba:** usar como base el DTS preprocesado conocido
`builds/tb375fc-mainline/private/hdmi/usb-c-dp-intf-test.pre.dts`.
Agregar solo el cambio de cámara y conservar todos los fragmentos
anteriores. `scripts/build-native-arch.sh` agrega únicamente los
overlays que recibe. La base generada por `early-dts.py` deja
recursos apagados deliberadamente durante el diagnóstico temprano.
La compilación puede terminar aunque no se hayan reaplicado esos overlays.

Antes de grabar, comparar el DTB contra el perfil conocido con
`fdtget -ts <dtb> /soc/spi@11012000 status` y el mismo comando para
los radios y buses de la tabla. Comprobar el hijo
`/soc/spi@11012000/touchscreen@0` y que el DTB auditado está en
la **imagen firmada final**. Tras reiniciar, confirmar el DT activo,
el dispositivo en `/sys/bus/spi/devices` y los eventos en
`/dev/input`. Si SPI enumera pero falta el driver, recién entonces
revisar `modprobe -n -v novatek-nvt-spi`, configuración de blacklist,
`modinfo -F vermagic novatek-nvt-spi`, firmware en
`/usr/lib/firmware/lenovo/tb375fc/` y el journal del kernel.

**P0 pendiente · módulos.** El build de cámara produjo `Image` y su
`vmlinux.symvers`, pero su directorio no contiene `Module.symvers`
ni `modules.order`. Ambos perfiles anuncian `7.3.5-tb375fc` y no
tienen MODVERSIONS. La coincidencia de release no verifica
compatibilidad de los módulos antiguos con los cambios de Kconfig.
Construir y preparar el cierre de módulos en staging, comparar
dependencias, conservar el árbol anterior y verificar el nuevo antes
de reiniciar. Si se usa un release de prueba distinto, revisar
también los servicios que tengan rutas de módulos fijadas.

## Auditoría de grabación, respaldo y reinicio

La guía anterior conserva el ejemplo de compilación y firma y el
README describe la instalación desde Arch. Ambos perfiles firmados
pasaron SHA-256 y AVB en esta revisión. Para una recuperación,
`builds/tb375fc-mainline/signed/usb-c-dp-intf-test/boot.img` es el
último arranque Arch con los periféricos que se habían probado,
SHA-256 `[local digest]`.
No usar como sustituto `private/before-dualboot/boot_b.img`: es
otro respaldo, de antes del dual boot.

| Prioridad | Hallazgo | Pendiente para el agente |
| --- | --- | --- |
| P0 | El script de fastbootd escribe B antes de `set_active b`. En la sesión previa `set_active` falló con “Device does not support slots” pese a que el dump informaba slots | Separar escritura, verificación y arranque. Usar el flujo comprobado de OrangeFox A con `bootctl`, tras verificar el manifiesto correspondiente. Si falla la activación, asumir que la escritura ya sucedió y leer el estado antes de repetir |
| P0 | `boot-trial-b.sh` no respalda, no verifica por lectura el contenido escrito ni actualiza el manifiesto de Arch. Su modo `recovery` termina esperando B, pero `fox-arch` exige A | Antes de usar ese modo, definir la recuperación en A y cómo reconstruir y verificar los seis hashes. Un ACK de fastboot no cubre estas comprobaciones |
| P1 | `_dump_value` no recorta espacios. Prueba con fastboot simulado: `key:value` pasó; `key: value` fue rechazado. Solo inspecciona stderr. El comentario histórico que atribuye el fallo anterior a leer solo stdout contradice el antiguo `2>&1` | Normalizar espacios/CR, probar ambas variantes y valores duplicados o faltantes. Validar `check` en hardware antes de volver a usar el modo de escritura |
| P1 | El instalador desde Arch verifica candidato, respalda y vuelve a leer. Confía en la firma verificada previamente en la PC. El respaldo usado para cámara fue `/tmp/arch-b-backup` y no se comprobó que sobreviviera al reinicio | Usar `/var/tmp` persistente y copiar a la PC el binario y el manifiesto. Verificar los seis nombres exactos antes de escribir. El trap ERR cubre fallos durante la ejecución, no un apagado brusco entre escritura y manifiesto |
| P1 | El modo `normal` del script de fastboot termina al enviar el reinicio. El perfil de OrangeFox permite comprobar integridad, pero los hashes no prueban salud de los periféricos | Verificar modo/slot, boot ID nuevo, DTB o característica exclusiva del build, consola, entrada táctil y radios. Solo entonces dar por probado el arranque |

`tablet-serve/install-boot-b-from-arch.sh` coincide con el
instalador del repositorio. El `install-tablet.sh` de ese directorio
solo imprime verificaciones. Los checks de sintaxis y el modo
`check` simulado se hicieron fuera de la tablet. No se modificaron
los scripts ejecutables ni se validó una escritura o un rollback en
hardware en esta revisión.

[Ejemplo completo de compilación](BUILD.md#modificar-compilar-y-grabar) · [Procedimiento desde Arch](ARCH.md#grabar-un-kernel-en-b-desde-arch) · [Instalador](../../scripts/install-boot-b-from-arch.sh) · [Fastbootd](../../scripts/boot-trial-b.sh)

## Cámara · reanudar después de recuperar la base

Las referencias usan nombres de bus distintos en notas anteriores.
Identificá por dirección física del controlador y ruta `of_node`.
El DTS canónico y el DTB experimental coinciden en los buses de
abajo. La sesión previa reportó su enumeración con esos mismos
registros, aunque los números Linux eran 11 y 12.

| Sensor y posición según el DT vendor | Controlador físico | CSI en referencia vendor |
| --- | --- | --- |
| Trasero `sensor0@10`: GC13A0 u OV13B10 | `i2c4@11b71000` | SENINF 1 |
| Frontal `sensor1@10`: S5K4H7 o SC820CS | `i2c9@11cc1000` | SENINF 0 |

Los candidatos físicos siguen sin confirmar. Los I²C del ensayo
estaban activos pero sin sensores alimentados ni driver enlazado.
El match OF de OV13B10 no alcanza para identificar el componente.
Hay notas que asocian las cámaras con `0x11b73000` y `0x11d00000`;
tratá esa asociación como no verificada para el perfil actual.
Capturá primero la detección al abrir cada cámara en Lineage y
confirmá alimentación, MCLK, reset, la dirección de identificación
y endpoints. Después probá un solo sensor con un subdispositivo
V4L2 y su ID documentado, sin barrer todo el bus. Lo que sigue es
SENINF, ISP7SP y un frame RAW reproducible. El SCP todavía requiere
resolver su mapa de memoria, que se superpone con VCP en el DTB
capturado de recovery. No reemplaces firmware de arranque para
probar un sensor I²C.

Referencias locales: `builds/lineage24-aphelion/current.dts`,
`builds/lineage24-aphelion/modules/current`,
`builds/tb375fc-mainline/private/prc-recovery/stock-regulators.dts`
y el archivo histórico `$LAB/CAMARA.md`. Este último
documenta el arranque de las 23:01 y contiene estados anteriores
contradictorios. Para reanudar, priorizá las mediciones en vivo y
los DTB finales sobre las notas intermedias.

[Capturas de Lineage](../../bringup/CAMARA-LINEAGE-MEDIDO-2026-11-21.md) · [Inventario de periféricos](../../bringup/PERIFERICOS.md)

## Recuperación posterior

Desde fastboot físico B se seleccionó A y se arrancó OrangeFox.
OrangeFox confirmó A y ausencia de merge OTA. Se guardó una copia
de la imagen experimental de B en `builds/tb375fc-mainline/private/recovery-restore.4K1u31/previous-boot.img`
y se comprobó su SHA-256. Desde recovery se escribió el perfil
`usb-c-dp-intf-test` en `boot_b`; se cotejaron las seis particiones,
se actualizó el manifiesto y `fox-arch --boot` arrancó Arch.
Por SSH se comprobaron el binding de `novatek-nvt-spi`, los nodos
de táctil, lápiz y keypad, Wi-Fi conectado, Bluetooth encendido,
el nodo de renderizado, ALSA, batería y consola USB activa.
Esto confirma enumeración. La interacción táctil y la reproducción
de audio requieren prueba física.

El fragmento `bringup/camera-i2c-only.dtsi` se compiló sobre el
DTS preprocesado recuperado. La comparación de propiedades de ambos
DTB confirmó que los cambios se limitan a los buses I²C de cámara
y sus proveedores de reloj. El DTB candidato está en
`builds/tb375fc-mainline/camera-preserve/tb375fc-diagnostic.dtb`.
Este ensayo aún carece de sensor físico identificado y no se grabó.
