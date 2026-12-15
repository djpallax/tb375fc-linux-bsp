> Historical lab record for one 12 GiB PRC unit. Paths and device values are examples. See the [current hardware status](../../README.md) before using it. Earlier camera bus assignments were superseded by the physical ID measurements.

# Linux 7.3.5 y Arch Linux ARM para Lenovo TB375FC

En la TB375FC PRC de 12 GiB / 256 GB arrancamos Arch Linux ARM directamente desde la UFS, con el Linux 7.3.5 compilado localmente. El panel mostró el login y desde la consola USB comprobamos `7.3.5-tb375fc`, ocho CPU en línea, systemd como PID 1, `multi-user.target` activo y `/dev/sdc83` montada en `/` en lectura y escritura. LineageOS 24 volvió a iniciar en A tras pedir el regreso desde Arch. El perfil posterior suma pantalla DSI nativa, táctil, Wi-Fi, sensores LVTS y Panthor. Los pasos y las pruebas de hardware están en [bringup](../../bringup/README.md).

## Imagen de diagnóstico

Se requieren un compilador GNU AArch64 con libc estática, `fdtget`, `dtc`, `lz4`, `adb` y `mkbootimg`. Obtener el FDT desde el recovery que efectivamente haya arrancado en el slot y firmware bajo prueba. El archivo crudo puede contener identificadores. Guardarlo en el directorio privado de cada equipo.

```bash
umask 077
adb shell getprop ro.boot.slot_suffix
adb exec-out cat /sys/firmware/fdt > live.dtb
export AARCH64_CC=aarch64-linux-gnu-gcc
"$lab/scripts/build-diagnostic.sh" linux-diag live.dtb out-diag
(cd out-diag && sha256sum -c DIAGNOSTIC.sha256)
```

El script comprueba la RAM, reservas del framebuffer y ramoops, la cabecera ARM64, la presencia del DT compilado en Image y el tamaño del contenedor Android v4. PID 1 escribe `TB375FC_NATIVE_INIT` en consola, kmsg y pmsg. Intenta dibujar un rótulo y, tras una pausa de 60 segundos, solicita reiniciar. La foto de la unidad confirmó `TB375FC_NATIVE_INIT pid=1 kernel=7.3.5-xiaoxin-lab arch=aarch64` y el registro de simplefb en 2944 × 1840. Después se observó LineageOS 24 en A con `sys.boot_completed=1`.

## Construir y probar el rootfs

Se necesitan GnuPG, curl, bsdtar, e2fsprogs con lectura de archivos tar en `mke2fs -d` (probado con 1.47.4), qemu-img y qemu-system-aarch64. Guardar el tar, su firma y la clave de compilación para reconstruir la misma versión aunque cambie el enlace latest. La clave usada tiene huella `68B3537F39A313B3E574D06777193F152BDBE6A6`. El tar del ensayo tiene SHA-256 `[local digest]`. El ext4 recibe un UUID y fechas propios de cada construcción.

```bash
mkdir arch-dist
base=https://mirror.math.princeton.edu/pub/archlinuxarm/os
curl -fL "$base/ArchLinuxARM-aarch64-latest.tar.gz" -o arch-dist/rootfs.tar.gz
curl -fL "$base/ArchLinuxARM-aarch64-latest.tar.gz.sig" -o arch-dist/rootfs.sig
gpg --keyserver hkps://keyserver.ubuntu.com --recv-keys 68B3537F39A313B3E574D06777193F152BDBE6A6
gpg --armor --export 68B3537F39A313B3E574D06777193F152BDBE6A6 > arch-dist/arch-builder.asc
"$lab/scripts/arch-image.sh" arch-dist arch-board modules/lib/modules/7.3.5-tb375fc
python3 "$lab/scripts/test-systemd-qemu.py" out-board/arch/arm64/boot/Image arch-board/archroot.ext4 systemd-qemu.log
```

