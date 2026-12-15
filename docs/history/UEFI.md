> Historical lab record for one 12 GiB PRC unit. Paths and device values are examples. See the [current hardware status](../../README.md) before using it. Earlier camera bus assignments were superseded by the physical ID measurements.

# Diagnóstico UEFI para TB375FC

Perfil experimental para el LK PRC de B en la unidad de 12 GiB / 256 GB. Se ejecuta desde RAM y se detiene en DXE después de comprobar una asignación por Boot Services. La ESP, UFS y el arranque de sistemas quedan para un siguiente ensayo. El destino final del gestor sigue siendo `boot_a`.

## Base y construcción

Se reutiliza SEC y el núcleo DXE de Project Mu del [port Xiaomi 14T](https://github.com/soundrust5/Port-woa-uefi-Xiaomi-14T/blob/888cc275616fe60ce9f9a62608563a63b340d4e3/SOURCE.md). La placa Xiaomi tiene otro mapa de memoria, pantalla y lógica de UFS. El volumen TB375FC carga únicamente DXE Core, PCD y el diagnóstico. [edk2-mtk](https://github.com/linux-mediatek/edk2-mtk/tree/fdb0ef928ac70ff0f2725b4cb302db4d25a55c47) sirvió de referencia para la cabecera ARM64 y el trampolín, con soporte de otros MediaTek.

El log LK/GenieZone de esta unidad registra la entrada `0x40000000`, DTB `0x47c80000` y área `mb_kernel` de `0x7c80000` bytes. El Image reserva 20 MiB al declararlos y llevarlos en la carga comprimida. El volumen comienza en `0x40200000`, la pila en `0x40400000` y el heap termina en `0x41400000`. El trampolín exige la dirección y cabecera FDT esperadas y una MMU apagada. El firmware usa UART0 de LK y, cuando encuentra una consola ramoops válida, agrega allí el resultado sin tocar las particiones. UART0 usa la configuración heredada de LK (921600 8N1 según el DT de Android). USB ACM de Arch es un dispositivo distinto.

Preparar el checkout y BaseTools en el PC. Se usan los gitlinks fijados por el repositorio del donante, sin los parches de su release de Windows. Instalar también Clang/LLVM, Python, LZ4, mkbootimg y avbtool.

```sh
git clone https://github.com/soundrust5/Port-woa-uefi-Xiaomi-14T.git xiaomi-14t
git -C xiaomi-14t checkout 888cc275616fe60ce9f9a62608563a63b340d4e3
git -C xiaomi-14t submodule update --init mu/Mu_Basecore mu/Common/Mu mu/Common/Mu_OEM_Sample
git -C xiaomi-14t/mu/Mu_Basecore submodule update --init
python3 -m pip install -r xiaomi-14t/mu/pip-requirements.txt
make -C xiaomi-14t/mu/Mu_Basecore/BaseTools -j8 EXTRA_OPTFLAGS=-Wno-error
```

Desde el directorio de este repositorio, con un entorno Python para Mu y dos directorios de build separados:

```sh
uefi/build-firmware.sh /ruta/xiaomi-14t /ruta/build-qemu qemu
uefi/pack-boot.sh qemu /ruta/build-qemu/Build/TB375FC/DEBUG_CLANGPDB/FV/TB375FC.fd /ruta/out-qemu
uefi/test-qemu.sh /ruta/out-qemu

uefi/build-firmware.sh /ruta/xiaomi-14t /ruta/build-tablet tablet
uefi/pack-boot.sh tablet /ruta/build-tablet/Build/TB375FC/DEBUG_CLANGPDB/FV/TB375FC.fd \
    /ruta/out-tablet /ruta/clave-local-avb.pem
```

La variante tablet usa LZ4 legacy, cabecera Android v4 y el firmador existente de 64 MiB. QEMU usa PL011, un reinicio por HVC y el mismo mapa de RAM que la prueba física. El test le pasa un FDT sintético por defecto y también admite un DTB capturado.

## Rescate de B

1. Identificar la imagen Arch exacta por lectura de `boot_b` y por su perfil de seis hashes. Verificar el AVB y SHA-256 del archivo de restauración en el PC. Conservar el perfil y la medición de A y ambas GPT.
2. En fastboot **físico**, comprobar que A sigue siendo arrancable. Con B seleccionado y en su LK, `fastboot set_active a` seguido de `fastboot reboot bootloader` vuelve al LK A aunque el payload de B falle. Comprobar el slot y pedir `fastboot reboot recovery` para entrar a OrangeFox A.
3. Usar el fastbootd de OrangeFox A, con las instantáneas inactivas, para restaurar únicamente `boot_b` con el archivo Arch cotejado. Volver a OrangeFox A, verificar los seis hashes en la tablet y después probar un arranque normal de B. Comparar A y ambas GPT con las lecturas iniciales.
4. Si no se llega a fastboot, la ruta secundaria histórica parte del Preloader USB y del DA stock. En esta unidad ya se verificaron lecturas y escrituras acotadas por ese canal. El ensayo UEFI no requiere recurrir a ese canal, tocar la GPT ni formatear.

La primera prueba puede usar el LineageOS de A y el `archroot` actual como referencias y destinos de regreso. Android usa `userdata` F2FS y Arch usa su propia partición ext4 en la misma UFS. El diagnóstico se carga en RAM.

## Resultados del 29 de noviembre de 2026

- Arch `7.3.6-tb375fc` arrancó desde la ext4 en `archroot`. Los seis hashes del perfil B coincidieron. El `boot_b` leído de la unidad coincide byte por byte con el archivo Arch firmado que ya estaba en el PC, SHA-256 `[local digest]`. Las dos lecturas GPT coinciden con el layout guardado.
- LineageOS A reportó arranque completo. Se verificó en hardware el recorrido LK físico A → LK físico PRC B → LK físico A → OrangeFox A, con el estado de instantáneas en `none`.
- En QEMU, el volumen arrancó hasta `TB375FC: UEFI DXE reached, boot services active`. En la variante de tablet se verificaron AVB, SHA-256, cabecera v4 y la descompresión exacta después de extraer el kernel del contenedor firmado.
- Fastbootd de OrangeFox A escribió únicamente `boot_b`. La relectura devolvió `[local digest]`, igual al archivo firmado. El LK PRC registró el tamaño comprimido esperado, la descompresión y el salto normal a `0x40000000`. También registró diferencias AVB con los descriptores del conjunto PRC. El LK desbloqueado continuó con el arranque.
- La evidencia de DXE en hardware viene de `expdb`, recuperado desde A. Dos muestras del watchdog registran PC `0x41110354` y LR `0x4111035c`. En el driver de diagnóstico, con base reconstruida `0x4110f000`, esos valores corresponden a los desplazamientos `0x1354` y `0x135c` de `CpuDeadLoop`. Ese bucle viene después del diagnóstico y provocó los reinicios por watchdog. La salida UART no se capturó y no había un registro ramoops recuperable, así que el resultado de la asignación de memoria en hardware quedó indeterminado.
- Se volvió a OrangeFox A y se restauró la imagen original de B por fastbootd. Las seis imágenes auditadas de A coincidieron por SHA-256 y ambas GPT coincidieron byte por byte con las lecturas iniciales. Arch volvió a arrancar con `7.3.6-tb375fc`, raíz ext4 en `archroot` y `multi-user.target` activo. Se verificaron los seis hashes del perfil B desde el sistema restaurado. El DA stock llegó a iniciar durante el rescate, pero la lectura de GPT por ese canal devolvió ceros y se descartó. El rescate efectivo se hizo con OrangeFox.

## Segunda iteración

El trampolín conserva la dirección original de LK en una página reservada
dentro del Image. DXE valida el FDT y sus reservas fijas y comprueba el CRC
antes y después de probar AllocatePages, FreePages, AllocatePool, FreePool
y GetMemoryMap. La memoria convencional queda confinada al heap del Image.
El FDT original y las reservas que describe quedan disponibles para un
futuro cargador Linux.

El diagnóstico valida las propiedades de video de LK y la reserva de la
primera superficie. Dibuja una banda verde con **BOOT SERVICES OK** o roja
con **BOOT SERVICES FAIL**. Verifica dos píxeles por relectura y no programa
DSI, panel ni DMA. En hardware deja diez segundos para observar el mensaje
antes de solicitar un reinicio PSCI. El watchdog de LK queda disponible como
respaldo. El ensayo limita B a un intento, con A previamente confirmado como
exitoso. El archivo Arch restaurable se verifica antes de grabar B.

QEMU verificó las asignaciones, el mapa de memoria, la integridad del FDT,
la lectura de vuelta del framebuffer y el reinicio. Se probó con el FDT
capturado de la tablet y se rechazó una reserva sintética superpuesta al heap.

En la tablet se observó la banda del diagnóstico. El registro de ATF del
ensayo `kernel_sz=0x0002daaa` muestra `wait for system reset` a los 18,377 s,
con `RGU STATUS=0`, y LineageOS volvió por sí solo a A. El motivo
`kernel_panic` que leyó Android correspondía al estado retenido previo.
Fastbootd restauró Arch y su arranque validó los seis hashes del perfil B.
Las imágenes comprobadas de A y ambas GPT coincidieron con el estado anterior.

### UFS y EFI Shell

Para UFS, el donor Xiaomi tiene un adaptador Block I/O de solo lectura para
LUN2 y el registro HCI en `0x112b0000`, que también figura en el DTS de
Lenovo. La geometría GPT, el área DMA y el estado de las colas tras LK
requieren validación específica antes de conectar ese controlador a la Shell.

La variante `tablet-ufs` añade una lectura acotada de registros estándar
UFSHCI tras validar la dirección en el FDT. Indica en pantalla si la controladora
está apagada, sin enlace, ocupada o inactiva. Mantiene el reinicio y el presupuesto
de un intento de la variante de diagnóstico. La prueba QEMU de almacenamiento
compila Shell y los controladores PCI UFS y SCSI de Mu y usa un LUN 2 emulado con
sectores de 4096 bytes. Es un banco separado del transporte MMIO de la Lenovo.

En la tablet se observó **UFS HCI OFF**. Esa banda se dibuja después de
superar las comprobaciones de Boot Services, CRC del FDT y relectura del
framebuffer. La versión del HCI se pudo leer y `HCE.EN` estaba en cero.
Queda por validar la inicialización propia de la
Lenovo antes de mandar comandos de lectura. La primera prueba en QEMU
enumeró únicamente LUN 0. Con LUN 0, 1 y 2 presentes, EFI Shell enumeró LUN 2
y reconoció su partición GPT. Leyó la cabecera primaria en LBA 1 y el marcador
en LBA 8, con sectores de 4096 bytes. El respaldo se abrió en solo lectura
y mantuvo su SHA-256.
Tras la prueba UFS se restauró de nuevo B, OrangeFox verificó los seis hashes,
se cotejaron A y ambas GPT y volvió a enumerar la consola USB de Arch.

## GRUB embebido

Los perfiles `qemu-grub` y `tablet-grub` reservan 64 MiB dentro de `mb_kernel`
para que DXE y GRUB dispongan de memoria. El DTB permanece en `0x47c80000`.
La aplicación GRUB ARM64 se carga desde el propio volumen de firmware con
una ruta de dispositivo EFI. GraphicsConsole presenta el framebuffer de LK
mediante GOP. El menú experimental tiene una entrada automática que vuelve a
UEFI y solicita el reinicio PSCI. El intento único de B hace que LK vuelva a A.

Preparar herramientas y módulos ARM64 de la misma versión de GRUB. El ensayo
usó GRUB 2.16-1. Con el árbol Mu preparado como se indicó arriba:

```sh
uefi/build-grub-stage1.sh /ruta/modulos/arm64-efi /ruta/grub.efi
uefi/build-firmware.sh /ruta/xiaomi-14t /ruta/build-grub-qemu qemu-grub /ruta/grub.efi
uefi/pack-boot.sh qemu-grub /ruta/build-grub-qemu/Build/TB375FC/DEBUG_CLANGPDB/FV/TB375FC.fd \
    /ruta/out-grub-qemu
uefi/test-qemu.sh /ruta/out-grub-qemu '' grub
```

Para una imagen de tablet, usar `tablet-grub` en ambos comandos y pasar la
clave AVB local a `pack-boot.sh`. QEMU mostró en el framebuffer la entrada
**TB375FC - Volver a Android A** y el contador inicial de seis segundos.
Al agotar el tiempo, GRUB retornó y PSCI terminó la VM.

### Pruebas del 1 de diciembre de 2026

- En hardware, ramoops registró el CRC intacto del DTB, el texto del menú
  aceptado por la consola de GRUB, el retorno a DXE y la solicitud PSCI.
  La tablet volvió automáticamente a LineageOS A. En el panel se distinguió
  un parpadeo verde seguido de la franja azul de UFS.
- La captura de QEMU mostró que GraphicsConsole entregaba los píxeles del
  texto con alfa cero. El perfil GRUB ahora escribe alfa opaco en la superficie
  de LK. La segunda captura de QEMU confirmó el texto opaco y el contador.
  El menú corregido también se vio en el panel de la tablet.
- La lectura de registros tras LK confirmó UFSHCI 4.0, revisión MediaTek
  `0x01440000`, referencia `0x3`, HCE apagado y ambas colas detenidas y vacías.
  Son las condiciones iniciales usadas por el port del Xiaomi 14T. Desde
  Arch se verificó que `sdc` corresponde al LUN 2 físico con 62480384 bloques
  de 4096 bytes.
- Los dos ensayos de GRUB restauraron Arch por fastbootd de OrangeFox A.
  El perfil de seis hashes de B se verificó después de la restauración.
  Las imágenes auditadas de A y ambas GPT coincidieron con la base.

### Lectura nativa acotada

`tablet-ufs-read` prueba el transporte aislado. `tablet-grub-ufs-read`
ejecuta la misma prueba al salir de GRUB. Ambos perfiles verifican la
topología DMA del DTB y el estado del HCI antes de reclamar la controladora.
Usan el reset y el arranque de enlace MT6897, con un buffer DMA reservado
dentro del Image. Las únicas operaciones de disco son READ CAPACITY(16) y
READ(10) de LBA 1 en LUN 2. La prueba valida el CRC de la cabecera y reporta
el CRC32 del sector completo. La referencia medida desde Linux es
`41fde572`. Se detiene HCE antes de devolver el control a LK.

En la tablet, con `tablet-grub-ufs-read` en `boot_b`, se vio el menú,
GRUB retornó a DXE y el driver inicializó el enlace. La lectura del LUN 2
validó la cabecera GPT primaria y devolvió `CRC=41FDE572` para su sector
de 4096 bytes, igual a la referencia. Ramoops registró `UFS GPT READ OK`
y el reinicio PSCI. Este ensayo solo lee la cabecera primaria. La próxima
etapa puede usar el transporte para exponer Block I/O de solo lectura y
cargar un kernel con el DTB y el mapa de memoria de la tablet.

Al terminar se restauró `boot_b` por fastbootd, se cotejaron A y ambas GPT
y se verificaron los seis hashes de B desde Arch `7.3.6-tb375fc`, con la
raíz ext4 activa en `archroot`.

### UFS desde GRUB

El perfil `tablet-grub-ufs-block` inicializa UFS antes de ejecutar GRUB y
publica el LUN 2 como EFI Block I/O de solo lectura. DiskIoDxe y PartitionDxe
identifican las particiones GPT. Esto también permite que GRUB identifique
el medio de 4096 bytes como disco duro. `WriteBlocks` devuelve
`EFI_WRITE_PROTECTED` y el transporte solo emite comandos de lectura de
bloques. Al salir de GRUB, se desconectan los protocolos y se apaga HCE
antes de reiniciar.

```sh
uefi/build-grub-stage1.sh /ruta/modulos/arm64-efi /ruta/grub-storage.efi storage
uefi/build-firmware.sh /ruta/xiaomi-14t /ruta/build-ufs tablet-grub-ufs-block /ruta/grub-storage.efi
uefi/pack-boot.sh tablet-grub-ufs-block /ruta/build-ufs/Build/TB375FC/DEBUG_CLANGPDB/FV/TB375FC.fd \
    /ruta/out-ufs /ruta/clave-local-avb.pem
```

La entrada de prueba localiza `archroot` por su UUID y lee `os-release`,
los primeros 64 bytes de `/boot/Image` y los primeros 16 bytes del
initramfs. En QEMU, GRUB ARM64 hizo las tres lecturas en una ext4 GPT con
sectores de 4096 bytes. El disco virtual se abrió en solo lectura y mantuvo
su SHA-256. [Enumeración de discos de GRUB EFI](https://raw.githubusercontent.com/rhboot/grub2/master/grub-core/disk/efi/efidisk.c)

Para encadenar ensayos, verificar el respaldo firmado de Arch, escribir la
nueva imagen solo en `boot_b` desde fastbootd A y armar un solo intento de B
desde OrangeFox A. Si Lineage A vuelve y el registro confirma el éxito,
la imagen experimental puede quedar en B para repetirla o reemplazarla
directamente con la siguiente. Fastbootd A sigue siendo la ruta para volver
a instalar el `boot_b` de Arch cuando se necesite usarlo. El fastboot
físico sigue disponible si falla el retorno automático.

En hardware, el registro de la prueba del 1 de diciembre confirmó
`UFS BLOCK IO OK`, `GRUB ARCH READ OK` y el reinicio PSCI con el CRC del DTB
original intacto. Tras escribir B se verificaron las imágenes auditadas de
A y ambas GPT contra la base. LineageOS A completó el arranque y B quedó con
la imagen experimental. El archivo firmado de Arch se verificó antes del
ensayo y sigue disponible para restaurarlo. La prueba termina después de leer
los archivos y volver a UEFI. El arranque de Arch desde GRUB queda para la
siguiente etapa.

### Carga del kernel desde UFS

`tablet-grub-ufs-load` amplía el área de la imagen a 124 MiB
(`0x40000000–0x47c00000`) dentro de `mb_kernel`, con el DTB de LK en
`0x47c80000`. DXE rechaza reservas del DTB que se superpongan a la imagen.
El perfil usa el mismo Block I/O de solo lectura.

```sh
uefi/build-grub-stage1.sh /ruta/modulos/arm64-efi /ruta/grub-load.efi load
uefi/build-firmware.sh /ruta/xiaomi-14t /ruta/build-load tablet-grub-ufs-load /ruta/grub-load.efi
uefi/pack-boot.sh tablet-grub-ufs-load /ruta/build-load/Build/TB375FC/DEBUG_CLANGPDB/FV/TB375FC.fd \
    /ruta/out-load /ruta/clave-local-avb.pem
```

GRUB carga en RAM todo `/boot/Image` mediante `linux`, registra
`/boot/initramfs-linux.img` mediante `initrd` y lee el archivo completo
para calcular su SHA-256. En kernels EFI actuales, el stub obtiene el
initramfs mediante LoadFile2 al ejecutar `boot`. Este perfil sale a UEFI
después de comprobar las lecturas y reinicia a A. En QEMU pasó con el
kernel ARM64 de la Lenovo y un initramfs de prueba de 15,9 MB. El SHA-256
del initramfs coincidió y la imagen de disco de solo lectura conservó su
hash. [Cargador EFI de GRUB](https://raw.githubusercontent.com/rhboot/grub2/master/grub-core/loader/efi/linux.c)

En la tablet, el registro confirmó `GRUB KERNEL LOAD OK` y
`GRUB INITRD READ OK`. Se verificaron el CRC de la cabecera GPT primaria,
el CRC intacto del DTB y el reinicio PSCI. Las imágenes auditadas de A y
ambas GPT coincidieron con la base antes del intento. LineageOS A
completó su arranque y `boot_b` conserva esta imagen experimental.

El `Image` distribuido por Arch Linux ARM en `/boot` difiere del kernel
personalizado del respaldo de B. Para transferir control al kernel de la
Lenovo hay que darle un DTB de placa que conserve las reservas de LK y los
datos que agregue el stub EFI. El kernel de respaldo selecciona un DTB
embebido en `setup_machine_fdt`, por lo que necesita conservar esos datos
en la ruta EFI. Linux usa el mapa EFI para definir su RAM en esa ruta.
El mapa actual solo expone la arena de diagnóstico y queda por ampliarlo
antes de arrancar Linux.

### Primer arranque de Arch desde EFI

`tablet-grub-arch` usa el kernel `7.3.6-tb375fc` del respaldo de Arch con
[el parche de traspaso EFI](../../kernel/tb375fc-efi-kernel.patch). Para prepararlo se
reutilizan su configuración, su initramfs interno y el DTB de placa
`video-board.dtb` con 4096 bytes adicionales para las propiedades EFI.
La entrada de GRUB carga ese kernel desde `/boot/tb375fc-efi/Image` en
`archroot` y ejecuta `boot`. El kernel de distribución y sus archivos
en `/boot` se conservan.

El firmware entrega al stub una copia del DTB de LK. El kernel incorpora
las cinco propiedades EFI al DTB nativo, conserva sus bancos de RAM y
sus reservas, y mantiene las comprobaciones existentes de Wi-Fi y GPUEB.
Se comprobó que el DTB nativo cubre las 37 reservas fijas del DTB capturado.
DXE añade 256 MiB de RAM para la carga PE tras verificar que el intervalo
está dentro del banco descrito y fuera de las reservas. Se desactiva la
controladora UFS de UEFI en `ExitBootServices` antes de que Linux la reclame.
La prueba enmascara `tb375fc-slot-keep.service` para mantener un solo
intento de B y deja desactivados los servicios EFI en tiempo de ejecución.

El 1 de diciembre de 2026 la tablet arrancó el kernel Lenovo desde GRUB
en `boot_b`. Linux reportó EFI 2.7, aceptó los parámetros EFI usando el DTB
nativo, conservó los bancos de RAM de la placa y montó el ext4 de
`archroot` (`/dev/sdc83`). Se verificó `multi-user.target` activo y
`MemTotal` de 11277384 kB. Desde ese Arch se cotejaron los seis hashes
auditados de A y las dos GPT con la base. La tablet quedó en Arch con
el firmware experimental en B y el respaldo original disponible.

```sh
uefi/build-storage-qemu.sh /ruta/xiaomi-14t /ruta/build-storage
uefi/test-storage-qemu.sh /ruta/build-storage /ruta/ensayo-storage
```

## UART0

El perfil `tablet-uart` comprueba el UART0 que LK describe en el DTB.
Hace eco local de tres bytes por el modo loopback del 8250. Comprueba que
el puerto esté inactivo y sin DMA antes de activar el loopback, limita la
espera y restaura el registro de módem. Conserva el reloj, el baud rate y
el multiplexado de pines. La salida normal también verifica que DLAB esté
apagado antes de escribir en THR.

El resultado aparece en la franja azul de DXE. El firmware también lo
registra en la consola ramoops que recupera el slot A. OrangeFox confirmó
una reserva de 896 KiB a partir de `0x48090000`, con 256 KiB de consola,
512 KiB de pmsg y ftrace desactivado. Eso sitúa la consola en `0x480b0000`.
El USB ACM de Arch se puede usar para recuperar evidencia y verificar
Arch tras la restauración. La señal física de UART0 viaja por otro canal.

El 1 de diciembre de 2026, la TB375FC devolvió los tres bytes de prueba y
registró `TB375FC: UART LOOP OK` en ramoops. A volvió a arrancar tras el
único intento de B y la PC recuperó el texto por ADB. En el banco de pruebas
se verificaron también la restauración de MCR tras un timeout o un byte
incorrecto y los bloqueos de DMA y DLAB. Queda por comprobar la señal
en los pines externos.

Tras el ensayo se restauró Arch en B, se verificaron sus seis hashes desde
Arch en ejecución y se compararon las imágenes auditadas de A y ambas GPT
con el estado inicial.

### Botones físicos en GRUB

El perfil `tablet-grub-buttons` es un ensayo independiente del arranque de
Arch. Usa el controlador de teclado MT6897 para volumen abajo y lee el
estado de volumen arriba y encendido del PMIC MT6363 mediante PMIF. El
controlador EFI entrega flechas y Enter a GRUB, filtra rebotes y requiere
soltar todos los botones antes de aceptar otra pulsación. El menú tiene 60 s
de espera inicial, 60 s de inactividad una vez iniciada la interacción y un
límite de 120 s. La recarga del watchdog heredado queda acotada al ensayo.

La entrada predeterminada y la segunda opción salen al firmware y reinician.
El intento único de B hace que LK vuelva a LineageOS A. El ensayo registra
los tres botones y la entrada elegida en ramoops. Para repetirlo se rearma B
desde OrangeFox A con la misma imagen experimental.

Construcción con los módulos ARM64 de GRUB y el checkout de Mu documentados
arriba:

```sh
uefi/build-grub-stage1.sh /ruta/modulos/arm64-efi /ruta/grub-buttons.efi buttons
uefi/build-firmware.sh /ruta/xiaomi-14t /ruta/build-buttons tablet-grub-buttons /ruta/grub-buttons.efi
uefi/pack-boot.sh tablet-grub-buttons /ruta/build-buttons/Build/TB375FC/DEBUG_CLANGPDB/FV/TB375FC.fd \
    /ruta/out-buttons /ruta/clave-local-avb.pem
```

En el primer ensayo se observó en la tablet que volumen abajo y arriba
movían la selección y que un toque breve de encendido confirmaba la
entrada. B conservó la marca de arranque exitoso del ensayo anterior y la
el menú volvió a aparecer tras el reinicio. Desde fastboot físico se volvió a A
sin escribir otra imagen. El siguiente intento verifica por relectura
que B tenga un solo intento y que su marca de éxito esté desactivada.

La segunda ejecución agotó la espera sin intervención. Ramoops registró
`GRUB BUTTON DEFAULT`, el retorno a DXE y la solicitud de reinicio PSCI.
LineageOS A completó el arranque y la imagen de prueba se conservó en B.

### Selección de LineageOS desde GRUB

`tablet-grub-lineage` ofrece una entrada para LineageOS A. La opción de
reinicio deja que LK elija el slot según la prioridad habitual. El timeout
de la entrada predeterminada no solicita un cambio de prioridad.

Al confirmar LineageOS, GRUB vuelve a DXE. El firmware comprueba la geometría
del LUN, la GPT y el CRC del registro A/B en `misc`. Solo cambia las
prioridades, recalcula el CRC, escribe con FUA y relee el sector completo.
El perfil no instala EFI Block I/O escribible. LK sigue encargado de
arrancar LineageOS con su ruta normal. Este flujo usa LineageOS en A y el
gestor en B en la prueba.

**Resultado en hardware.** Se seleccionó LineageOS con volumen abajo y
encendido. En OrangeFox se cotejó el registro después de que LineageOS
completó su arranque. La prioridad de A pasó de 14 a 15, la de B de 15 a 14
y B conservó un intento. Ambos registros tenían CRC válido. El intento
restante en B permite distinguir esta ruta del retorno por agotamiento
de intentos. El cotejo posterior confirmó las imágenes auditadas de A y
ambas GPT. La imagen experimental de B conservó su SHA-256.

### Ensayo de arranque directo con dos entradas

`tablet-grub-dual` conserva la ruta EFI de Arch y agrega una entrada Linux
EFI para LineageOS. Ambas leen UFS desde GRUB. La entrada de LineageOS no
cambia prioridades en `misc`. Durante el ensayo en B, LK vuelve a A si el
kernel de prueba se reinicia antes de completar el arranque.

Se extrajeron de la tablet el kernel de `boot_a`, el ramdisk genérico de
`init_boot_a` y el fragmento normal de `vendor_boot_a`. Se usó el DTB
capturado desde OrangeFox A, con el selector de modo normal y sin los
punteros al initrd anterior. El DTB de LK que usa UEFI queda intacto.
Para Android se agregaron al mapa EFI dos ventanas comprobadas contra las
reservas fijas de ambos DTB y las del kernel nativo de Arch.

El primer arranque directo ejecutó el kernel Aphelion y falló al montar la
raíz. La única corrección entre los dos ensayos de Android fue sustituir
el initramfs por un flujo gzip con los dos archivos CPIO verificados y su
tráiler bootconfig. El segundo llegó a iniciar servicios de Android y
registró un reinicio en modo recovery a los 36 s. Durante ese arranque se
registraron errores UFS, también presentes en un registro anterior de
LineageOS. La causa del reinicio queda sin confirmar. LK volvió a
LineageOS desde A en ambas pruebas.

### Ensayo de LineageOS con el DTB del arranque normal

El ensayo usa una entrada automática de GRUB en `boot_b` y conserva el
kernel y el initramfs corregido extraídos de la tablet. GRUB lee los
archivos desde UFS y carga el kernel EFI en la misma sesión. Para
validarlo se requiere `sys.boot_completed=1` y la marca
`tb375fc.lineage_trial=normal-dtb` en `/proc/cmdline` del mismo
arranque.

Se reconstruyó el DTB normal desde el árbol expuesto por LineageOS en
`/sys/firmware/devicetree/base`. El árbol conserva las reservas fijas
de SCP, incluyendo su firmware, la memoria compartida y la región EMI.
Se quitaron los punteros al initrd previo y la semilla de arranque
anterior. Las reservas fijas se cotejaron con las ventanas de carga de
EFI. Fastbootd grabó únicamente `boot_b`. La lectura posterior cotejó
su hash, las imágenes auditadas de A y las dos copias de la GPT.

El primer intento llegó a `init` y falló en `io_serial_in`, llamado
desde `mtk8250_runtime_suspend`. El fallo ocurrió a 1,4 s, antes de
validar el SCP. El registro también mostró fallos de asignación para
`mkp-kernel-code-protection-memory` y `ssmr-reserved-cma-memory`.
LineageOS completó luego el arranque de respaldo por A.

Para el segundo intento se copiaron las propiedades del árbol normal al
DTB binario de LK, conservando el orden de todos los nodos comunes,
incluidos los UART. Se verificó la igualdad de las propiedades y las
reservas de SCP. Solo se reemplazó el DTB de la entrada de LineageOS en
UFS. La tablet volvió a A y `/proc/cmdline` carecía de la marca del
ensayo. La captura posterior de `ramoops` y `expdb` no permitió
identificar la traza del segundo fallo.

El kernel original reemplaza su mapa de RAM del DTB por el mapa EFI
antes de resolver las reservas dinámicas. En el arranque normal,
LineageOS reserva 64 KiB para MKP en `0x40000000` y 160 MiB para SSMR
desde `0x136000000`. Las ventanas EFI de este prototipo omiten ambos
rangos. Queda por validar un handoff que conserve el mapa nativo y
permita ambas reservas.

### Arranque nativo de LineageOS desde GRUB

La configuración `grub-lineage-native.cfg` carga una aplicación EFI
pequeña. GRUB le entrega el kernel original y el initramfs que ya están
en UFS mediante el protocolo EFI LoadFile2. La aplicación copia el DTB,
mantiene el mapa de RAM y las reservas, y actualiza `/chosen` con la
ubicación del initramfs. Una vez que UEFI libera la controladora UFS,
entra al kernel por el protocolo nativo de ARM64. El kernel recibe el
DTB en `x0`, los registros `x1` a `x3` en cero, y la MMU desactivada.

`build-firmware.sh` compila `TB375FCNativeLineage.efi` junto con el
firmware. `prepare-native-lineage.py` genera `native.efi` y un
encabezado de tamaños de 16 bytes a partir del `Image` y el initramfs.
GRUB lee los tres archivos como partes del mismo payload. El cargador
respeta el tamaño del kernel en memoria, que incluye BSS, antes de
ubicar el initramfs. El perfil del laboratorio sigue usando las
comprobaciones de UFS y el procedimiento de firmado de B.

QEMU verificó la entrada ARM64, el rango de memoria del DTB y el contenido
del initramfs al final de la transferencia. También comprobó que el DTB
entregado al kernel carecía de las propiedades del mapa EFI.

En la tablet, el primer ensayo nativo superó la inicialización del UART
que había fallado con la entrada EFI. El kernel llegó a `init`, que
terminó con código 1 a los 2,48 s. Se observó el arranque de respaldo en
A. Tras grabar el firmware se cotejó el hash de `boot_b`, las imágenes
auditadas de A y las dos GPT.

**Validado en hardware.** El segundo ensayo reutilizó la misma imagen de
`boot_b`. El DTB incorporó las dos reservas observadas en el arranque
normal de LK B, `sspm_ap-shared` en `0x9f06f000` y
`debug_met_res-ram` en `0x9f17f000`. Se habilitó el registro temprano
en el mismo DTB. LineageOS completó el arranque en 50 s desde el reinicio
solicitado. En esa sesión se observaron `sys.boot_completed=1` y
`tb375fc.lineage_trial=native-memory` en `/proc/cmdline`. Android usó
el sistema instalado con sufijo `_a`. `/vendor` y `/data` estaban
montados y la sesión siguió operativa por ADB.

El árbol activo conservó los 12 GiB de RAM del DTB. El kernel registró
la asignación de MKP en `0x40000000` (64 KiB) y de SSMR en
`0x136000000` (160 MiB). El controlador SCP inicializó su memoria
compartida. El mismo ensayo cambió las reservas de LK B y habilitó los
registros, por lo que no aísla cuál de esos cambios evitó la salida de
`init`. La sesión de prueba quedó iniciada en LineageOS.

### Arranque directo de OrangeFox

La segunda entrada de GRUB usa la misma aplicación EFI y el mismo kernel
que LineageOS. Carga el fragmento de OrangeFox extraído de `vendor_boot_a`
junto con el ramdisk de plataforma y el genérico, en un initramfs separado.
Se conserva el mapa de memoria ya validado con LK B. El DTB de la entrada
usa el modo recovery capturado en OrangeFox.

La prueba arranca GRUB desde `boot_b` y carga el recovery desde UFS en la
misma sesión. El resultado se confirma con la marca
`tb375fc.recovery_trial=orangefox-native` en `/proc/cmdline`, el modo
recovery y el proceso de OrangeFox en ejecución. La ruta de rescate de
LK a OrangeFox A queda disponible.

**Validado en hardware.** La entrada de OrangeFox se seleccionó
automáticamente en un intento de B. ADB enumeró la tablet como
`recovery`, `init.svc.recovery` informó `running` y `/proc/cmdline`
contenía la marca de GRUB. El registro de OrangeFox confirmó que su
script de inicio se ejecutó. Las imágenes de A, ambas GPT y los archivos
ya validados de LineageOS coincidieron con sus hashes de referencia.
La tablet quedó en el recovery de la prueba.

### Menú de LineageOS, OrangeFox y Arch

El menú combinado usa la entrada EFI ya probada de Arch y las dos
entradas nativas para LineageOS y OrangeFox. El perfil directo comprueba
el framebuffer con un píxel y restaura su valor en el mismo paso.
Las franjas de DXE y UFS se reservan para los perfiles de diagnóstico.
Los registros de firmware siguen disponibles por UART y ramoops.

**Validado en hardware.** El perfil de prueba seleccionó Arch
automáticamente en B. Por USB se verificó el kernel `7.3.6-tb375fc`,
el traspaso EFI con el DTB nativo y `multi-user.target` activo. La raíz
era el ext4 de `archroot` en `/dev/sdc83`. En pantalla se observó GRUB
directamente, sin las franjas de diagnóstico. Se cotejaron los archivos
de las tres entradas. Desde Arch en ejecución se verificó que las
imágenes de A y ambas GPT siguieran coincidiendo con la referencia.
Tras quitar la salida visual del cargador nativo,
QEMU volvió a verificar el DTB y el initramfs que usan las entradas
de LineageOS y OrangeFox.

El fastboot físico de A reportó `unlocked: no` y `secure: yes`.
El LK de A tiene una versión distinta al LK del laboratorio en B.
La clave de la imagen experimental tampoco coincide con el descriptor
encadenado de `boot` en `vbmeta_a`. Existe una copia completa de
`boot_a` y su SHA-256 coincide con el de la partición instalada.
Antes de migrar hay que validar una cadena que acepte la imagen en A y
comprobar la restauración de A desde una ruta independiente de su
`boot_a`. B sigue disponible para ese trabajo.

### Preparación del arranque en A

La clave de prueba de los releases de Aphelion verifica tanto la firma
como el descriptor de hash del respaldo completo de `boot_a`.
Su clave pública coincide con la que declara `vbmeta_a` para `boot`.
Se generó una imagen del menú con esa misma clave y el formato completo
de 64 MiB, conservando `vbmeta_a` y el LK de A.

El menú de A usa DTB separados para LineageOS y OrangeFox con las
reservas del LK de A. Ambos reutilizan el kernel y los initramfs ya
instalados en UFS. El agente stock de MediaTek leyó la cabecera de
`boot_a` desde preloader y devolvió los mismos bytes que el respaldo,
con Android y OrangeFox apagados.

El agente stock también cotejó el pie AVB y ambas GPT. La sesión USB se
detuvo al releer el selector de slots después de una escritura, así
que se pasó a Arch en B para instalar la imagen. Desde Arch se cotejaron
los respaldos de A y B, se escribió únicamente la imagen de `boot_a`,
se verificó su SHA-256 por relectura y se configuró un intento de A con
B disponible como respaldo.

**LineageOS validado desde A.** La tablet arrancó la imagen firmada con
la clave de Aphelion. En la misma sesión se comprobaron
`tb375fc.slot_a_trial=1`, `tb375fc.lineage_trial=native-memory` y
`sys.boot_completed=1`. Android montó `/vendor` y `/data`. El kernel
registró las reservas de MKP y SSMR en sus direcciones originales. El HAL
de arranque informó A activo y marcado como exitoso.

**OrangeFox validado desde A.** Tras seleccionar la segunda entrada de
GRUB, ADB enumeró la tablet como `recovery`. El proceso de OrangeFox
estaba activo y la línea de comandos incluía las marcas de A y del
recovery nativo. El HAL confirmó que A seguía activo y exitoso.

**Arch validado desde A.** La tercera entrada inició
`7.3.6-tb375fc` con el traspaso EFI, montó `archroot` en
`/dev/sdc83` y alcanzó `multi-user.target`. Se cotejaron el menú
instalado en A, la imagen de respaldo de B, las otras imágenes
auditadas de A y ambas GPT.

### Menú con letra grande

Las entradas son `LineageOS 24.0`, `OrangeFox Recovery` y `Arch Linux`.
LineageOS queda seleccionado con cinco segundos de espera.
La versión se tomó de `ro.lineage.version` del sistema instalado.

La primera imagen con fuente PF2 y `gfxterm` se verificó en `boot_a`.
LineageOS completó el arranque predeterminado desde A. El operador
confirmó el aumento de tamaño y observó lentitud en los botones y unos
35 segundos entre la selección y la aparición de LineageOS.

Una variante escaló la consola de texto EFI y evitó limpiar el búfer de
lectura UFS. En hardware se observó un parpadeo, seguido del arranque de
respaldo en B. No se pudo aislar el punto de fallo. Desde Arch se
restauró la imagen anterior y se verificó su hash por relectura.

El ensayo de rendimiento conserva el menú grande que arrancó en A. Al
elegir una opción, vuelve a la consola de texto para cargar el sistema.
Registra el inicio de GRUB, la confirmación por botón y la entrega de
control al kernel en UART y ramoops. Así se puede medir el tramo del
cargador independientemente de la animación de Android.

QEMU confirmó que la entrada predeterminada pasa a la consola y muestra
`Cargando LineageOS 24.0`. Se verificó por lectura la instalación del
ensayo en `boot_b` desde Arch por USB, con un solo intento y A como
respaldo. ADB apareció después de la ventana inicial. La línea de
comandos confirmó el arranque nativo del ensayo en B y Android
informó `sys.boot_completed=1`.

El operador observó unos 5 s desde confirmar LineageOS hasta
«Cargando» y otros 22 s hasta la animación. En ese arranque, el registro
del kernel ubicó la carga de 186 módulos en 4,91 s. Android inició
SurfaceFlinger a los 17,58 s y `bootanim` a los 20,15 s medidos desde
el arranque del kernel. Esto sitúa la mayor parte del segundo tramo
dentro de Android. La diferencia cercana a 2 s es una estimación que
incluye cualquier demora entre iniciar `bootanim` y ver el primer
cuadro. No hubo marcas del firmware disponibles en ramoops para
medir ese tramo por separado.

El menú compacto baja la fuente de 48 a 40 píxeles. GRUB actualiza el
rectángulo de las tres opciones al mover la selección, y el contador
de cinco segundos tiene su propio rectángulo. En QEMU se verificó el
renderizado y se eligió OrangeFox con una pulsación de abajo seguida
de Intro. La prueba física conservó A y verificó por relectura la imagen
nueva en B. ADB confirmó después `sys.boot_completed=1`, la marca del
arranque nativo desde B y el inicio de `bootanim` a los 19,03 s.
Queda pendiente la medición de los botones en el panel de la tablet.

El operador confirmó después que el tema compacto cambió el estilo y
conservó la lentitud. El checkpoint restauró el menú de texto clásico
en `boot_a`, conservando los nombres y los cinco segundos. Se verificó
la escritura por hash y LineageOS 24.0 arrancó desde A. El HAL confirmó
que A quedó activo y marcado como exitoso.