La imagen se crea como un ext4 de 6 GiB con etiqueta `archroot`, los UID del tar firmado y los módulos en `/usr/lib/modules/7.3.5-tb375fc`. QEMU usa una capa temporal para que los cambios del primer arranque queden en la prueba. Resultado observado: `Arch Linux ARM 7.3.5-tb375fc (ttyAMA0)`, `Multi-User System` y `alarm login:`. También se puede aislar el arranque del userspace con `scripts/test-qemu-kernel.sh linux out-virt` y `python3 scripts/test-arch-qemu.py out-virt/arch/arm64/boot/Image arch-board/archroot.ext4 bash-qemu.log` usando la ruta de este repositorio para los scripts. [Arch Linux ARM Generic AArch64](https://archlinuxarm.org/platforms/armv8/generic) · [Firmas y descargas](https://archlinuxarm.org/about/downloads)

## Prueba de Arch en la CPU de la tablet

Con OrangeFox conectado se ejecutaron el Bash, el cargador dinámico, glibc y uname del tar firmado de Arch dentro de un directorio temporal del ramdisk. Se puede repetir con `"$lab/scripts/test-arch-recovery.sh" arch-dist/rootfs.tar.gz "$(adb get-serialno)"`. Resultado de esta unidad: `ARCH_RECOVERY_OK id=archarm arch=aarch64 kernel=6.1.183-aphelion-v1.7.0+ bash=5.3.15(1)-release`. El kernel durante esta prueba fue el de OrangeFox.

## Primeros ensayos con firmware ROW en B

- OrangeFox en A reportó `_a`, A exitoso y ausencia de una OTA en curso. Los slots físicos tienen boot, dtbo, LK y vendor_boot propios. En esta captura del metadato de super, los volúmenes lógicos de B aparecían sin extents. DSU usa otro mecanismo para los invitados Android.
- Dos intentos con B terminaron con vuelta automática a A. En el segundo, fastbootd confirmó B seleccionado. El DTBO PRC conocido de la unidad también dio bootloop. El registro persistente de LK mostró `region = PRC`, `magic = PRC`, `magic_label = ROW`, `region mismatch` y la orden de mostrar el cartel. El preloader registró la vuelta a A. La pantalla de Lenovo prueba que se ejecutó firmware. La ejecución de un kernel en esos intentos carece de confirmación.
- Se restauró el DTBO previo de B y se releyó su SHA-256 `[local digest]`. A siguió siendo el slot actual y activo. El fastboot físico recibió el boot.img de diagnóstico en RAM y respondió `unknown command` al comando boot. OrangeFox en A volvió a estar disponible por ADB.
- La copia histórica del equipo identifica ZUI 16.0.10.101 PRC. Sus dos áreas de preloader coinciden con la lectura actual. Su vbmeta principal falla la verificación de firma de avbtool. Los hash del respaldo congelan lo que se leyó de la tablet, incluida esa discrepancia.
- Para integrar el selector, primero hay que demostrar un recovery PRC en B, obtener su DT efectivo y volver a A. Después, probar el initramfs en B y el retorno. El selector publicado debe comprobar el estado OTA y el perfil de imágenes instalado. Un cambio de slot persiste en los metadatos de arranque y LK puede descartarlo al agotar los reintentos. Una OTA de Lineage puede sobrescribir el contenido del slot alternativo.

## Firmware PRC de referencia

Se descargó el paquete `TB375FC_CN_OPEN_USER_M1.491_U_ZUI_16.0.20.091_ST_250117.7z` (5.409.124.544 bytes). El SHA-256 `[local digest]` coincide con el que publicó el port. Las firmas RSA del contenido de las tres cabeceras vbmeta se verificaron con sus claves integradas. Estas comprobaciones identifican el paquete independientemente de cómo se recibió. [Archivo de firmware PRC](https://mirrors.lolinet.com/firmware/lenowow/2024/Idea_Tab_Pro_2024/TB375FC_CN/) · [Hash del archivo de referencia](https://github.com/blackmallangcow/buntos-TB375FC/blob/99dad9201fcf94bba0e5c2d78266f0c936db6d05/docs/tb375fc/windows-steps.md)

El manifiesto señala proyecto `P98300DA2`. En el scatter, `lk_a` y `boot_a` están habilitados para actualización junto con `super`. Las entradas `lk_b`, `boot_b`, `dtbo_b`, `vendor_boot_b` y `tee_b` dicen `NONE / false`. Aplicar la restauración completa cambiaría el Android que queremos conservar. El LK actualmente ejecutado en A declara `P98300DA1_1fbf52d06_202503030909`, `unlocked: no`, `secure: yes` y `unlock_ability is true`. Fastbootd reportó `unlocked: yes`. En la implementación de fastbootd revisada, GetUnlocked deriva de ro.boot.verifiedbootstate; comprobamos orange también en /proc/bootconfig. La capacidad de solicitar un desbloqueo y el estado efectivo son campos distintos. En el paquete stock el índice de rollback de las imágenes AVB inspeccionadas vale 0. En el boot y las vbmeta subordinadas del respaldo de B de Lineage vale 1788220800. El valor almacenado en hardware queda sin medir.

La sección «Arranque con el LK PRC en B» recoge el procedimiento probado posteriormente. El procedimiento del fabricante permite buscar el firmware por modelo o número de serie desde Windows. Una consulta de catálogo y una restauración completa son acciones separadas. [Guía Lenovo Software Fix](https://support.lenovo.com/us/en/solutions/ht102605)

## Reparto de la UFS

La tabla instalada en la unidad de 256 GB conserva el comienzo de userdata, deja 64 GiB a Android y asigna 131,6328 GiB a Arch en una nueva entrada 83. Arch ocupa los LBA 19580928 a 54087671, ambos incluidos (sector lógico de 4096 bytes). Los otros 81 intervalos, entre ellos super, mrdump y flashinfo, quedan en su sitio. Los siguientes comandos solo leen la tablet y simulan las tablas en el host:

```bash
mkdir -m 700 gpt-captura
adb exec-out 'dd if=/dev/block/sdc bs=4096 count=8 2>/dev/null' > gpt-captura/primary-gpt.bin
adb exec-out 'dd if=/dev/block/sdc bs=4096 skip=62480376 count=8 2>/dev/null' > gpt-captura/secondary-gpt.bin
python3 "$lab/scripts/layout.py" gpt-captura --emit gpt-propuesta
python3 "$lab/scripts/install-layout.py" --backup gpt-captura --serial "$(adb get-serialno)"
```

El modo de escritura desde la shell de OrangeFox recibió EPERM del kernel Aphelion. El 19/11/2026 aprovisionamos la GPT con el agente stock MediaTek de esta placa. El agente del kit histórico de readback y el del paquete PRC son idénticos (SHA-256 `[local digest]`). MTKClient v2.1.4, revisión `4d29037104b1f378abedcace89ccd48e8a8aa314`, identificó MT6897, UFS y el modo XML con `patched=false`. Se leyó por ese medio la GPT primaria y secundaria y se compararon ambas con sus copias de ADB. Se escribió primero la secundaria y se comprobó en una sesión nueva después de desconectar y reconectar la tablet apagada. A continuación se escribió la primaria. LK pudo arrancar OrangeFox A. Ambas copias GPT coincidieron byte por byte con el diseño nuevo leído desde el kernel.

Para repetirlo, el equipo debe estar apagado y el proceso del host esperando antes de conectar el cable sin botones. Iniciar con una lectura `ro 0 32768` en modo `--stock --parttype user --loader /ruta/DA_BR.bin`. La lectura de la secundaria usa el desplazamiento en bytes 255919620096 y el mismo largo. Comprobar las capturas contra las de recovery. El directorio de trabajo de MTKClient guarda el estado de la conexión. Desde otra consola:

```bash
python3 "$lab/scripts/layout-stock-da.py" /ruta/mtkclient /ruta/DA_BR.bin gpt-captura --session /ruta/sesion
# --apply escribe en el dispositivo. La escritura invalida el F2FS antiguo de userdata.
python3 "$lab/scripts/layout-stock-da.py" /ruta/mtkclient /ruta/DA_BR.bin gpt-captura --session /ruta/sesion --apply
```

Si se interrumpe la relectura tras una escritura, reconectar para iniciar una sesión stock nueva y cotejar cada región con las tablas original y propuesta antes de continuar. El instalador admite la secundaria nueva y la primaria original. En esta tablet comprobamos desde OrangeFox los tamaños 68719476736 y 141339623424 bytes y rehicimos userdata con `twrp format data`. El recovery montó directamente `/dev/block/sdc80` como F2FS en claro. Después de instalar y verificar Arch reiniciamos el slot A y el operador confirmó en pantalla la bienvenida o el escritorio de LineageOS. El estado del cifrado después de ese primer arranque queda sin medir.

## Preparar e instalar el ext4 interno

El primer intento desde `adb shell dd` devolvió EPERM sin escribir ningún byte en archroot. El fastbootd de OrangeFox reconoció en cambio `archroot` como partición física de tamaño `0x20e87f8000`. Para imágenes tan grandes conviene ampliarlas en el host y usar el formato sparse de Android. La herramienta utiliza el PARTUUID de la GPT calculada sobre la captura de cada unidad.

```bash
python3 "$lab/scripts/prepare-archroot.py" arch-board/archroot.ext4 gpt-captura arch-device
adb reboot fastboot
fastboot getvar is-userspace
fastboot getvar current-slot
fastboot getvar partition-size:archroot
# En este ensayo se comprobó yes, a y 0x20e87f8000; flash reemplaza el contenido de archroot.
fastboot -S 192M flash archroot arch-device/archroot-device.sparse.img
fastboot reboot recovery
```

En esta unidad el tamaño visible del ext4 fue 129 GiB con 127 GiB disponibles. El ext4 tiene 34.506.744 bloques de 4096 bytes. Quitamos `orphan_file` al construir la imagen porque el e2fsck 1.46.6 de OrangeFox rechazaba esa característica. Fastbootd escribió los once fragmentos y el recovery comprobó el filesystem, lo montó con `ro,noload` y ejecutó Bash y pacman desde la UFS. La verificación de contenido compara los archivos regulares del tar firmado, sus enlaces duros, la fstab generada y los módulos compilados.

```bash
python3 "$lab/scripts/arch-file-hashes.py" arch-dist/rootfs.tar.gz modules/lib/modules/7.3.5-tb375fc \
    arch-device/archroot-device.ext4 > files.sha256
"$lab/scripts/verify-installed.sh" "$(adb get-serialno)" files.sha256
```

`verified 37006` corresponde al número de archivos cotejados en esta versión. La ejecución local reportó Arch Linux ARM AArch64, Bash 5.3.15-1 y systemd 261.2-1, todo bajo el kernel de OrangeFox. La raíz para el kernel futuro debe seleccionarse con `root=PARTUUID=<uuid-de-archroot> rootwait`. También se ensayó esa ruta en QEMU con la geometría GPT real y el kernel de distribución, hasta el login con systemd.

```bash
uuid=$(python3 "$lab/scripts/qemu-partition-disk.py" gpt-propuesta arch-device/archroot-device.ext4 qemu-gpt.raw)
python3 "$lab/scripts/test-systemd-qemu.py" out-board/arch/arm64/boot/Image qemu-gpt.raw \
    arch-device/systemd-gpt-qemu.log --root-partuuid "$uuid"
```

## OrangeFox

La rama local `feat/partition-inventory` agrega el visor a Advanced y acepta `fox-partitions --info NOMBRE`, `--super` y `--slots`. El último muestra el slot ejecutado, el activo para el próximo arranque, los indicadores del HAL, las actualizaciones en curso y la presencia de archroot. Probado desde `/tmp` en OrangeFox. El empaquetador del laboratorio puede combinar el visor con el vendor_boot leído de A y comprobar el ramdisk resultante. La comprobación del menú en pantalla sigue pendiente. [Base de OrangeFox](https://github.com/Xeno761/android_device_lenovo_TB373FU_orangefox/tree/31216d316ff6b8f4002ccadc40141ad70ef6a636)

Las imágenes, FDT, GPT, expdb y respaldos del equipo se guardan por separado de este repositorio.

## Arranque con el LK PRC en B

La unidad volvió desde OrangeFox A al recovery Lenovo en B y después a OrangeFox A. Se usaron las 26 imágenes físicas de la cadena PRC 16.0.20.091. Las imágenes de B se releyeron completas y coincidieron con los SHA-256 preparados. El fastboot físico de B reportó `is-userspace: no`, `current-slot: b` y `unlocked: yes`. Su versión de LK fue `P98300DA2_8fd2b0938_202501171227`. El fastboot físico de A sigue perteneciendo a la otra versión de LK.

Partir de respaldos de cada partición B y un `slot-hashes.txt` con una línea por partición que contenga nombre, tamaño en bytes y SHA-256. Los originales de A usados más abajo también deben proceder de la misma unidad. Los comandos de flash reemplazan el contenido indicado.

```bash
python3 "$lab/scripts/prepare-prc-slot.py" firmware-prc.7z respaldo prc-b
# En fastbootd A, con OTA inactiva
python3 "$lab/scripts/stage-prc-slot.py" "$serial" prc-b flash
fastboot -s "$serial" reboot recovery
# En OrangeFox A
python3 "$lab/scripts/stage-prc-slot.py" "$serial" prc-b verify
```

La primera prueba seleccionó B y pidió recovery. En el fastbootd de Lenovo B se midieron `product: TB375FC` y Android 14. Para volver, seleccionar A y pasar por el bootloader físico antes de pedir recovery. Comprobar el slot en cada entorno. El recovery Lenovo que seguía en RAM después de seleccionar A resultó ser todavía el de B.

Para capturar el DT desde OrangeFox B, desde fastbootd A se instalaron en B cuatro imágenes leídas del A funcional: `boot_a.img`, `init_boot_a.img`, `vendor_boot_a.img` y `dtbo_a.img` en sus respectivas particiones con sufijo `_b`. A continuación se seleccionó B, se reinició al bootloader físico y desde allí a recovery. OrangeFox confirmó `_b`. El FDT efectivo de 12 GiB contenía una reserva adicional de 12 MiB (`debug_met_res`) respecto de A.

```bash
test "$(adb -s "$serial" shell getprop ro.boot.slot_suffix | tr -d '\r')" = _b
adb -s "$serial" exec-out cat /sys/firmware/fdt > orangefox-b.dtb
"$lab/scripts/build-diagnostic.sh" linux-diag orangefox-b.dtb out-diag-b
# Obtener el PARTUUID de archroot de la GPT de esta unidad.
"$lab/scripts/build-native-arch.sh" linux-diag orangefox-b.dtb "$partuuid" out-arch-b
(cd out-arch-b && sha256sum -c ARCH.sha256)
```

En este perfil el kernel integra los drivers UFS, ext4, simpledrm y USB periférico. Busca la raíz por PARTUUID y ejecuta el init instalado en la partición. El contenedor de diagnóstico lleva su propio init en RAM. Ambos usan el encabezado Android v4 y un kernel comprimido con LZ4 legacy. Para instalar el registro de arranque y el login serie, ejecutar desde el host con OrangeFox A conectado:

```bash
"$lab/scripts/install-console-recovery.sh" "$serial"
# Generar una clave local una sola vez, en un directorio privado.
umask 077
test -e linux-development.pem || openssl genpkey -algorithm RSA -pkeyopt rsa_keygen_bits:2048 -out linux-development.pem
mkdir -p out-arch-b/signed
"$lab/scripts/sign-boot.sh" out-arch-b/boot-arch.img linux-development.pem out-arch-b/signed/boot.img
adb -s "$serial" reboot fastboot
"$lab/scripts/boot-trial-b.sh" "$serial" out-arch-b/signed/boot.img
```

Para volver a Lineage desde fastboot físico: `fastboot set_active a`, `fastboot reboot bootloader`, comprobar `fastboot getvar current-slot` y ejecutar `fastboot reboot`. Con `fastboot reboot recovery` se obtiene OrangeFox en A. Las actualizaciones de Lineage dirigidas al slot inactivo pueden reemplazar estas imágenes. La raíz ext4 tiene una entrada GPT independiente. Conservar una copia local del conjunto de B permite reinstalarlo.

### Ensayos de UFS y consola temprana

La primera imagen de distribución, con SHA-256 `[local digest]`, dio pantalla negra y dos reinicios. En A, Lineage devolvió `ro.boot.bootreason=kernel_panic` y `sys.boot_completed=1`. El `machine-id` de Arch aún tenía cero bytes. No había marca de arranque en `/var/lib/tb375fc/last-boot`. El registro de Android consultado en ese momento carecía de traza del kernel 7.

La variante de diagnóstico `storage` intenta montar únicamente la partición GPT llamada archroot con ext4 `ro,noload` y ejecutar su Bash. La variante `storage-fw` conserva los recursos de reloj y alimentación que dejó LK. Ambas dieron pantalla negra en esta unidad. Se pueden reconstruir añadiendo `storage` o `storage-fw` como cuarto argumento de `build-diagnostic.sh`, usando una salida distinta para cada una. Al compilar el diagnóstico nuevo habilitamos también `CONFIG_FB_DEVICE`, que expone el dispositivo fbdev al rótulo de espacio de usuario. La consola de texto del diagnóstico original funcionó sin ese dispositivo.

El parche 0005 añade `earlycon=tb375fb` al árbol nativo. Es un recurso de depuración para la geometría, dirección y reserva de scanout comprobadas por el generador de DT de esta unidad. Con `TB375FC_EARLYCON=1` al compilar se puede pedir esa consola antes del registro de simpledrm. El comando de instalación anterior requiere una imagen completa de 64 MiB. Sirve igualmente para un diagnóstico después de firmar su `boot-diagnostic.img`.

Una lectura posterior de la cola de `expdb` aclaró los reinicios con pantalla negra. LK registró `boot_b: Error verifying vbmeta image: invalid vbmeta header`, seguido de `ASSERT FAILED at (app/mt_boot/boot_info.c:183): g_boot_info.hdr_loaded`. La lectura del estado de Android por sí sola no permitía distinguir ese fallo de un panic real de Linux. La vbmeta PRC contiene un descriptor encadenado para la partición `boot` en la ubicación de rollback 3. La imagen experimental debe ocupar la partición completa, con su propio descriptor de hash y un pie AVB coherente. `sign-boot.sh` crea el descriptor y comprueba la firma y el contenido con avbtool. La firma de desarrollo se usa con el LK de B desbloqueado.

La relectura confirmó que los otros 25 componentes de B coincidían con sus fuentes. Tras las grabaciones cortas, los 64 bytes finales de boot_b todavía eran exactamente el pie de Aphelion. Este apuntaba a su bloque vbmeta en el byte 15.003.648. El diagnóstico inicial ocupaba 2.732.032 bytes y dejaba ese bloque intacto. La imagen de distribución de 18.329.600 bytes lo cubría con datos del kernel. Regrabar un contenedor corto después conservaba el puntero obsoleto. Tras firmar y grabar los 67.108.864 bytes completos volvió la salida de texto con los logotipos de Linux en el panel. El kernel y el DTB dentro de la imagen firmada eran los mismos del primer ensayo de distribución.

## Operación del dual boot

- **De Arch a Android**, ejecutar como root `tb375fc-boot-android`. Comprueba el modelo, la raíz y el estado exitoso de A, selecciona A y solicita un reinicio ordenado a systemd.
- **De Android a Arch**, reiniciar a OrangeFox A (desde un host autorizado, `adb reboot recovery`), abrir **Advanced → Boot Arch Linux** y ejecutar la acción. La consola de OrangeFox admite `fox-arch --check` y `fox-arch --boot`.
- **En Arch**, el puerto USB serial se identifica como `TB375FC Arch Linux ARM console`. En Linux se puede abrir con `picocom -b 115200 /dev/serial/by-id/usb-TB375FC_Arch_Linux_ARM_console-if00`. Se usa el login normal de Arch.
- **Persistencia**, `tb375fc-slot-keep.service` repone a siete los intentos de B tras alcanzar multiusuario sobre archroot. El mecanismo conserva la vuelta a A si una imagen posterior deja de arrancar. El código parte de `bsp/lenovo-tb375fc/mkosi.extra/usr/libexec/buntos/slot-keep` del port de referencia y añade selección explícita de A, exclusión entre procesos y relectura de los bytes escritos. El test `python3 tests/slot-control.py` usa un archivo regular y verifica el CRC y las regiones adyacentes. [Implementación de referencia](https://github.com/blackmallangcow/buntos-TB375FC/blob/99dad9201fcf94bba0e5c2d78266f0c936db6d05/bsp/lenovo-tb375fc/mkosi.extra/usr/libexec/buntos/slot-keep)

Para inscribir el conjunto de B después de grabarlo, ejecutar desde el host con OrangeFox A conectado. El perfil combina el boot firmado, el LK y vbmeta PRC y las tres imágenes de OrangeFox utilizadas en B. El instalador coteja los seis valores con las particiones físicas antes de habilitar el selector.

```bash
python3 "$lab/scripts/boot-profile.py" out-arch-b/signed/boot.img prc-b respaldo > boot-b.sha256
"$lab/scripts/install-console-recovery.sh" "$serial" boot-b.sha256
adb -s "$serial" shell fox-arch --check
```

El primer kernel firmado pudo enumerar la UFS e identificar el dispositivo 259:67, pero falló al montar la raíz. El initramfs propio omitía `/root`, que es el punto de montaje usado por `init/do_mounts.c`. La versión siguiente incorporó `usr/default_cpio_list` del kernel. Esta imagen arrancó Arch desde la UFS de la tablet, con systemd y el login local y USB. La raíz real reportó 141.339.623.424 bytes y userdata Android 68.719.476.736 bytes.

### Actualizaciones de Lineage

La unidad de ensayo tiene desactivado para el usuario 0 el paquete `org.lineageos.updater`. El cambio es reversible con `adb shell pm enable --user 0 org.lineageos.updater` desde Lineage. Para reproducir la configuración se usa `adb shell pm disable-user --user 0 org.lineageos.updater`. Una instalación manual de OTA que use el slot inactivo puede reemplazar el arranque de Linux. El perfil del selector verifica seis imágenes y el estado de las instantáneas cada vez que se elige Arch.

### Regulador de la UFS

Con el primer login nativo, el kernel informó repetidamente `vufs_vccq: mode operation not allowed`. El host UFS solicita `REGULATOR_MODE_NORMAL` o `REGULATOR_MODE_IDLE` al entrar y salir del reposo. El nodo de la placa omitía la lista de modos para el buck 3 del MT6319 en SPMI USID 8. En el FDT original de esta unidad, el consumidor VCCQ apunta a ese regulador y se permiten los modos 0, 1 y 2. El overlay de almacenamiento declara 0 y 2 (AUTO y LP), los dos que solicita el driver, y conserva los voltajes del perfil. La imagen v2 con el primer login se guarda como control.

Los resultados de esta sección corresponden al primer perfil, con framebuffer heredado. Las pruebas posteriores de DSI, táctil, Wi-Fi y LVTS están en la guía de bring-up. El RTC de la placa y la suspensión siguen pendientes.

### Resultados de la unidad de prueba

| Comprobación | Resultado |
|---|---|
| Kernel y userspace | `uname -r` devolvió `7.3.5-tb375fc`, la arquitectura fue `aarch64` y `/proc/1/comm` devolvió `systemd`. |
| Raíz y CPU | `findmnt /` identificó `/dev/sdc83`, ext4, etiqueta GPT `archroot` y montaje `rw`. `/sys/devices/system/cpu/online` indicó `0-7`. |
| Selector de recovery | Se verificaron los seis hashes. El operador tocó **Boot Arch Linux** en OrangeFox A y obtuvo `alarm login:` en pantalla. El host inició sesión por la interfaz USB ACM de Arch. |
| Regreso a Android | `tb375fc-boot-android` seleccionó A y LineageOS 24 llegó a `sys.boot_completed=1`. Lineage también llegó a ese estado con el nuevo vendor_boot A instalado. |
| Almacenamiento tras corregir VCCQ | Se escribió en Arch un archivo temporal de 4 MiB con fsync y se realizaron tres lecturas directas separadas por seis segundos. Coincidieron los tres SHA-256. El registro de ese arranque mostró cero avisos de modo VCCQ y cero coincidencias de error de E/S o de ext4 en sdc83. |
| Reinicio ordinario de Arch | `systemctl reboot` volvió a B sin intervención del host. Cambió el identificador de arranque y se verificaron otra vez el login, la raíz en lectura y escritura, los siete reintentos, tres lecturas directas correctas y cero avisos VCCQ. |
| Imágenes | Boot Linux firmado de esta unidad `[local digest]`. Recovery A `[local digest]`. Cada imagen ocupa 64 MiB. |

Se repitieron el build incremental de Image/DTB/contenedor con la misma ruta de salida, la firma AVB con la misma clave local y el empaquetado de OrangeFox con los mismos respaldos. Cada repetición produjo los mismos bytes. La clave de desarrollo, el FDT de LK y los respaldos quedan en la unidad del operador. Al generar otra clave o cambiar de hardware cambian los hashes esperados. La base Linux y sus parches se pueden versionar por separado de esos datos.

Para un respaldo previo de las imágenes de slot desde OrangeFox A, el formato de entrada de `prepare-prc-slot.py` se obtiene con este ejemplo desde el host. Usar un directorio nuevo y guardar la captura antes de actualizar firmware.

```bash
set -euo pipefail
mkdir -m 700 respaldo
parts=$(PYTHONPATH="$lab/scripts" python3 -c 'from prc_slot import PARTS; print(" ".join(p + "_b" for p in PARTS))')
for name in $parts pvmfw_b boot_a init_boot_a vendor_boot_a dtbo_a lk_a vbmeta_a; do
    path=/dev/block/by-name/$name
    size=$(adb -s "$serial" shell blockdev --getsize64 "$path" | tr -d '\r')
    adb -s "$serial" exec-out cat "$path" > "respaldo/$name.img"
    test "$(stat -c %s "respaldo/$name.img")" = "$size"
    digest=$(sha256sum "respaldo/$name.img" | cut -d' ' -f1)
    live=$(adb -s "$serial" shell sha256sum "$path" | cut -d' ' -f1)
    test "$live" = "$digest"
    printf '%s %s %s\n' "$name" "$size" "$digest" >> respaldo/slot-hashes.txt
done
```

### Grabar un kernel en B desde Arch

Si Arch ya está arrancado, se puede actualizar `boot_b` por SSH
sin pasar por fastbootd. Este flujo se probó en la TB375FC de 12 GiB
con el arranque de Arch en B y OrangeFox en A. Se espera el perfil
activo en `/etc/tb375fc/boot-b.sha256` y `boot_b` en `/dev/sdc66`.

1. En la PC, generar la imagen v4 con el DTB integrado y firmarla con
   `scripts/sign-boot.sh`. Verificar la firma con
   `avbtool verify_image --image boot.img` y obtener el SHA-256 de
   la imagen completa de 64 MiB con `sha256sum boot.img`.
2. Copiar `boot.img` y `scripts/install-boot-b-from-arch.sh` a Arch
   por SSH. Instalar también los módulos que requiere la nueva imagen
   antes de reiniciar si el arranque depende de ellos.
3. En la tablet, como root, ejecutar lo siguiente con el hash completo
   de la PC y un directorio de respaldo que todavía no exista.

   ```sh
   bash /var/tmp/install-boot-b-from-arch.sh /var/tmp/boot.img \
       "$sha256_de_la_pc" /var/tmp/respaldo-boot-b-prueba
   ```

   El instalador comprueba el perfil activo, guarda `previous-boot.img`
   y `previous-profile.sha256`, escribe la nueva imagen y vuelve a
   leer la partición para comprobar el hash. Solo después reemplaza el
   manifiesto de OrangeFox. Un error durante la escritura o la
   comprobación dispara la restauración del respaldo.
4. Reiniciar con `systemctl reboot`. Una vez que vuelvan SSH y la
   consola USB, confirmar el DTB activo o el cambio esperado y revisar
   los seis hashes con
   `(cd /dev/disk/by-partlabel && sha256sum -c /etc/tb375fc/boot-b.sha256)`.

Si la imagen no arranca, entrar a OrangeFox A y usar fastbootd para
restaurar el `boot.img` firmado anterior. El manifiesto de seis hashes
del respaldo también se debe restaurar antes de usar **Boot Arch Linux**.
Conservar una copia de la imagen anterior en la PC facilita esa recuperación.
