> Historical lab record for one 12 GiB PRC unit. Paths and device values are examples. See the [current hardware status](../README.md) before using it. Earlier camera bus assignments were superseded by the physical ID measurements.

# Cámara TB375FC — estado y plan

Objetivo: habilitar ambas cámaras (principal trasera + frontal) en Arch slot B,
kernel `7.3.5-tb375fc`, sin romper el boot. Referencia segura:
`builds/tb375fc-mainline/signed/usb-c-dp-intf-test/boot.img`.

Estado inicial del 21 de noviembre: buses de cámara registrados en Arch y revisión de la
alimentación en curso. Para los resultados en hardware ver la última sección.

## Fase 0 — hallazgos verificados

### Buses I2C (inventario inicial, antes de la comprobación en Lineage)

| Nodo | Alias | Status DT | Adaptador |
|---|---|---|---|
| i2c@11280000 | i2c0 | okay | i2c-5 |
| i2c@11b70000 | i2c1 | disabled | — |
| i2c@11b71000 | i2c2 | disabled | — |
| i2c@11b72000 | i2c3 | okay | i2c-10 |
| **i2c@11b73000** | **i2c4 — cámara principal** | **disabled** | — |
| i2c@11cc0000..11cc3000 | i2c5–8 | disabled | — |
| **i2c@11d00000** | **i2c9 — cámara frontal** | **disabled** | — |
| i2c@11d01000 | i2c10 | disabled | — |
| i2c@11d02000 | i2c11 | okay | i2c-11 |
| i2c@11f00000 | i2c12 | disabled | — |
| i2c@11f01000 | i2c13 | okay | i2c-12 |

La asignación de cámaras de esta tabla quedó corregida al comparar los
enlaces `of_node` de Lineage y Arch. Usar 0x11b71000 para la trasera y
0x11cc1000 para la frontal.

### Cableado de cámara (DTBO de Lineage, `/tmp/tb375fc_dtbo.dts`, 2736 líneas)

- **Principal (fragment@50 → `&i2c4`**, clock-frequency 1 MHz):
  - `sensor0@10`: `compatible="mediatek,imgsensor"`,
    `sensor-names="gc13a0_mipi_raw","ov13b10_mipi_raw"`,
    `dovdd-supply=&mt6368_vsim2`, `afvdd-supply=&mt6368_vibr` (VCM),
    clocks de `&topckgen` (idx 0x96 0x95 0xbd 0x94 0x93 0x8f 0x8e + **mclk 0x0e**),
    port → `seninf_csi_port_1_in`.
  - `camera-af-main@c`: `mediatek,gt9772b`, reg 0x0c, port → endpoint AF de
    `mtk_composite_v4l2_2` (fragment@48).
  - `camera-eeprom0@50`: `mediatek,camera_eeprom`.
  - Pinctrl MTK: cam0 mclk_off/2/4/6/8ma, avdd1_off/on, dvdd1_off/on, rst_low/high.
  - Flash OCP811: pinctrl `flash_torch_high/low` (pinmux 0x7700),
    `flash_en_high/low` (0x7800).
- **Frontal (fragment@49 → `&i2c9`**, 400 kHz):
  - `sensor1@10`: `mediatek,imgsensor`,
    `sensor-names="s5k4h7_mipi_raw","sc820cs_mipi_raw"`,
    `dovdd-supply=&mt6368_vsim2`, mclk topckgen **idx 0x10**,
    port → `seninf_csi_port_0_in`.
  - `camera-eeprom1@50`: `mediatek,camera_eeprom`.
  - Pinctrl cam1 (mclk/avdd1/dvdd1/rst).
- El DTBO NO contiene nodo SCP. La variante física de sensor de esta unidad
  (GC13A0 u OV13B10 / S5K4H7 u SC820CS) sigue sin confirmarse: se sabrá con
  probe i2c + MCLK en fase 1 o con dmesg de Lineage.

### SCP (coprocesador del ISP) — cuello de botella

- **El DTB en ejecución NO tiene nodo `scp@*` ni ningún nodo remoteproc.**
  `vcp@1ea00000` existe pero `status=disabled`; `mcupm@c0bf600` presente.
- `/sys/class/remoteproc/` vacío. Módulos: solo `mtk_cmdq_helper`/
  `mtk_cmdq_mailbox` cargados; `mtk_scpsys` builtin cargado.
- **`mtk_scp.ko` + `mtk_scp_ipi.ko` SÍ están compilados** en
  `/lib/modules/7.3.5-tb375fc/kernel/drivers/remoteproc/` (driver mainline
  `drivers/remoteproc/mtk_scp.c`, compatibles mt8183/8186/8188/8192/8195 —
  **falta `mt6897`**; carga firmware ELF por `request_firmware`).
- `/lib/firmware/mediatek/` tiene dirs mt8173…mt8196: **no hay mt6897** → sin
  firmware SCP instalado.
- Android: el firmware SCP lo precarga LK desde particiones **`scp_a`/`scp_b`
  (0,75 MiB c/u)** (GPT completo verificado; también vcp/ccu 0,75 MiB,
  mvpu_algo 8 MiB, gz 4 MiB, apusys, lenovocust 37,5 MiB). En /vendor/firmware
  hay un stub `remoteproc_scp` de 32 bytes.
- Nodo Android de referencia `scp@1c400000` (SRAM 2 MiB, 5 mailboxes, 6 IRQ,
  send/recv-tables, `scp-dram-region=enable`): **CONFIRMADO en
  `builds/tb375fc-mainline/private/prc-recovery/stock-regulators.dts` línea
  15057** (DTS stock Lenovo; también hay `sap@1c400000` deshabilitado junto).
  Es formato vendor: al portarlo hay que adaptarlo al binding mainline de
  `mtk_scp.c` (o viceversa). NO está en lineage.dts, current.dts,
  lineage_vb.dts, el DTBO de Lineage ni en el DTS de buntOS.
- Conflicto documentado en PERIFERICOS.md: en Arch la reserva VCP ocupa
  0xbf600000–0xbfdfffff, donde Lineage reserva el SCP (0xbf300000–0xbfdfffff).
  Resolver al habilitar SCP.

### Firmware de cámara en vendor.img (Lineage, montaje udisks SOLO LECTURA)

- `lib3a.ccu` (motor 3A) + librerías de tuning para los 4 sensores candidatos
  (gc13a0, ov13b10, s5k4h7, sc820cs) → ROM común a las dos variantes de sensor.
- HAL `isphal` + AIBD/AI depth presentes.

### Árbol del port (canónico)

- **`$LAB/kernels/linux-tb375fc-native-7.3.5`** — HEAD
  `722893d5a` "arm64: validate TB375FC radio and GPUEB handoffs against LK".
  **Tiene cambios locales sin commitear** (mtk DRM: mtk_crtc.c/h, mtk_disp_drv.h,
  mtk_dp.c, mtk_drm_drv.c… — trabajo USB-C DP en curso; no tocar).
- DTS de placa: `arch/arm64/boot/dts/mediatek/mt6897-lenovo-tb375fc.dts`;
  SoC: `mt6897.dtsi`. Otros árboles (tb375fc-linux, linux-tb375fc-7.3.5,
  linux-tb375fc) son snapshots anteriores.
- Out-dir de build: `builds/tb375fc-mainline/native-arch`.
- Kernel en vivo: `Linux alarm 7.3.5-tb375fc #1 SMP PREEMPT ... 2026-11-18`.
- Disco en la tablet: `/dev/root` ext4 130 GiB, **122 GiB libres** — de sobra
  para builds nativos.

### Verificado en vivo vía SSH (kernel 7.3.5-tb375fc corriendo)

- **MT6368 PMIC VIVO**: `spmi-0` con `0-04` (+regulator), `0-05`
  (+regulator), `0-09` (+rtc). 77 reguladores expuestos como
  `regulator.0…regulator.76` (numéricos; el mapa a nombres LDO pendiente —
  confirmar que `vsim2`/`vibr` están entre ellos).
- **i2c activos (solo 4)**: i2c-5→`11f01000`, i2c-10→`11b72000`,
  i2c-11→`11280000`, i2c-12→`11d02000` (coincide con la tabla de fase 0).
- El mapeo se confirmó más tarde por dirección física y se detalla en
  «Identificación física en Lineage».
- **Media stack**: `v4l2-core` e `imgsensor` NO cargados; cargado solo el
  stack DRM (`mediatek_drm`, panel nt36532). → drivers de cámara por portar.
- **debugfs**: `/sys/kernel/debug/clk` es **directorio** (layout nuevo,
  un archivo por clock) — el `grep mclk /sys/kernel/debug/clk` clásico ya
  no sirve; usar `ls /sys/kernel/debug/clk/ | grep -i topckgen` como root.

## Pendiente (fase 1, siguiente sesión)

0. **Confirmar rápido por SSH** (3 comandos, ~1 min):
   - `cat /proc/device-tree/soc/i2c@11b73000/status` y
     `cat /proc/device-tree/soc/i2c@11d00000/status` (esperado: disabled o
     ausente).
   - `ls /sys/kernel/debug/clk/ | grep -iE 'topckgen|mclk'` (como root,
     debugfs montado).
   - Mapa regulator→of_node para confirmar `vsim2`/`vibr` entre los 77.
1. ~~Localizar el nodo `scp@1c400000` exacto~~ **hecho**:
   `private/prc-recovery/stock-regulators.dts:15057` (ver sección SCP).
2. **Verificar en el árbol del port** (antes de escribir el dtsi):
   - driver `mediatek,imgsensor` ¿existe? (grep en el árbol; si no, portearlo
     de buntOS o del kernel de Lineage).
   - nodo `topckgen` ¿habilitado y con los clocks idx 0x0e/0x10/0x8f…?
   - reguladores MT6368: phandles `mt6368_vsim2`/`mt6368_vibr` disponibles.
   - nodo seninf/CSI con ports 0 y 1 (`seninf_csi_port_*_in`).
   - pinctrl MTK: ¿el driver del port soporta el formato `pinmux` MTK?
   - driver gt9772b (AF) y camera_eeprom: ¿existen?
3. **Leer `scp_b` (0,75 MiB)**: necesita el disco de la tablet visible desde la
   PC (antes aparecía como `/dev/sdc*`; ahora solo expone ACM) o `fastboot read`.
4. **Escribir `bringup/camera.dtsi`** (overlay, estilo de los existentes):
   habilitar i2c4/i2c9 + sensores + eeprom + AF + pinctrl + supplies + clocks;
   probar `probe-only` (MCLK + rails, `i2cdetect -y` en el bus correspondiente)
   ANTES de arrancar el pipeline completo.
5. **SCP**: parche de compatible `mediatek,mt6897-scp` en `mtk_scp.c` +
   resolver la reserva DRAM VCP/SCP + firmware `scp_b` (formato a inspeccionar:
   ELF vs crudo; LK lo precarga, el driver mainline espera `request_firmware`).
6. Tabla de riesgos/rollback: boot de referencia `usb-c-dp-intf-test` (firmado),
   imagen anterior en fastbootd, serie siempre disponible. Todo `=m` se compila
   como módulo; si solo cambia DTB, borrar `tb375fc-dtb.o` y relink.

## Identificación física en Lineage

La unidad probada confirmó `ov13b10_mipi_raw` atrás y
`sc820cs_mipi_raw` adelante mediante los mensajes `search_sensor`.
Los enlaces `of_node` de i2c-4 e i2c-9 confirmaron respectivamente
`0x11b71000` y `0x11cc1000`. El OV13B10 usa SENINF 1 y el SC820CS
usa SENINF 0. Las etiquetas del código de EEPROM no identifican el
sensor: Lineage imprime `s5k4h7_layout_no_ck` incluso al leer datos
asociados al SC820CS.

El registro del fabricante da el orden trasero reset, MCLK,
drive strength, DOVDD, AVDD1, DVDD1, AFVDD y liberación de reset.
Para el frontal da reset, MCLK, drive strength, DOVDD, DVDD1,
AVDD1 y liberación de reset. Los estados de pinctrl de referencia
usan reset GPIO116/GPIO118 y MCLK GPIO124/GPIO126. La captura
`builds/tb375fc-mainline/private/camera/lineage-sensor-identification.log`
incluye tiempos observados; estos son tiempos de las operaciones
del HAL y no reemplazan los requisitos eléctricos del sensor.
En el DT de referencia, AVDD1 de ambas cámaras aparece en GPIO36.
Confirmar si la alimentación es compartida antes de asignar
consumidores de regulador. Quedan por validar frecuencias,
tensiones, secuencia de apagado y captura CSI/V4L2 en Arch.

### Valores programados por el driver de esta unidad

Se extrajeron las tablas `pw_seq` del `imgsensor.ko` de Aphelion
en `builds/lineage24-aphelion/modules/current/vendor_dlkm/lib/modules`.
Las relocalizaciones ELF de `ov13b10_mipi_raw_entry` y
`sc820cs_mipi_raw_entry` apuntan a `.data+0x2ce0` y `.data+0x5020`.
Cada entrada contiene tres enteros LE de 32 bits. El orden e
identificadores se contrastaron con el log de encendido de Lineage.

| Sensor | MCLK | DOVDD | AVDD1/DVDD1 | AFVDD |
| --- | --- | --- | --- | --- |
| OV13B10 | 24 MHz, drive 6 mA | 1,8 V | GPIO habilitado; voltaje sin medir | 2,8 V |
| SC820CS | 24 MHz, drive 2 mA | 1,8 V | GPIO habilitado; voltaje sin medir | Sin paso AFVDD |

Los campos de espera programada del OV13B10 son 1, 0, 1, 1, 1,
5, 3 y 5 para reset bajo, reloj, drive, DOVDD, AVDD1, DVDD1,
AFVDD y reset alto. En el SC820CS son 1, 1, 1, 5, 9, 5 y 5,
con DVDD1 antes de AVDD1. El `1` de las entradas de alimentación
por GPIO significa habilitar la línea. La tabla no dice qué tensión
entrega el circuito detrás de ese GPIO. Los valores de esta tabla
son solicitudes del driver y no una medición eléctrica en el pin.

El OV13B10 de mainline valida 19,2 MHz y sus configuraciones de
PLL corresponden a ese reloj. La placa usa 24 MHz en Lineage.
Un match OF por sí solo no cubre esa diferencia. Se necesita
validar las tablas de modo/PLL para 24 MHz y confirmar AVDD1/DVDD1
antes de activar los sensores. El árbol local aún carece de un
receptor SENINF/ISP7SP apto para entregar un frame en este SoC.

## Prueba de buses y alimentación en Arch (2026-11-22)

El perfil experimental aplica `camera-i2c-only.dtsi` y
`camera-rails.dtsi` al DTS completo `usb-c-dp-intf-test.pre.dts`.
Con el primer boot firmado arrancó Plasma y el kernel registró el
touch Novatek, Wi-Fi conectado y Bluetooth encendido. Se verificaron
los seis hashes de B. En este arranque, la trasera quedó en
`i2c-12` (0x11b71000) y la frontal en `i2c-13` (0x11cc1000).
Usar las direcciones de los controladores para identificarlos, porque
el número dinámico de adaptador puede cambiar.

El framework de clocks reportó `camtg2` y `camtg4` a 24 MHz,
ambos sin consumidores. Todavía falta verificar la señal activa en
los pines. VIBR reportó 2,8 V con la salida deshabilitada.
VSIM2 inicialmente mostró 1,34 V porque el descriptor usaba las
direcciones absolutas de Aphelion en un regmap con base 0x30.
Por ejemplo, el selector absoluto 0x1d91 debe ser 0x1d61 en el
driver de Arch. El descriptor corregido usa 0x1b66 para habilitación,
0x1d60 para calibración y 0x1d61 para selector. Se contrastó el
mismo desfase en VIBR con los descriptores del módulo original.
Durante la prueba ambas salidas se mantuvieron deshabilitadas.

En el binario `imgsensor.ko` instalado, los descriptores de sensor están
en `.rodata+0x3640` (OV13B10) y `.rodata+0x3cd0` (SC820CS).
Para el primero se espera `0x560d42` en `0x300a–0x300c`.
Para el segundo se espera `0xd154` en `0x3107–0x3108`.
Las tablas contienen direcciones de bus de 8 bits `0x6c` y `0x20`
en ambos casos, equivalentes a `0x36` y `0x10` en Linux.
Falta observar un ACK y confirmar qué dirección usa cada módulo de esta unidad.

`signed/camera-rails-v2/boot.img` pasó AVB, se instaló desde Arch con
`install-boot-b-from-arch.sh` y volvió a responder por SSH. Después
del reinicio se verificaron de nuevo los seis hashes de B, el registro
del touch Novatek y Bluetooth encendido. VSIM2 reportó 1,8 V y VIBR
2,8 V, ambos deshabilitados y sin consumidores. VSIM2 leía selector
`0x03` y ajuste fino `0x0a`, que el driver interpreta como
1,7 V + 100 mV. Son lecturas del selector, sin medición en placa.
Quedan pendientes la secuencia controlada de GPIO, reset y MCLK, el
ACK de cada sensor y una captura real a través de SENINF/ISP7SP.

## Primer encendido e identificación en Arch (2026-11-22)

El diagnóstico `bringup/camera-probe/` reproduce la secuencia de
Lineage, con reset, MCLK, DOVDD, GPIO de alimentación y AFVDD trasera.
El GPIO36 de alimentación analógica se comparte y el módulo serializa
las pruebas. El DTBO de Lineage confirma GPIO124 para el MCLK trasero
y GPIO126 para el frontal. Se usaron GPIO145/146 y GPIO155/156 para
los buses respectivos, según el DT stock. Las únicas transacciones al
sensor seleccionan el registro de identificación y lo leen.

| Sensor | Controlador | Dirección I²C de 7 bits | ID leído | MCLK durante la lectura | DOVDD | AFVDD |
| --- | --- | --- | --- | --- | --- | --- |
| OV13B10 trasero | 0x11b71000 | 0x36 | 0x560d42 | 24 MHz | 1,8 V | 2,8 V |
| SC820CS frontal | 0x11cc1000 | 0x36 | 0xd154 | 24 MHz | 1,8 V | — |

MCLK y tensiones son lecturas del framework de Linux durante el encendido.
El ACK y el ID coincidente prueban que cada sensor llegó a responder.
Tras la prueba, los dos reguladores y los dos relojes volvieron a cero
consumidores. También se verificaron los seis hashes de B, el registro
del táctil y Bluetooth encendido. La primera autoactivación de Wi-Fi
falló antes de cargar el diagnóstico; la prueba se ejecutó por la
consola USB. Se reactivó el perfil guardado sin editarlo y se confirmó
que volvieron Wi-Fi y SSH.

Para reproducir desde `~/xiaoxin` con el build de Arch existente y el
parche VSIM2 aplicado:

```bash
base=builds/tb375fc-mainline
repos/tb375fc-arch/scripts/build-camera-id.sh \
  kernels/linux-tb375fc-native-7.3.5 "$base/native-arch" \
  "$base/camera-preserve/camera-rails.dts" \
  "$base/private/prc-recovery/linux-development.pem" \
  "$base/signed/camera-id-repro"
```

La imagen probada quedó en `signed/camera-id-v2/boot.img`, instalada
con `install-boot-b-from-arch.sh`. Para repetir en ese kernel, copiar
`module/tb375fc-camera-id.ko` a Arch y ejecutar como root:

```bash
insmod /var/tmp/tb375fc-camera-id.ko
dmesg | grep 'tb375fc-camera-id'
grep -E 'camera-(afvdd|dovdd)' /sys/kernel/debug/regulator/regulator_summary
grep -E 'camtg[24]' /sys/kernel/debug/clk/clk_summary
rmmod tb375fc_camera_id
```

La captura sigue pendiente. El siguiente punto de integración es
SENINF en 0x1a00e000 con ANA-RX en 0x11c80000. El DTBO de referencia
usa puerto 0 para la frontal, con `dphy-settle-delay-dt=0x11`, y
puerto 1 para la trasera, con `hs-trail-parameter=0x20`.

## Integración con Plasma Camera y primer proveedor CAMSYS_MAIN

La aplicación instalada es `plasma-camera 26.08.3-1`, con
`libcamera 0.7.2-4`. El binario importa `libcamera::CameraManager::start()`
y `CameraManager::cameras()`. En la tablet no había dispositivos
`/dev/media*`, `/dev/v4l-subdev*` ni `/dev/video*`. Para que la app liste
las cámaras habrá que registrar la topología real de captura y confirmar
que libcamera reconoce esa topología. La prueba de ID no crea nodos de video.

Referencia local para el receptor y la captura:
`repos/mt6897-camera-reference`, revisión
`6bceb1b8e3444dd6caf80ad7470c9e57bbdcd1ab`.
Usar `mtkcam/camsys/isp7sp/cam/`, especialmente
`mtk_cam-plat-mt6897.c`, `mtk_cam-seninf-drv.c`,
`mtk_csi_phy_3_0/` y `mtk_cam-sv.c`. Se confirmó que el módulo
`mtk-cam-isp7sp.ko` de Lineage importa servicios CCU y RPMsg. El Kbuild
vendor también depende de cabeceras y servicios del kernel Android.
La serie ISP7.x de MT8188 sirve como referencia de API V4L2, con PHY
y descripciones de hardware distintos.

El primer componente adaptado al kernel de Arch es
`drivers/clk/mediatek/clk-mt6897-cam.c`. Los tres gates que pide el
nodo SENINF se verificaron en `cam_m_clks` de `clk-mt6897-cam.ko` de
Lineage. El bloque está en `0x1a000000`, con estado, SET y CLR en
`0x0`, `0x4` y `0x8`. Bits 4 y 10 para CAM y SENINF con padre
`cam`; bit 9 para CAMTG con padre `camtm`. El proveedor de Arch usa
IDs consecutivos propios definidos en `mediatek,mt6897-clock.h`.
Se deben usar esos IDs al escribir el DTS, sin copiar los IDs Android
4, 10 y 9. Se omitió la lectura de estado del gate porque el consumidor
debe encender el dominio CAM_MAIN antes de acceder al bloque.

El objeto y el módulo ARM64 compilaron. Falta conectar el proveedor
al dispositivo SENINF, validar el dominio CAM_MAIN y la PHY CSI,
y entregar buffers reales a V4L2. La tablet conserva la imagen de
identificación validada. El proveedor nuevo aún carece de validación
en hardware.

### Imagen de prueba del proveedor

`bringup/camera-probe/camsys-clocks.dtsi` añade solamente el
controlador de reloj en 0x1a000000. Se concatena a
`camera-preserve/camera-rails.dts` y se usa como entrada de
`scripts/build-camera-id.sh`. La imagen firmada se generó en
`signed/camera-clocks/boot.img`. El módulo externo se compiló
contra el build de Arch con `ARCH=arm64 LLVM=1 LOCALVERSION=` y
vermagic `7.3.5-tb375fc SMP preempt mod_unload aarch64`.
Se carga manualmente. Los consumidores y dominios de cámara
todavía no forman parte de esta imagen, por lo que el registro
del proveedor no prueba la conmutación de sus gates.

Para la siguiente prueba, el DT stock conecta CAM_MAIN a
`mt6319_6_vbuck1` (phandle stock 0x74). El perfil de Arch ya tiene
ese nodo de regulador, pero carece de los subdominios de cámara.
SENINF declara los dominios CAM_MAIN (17) y CSI_RX (30).

`camera-clocks` arrancó en la tablet y pasó los seis hashes de B.
La consola USB confirmó el enlace de `1a000000.clock-controller` con
`clk-mt6897-cam`. El framework registró CAM y SENINF a 312 MHz y
CAMTG a 208 MHz. Las tres entradas tenían cero consumidores y
reportan la frecuencia del padre. El módulo quedó cargado hasta
el próximo reinicio.

### Prueba de los dominios y de los gates (2026-11-22)

Se extrajeron las relaciones de energía de la tabla
`scp_subdomain_mt6897_spm` en el módulo de Lineage. CAM_MAIN (17)
depende de CAM_VCORE (16), que depende de MM_INFRA (7). CSI_RX (30)
figura como dominio independiente. CAM_MAIN toma VMM de
`mt6319_6_vbuck1`; en el perfil activo el PMIC reportó 700 mV.

`camsys-power.dtsi` añade esa jerarquía y los ocho gates de
infraestructura de CAM_MAIN, más el gate invertido MM0 de CAM_VCORE
en el bit 1 de 0x1b20402c. La prueba sólo carga al ejecutar
`insmod tb375fc-camera-power.ko`. El módulo obtiene ambos dominios
por runtime PM, habilita los clocks descritos en el nodo de prueba y
lee CAMSYS_MAIN mientras está alimentado. Los bits 4, 9 y 10 deben
estar en cero con los gates activos y en uno al deshabilitarlos.
Luego libera CSI_RX y CAM_MAIN. No inicia los sensores ni CSI-2.

Para reproducir, habilitar `CONFIG_COMMON_CLK_MT6897_CAMSYS=y`
en el build activo antes de compilar. Los dominios usan los
proveedores de reloj durante su inicialización. Concatenar
`camera-rails.dts`, `camsys-clocks.dtsi` y `camsys-power.dtsi` en ese
orden y pasarlo como DTS base a `scripts/build-camera-id.sh`.
La imagen y los módulos de prueba se generaron en
`signed/camera-power/`.

**Resultado en hardware:** el kernel arrancó con la jerarquía anterior.
El módulo encendió CAM_MAIN y CSI_RX y la lectura en 0x1a000000 dio
`0x0ff0f9e0` con los gates activos y `0x0ff0fff0` al desactivarlos.
Con máscara `0x610` se observó 0 y luego `0x610`, respectivamente.
Al liberar las referencias, CAM_MAIN, CAM_VCORE y CSI_RX reportaron
`off-0` en genpd. Se descargó el módulo, se verificaron los seis hashes
de B y quedaron disponibles táctil, Bluetooth y Wi-Fi por SSH.
La imagen `camera-power` permanece instalada. La prueba confirma el
ciclo de energía y los gates. Aún falta recibir paquetes del sensor.

### Restauración por pantalla negra (2026-11-22)

Tras la prueba con `camera-power`, el usuario vio el logo de Lenovo
seguido de pantalla negra. Los registros persistentes anteriores
mostraban inicialización de DRM y framebuffer, y pstore estaba vacío
tras la restauración. El origen exacto del fallo visual sigue abierto.
Desde OrangeFox A con merge `none` se guardó y verificó el boot
experimental en `private/black-screen-restore.fTxiar/previous-boot.img`.
Se restauró el perfil estable `usb-c-dp-intf-test` escribiendo `boot_b`
y actualizando su entrada en el manifiesto de Arch. OrangeFox y Arch
verificaron los seis hashes de B. Arch mostró DSI conectado y activo,
retroiluminación encendida y KWin ejecutándose. El usuario confirmó que
volvió la imagen. Los cambios de cámara quedaron en el árbol local y
en las imágenes experimentales. La imagen estable carece de captura.

### Prueba D-PHY en CSI0 y CSI1

El perfil temporal `signed/camera-phy/boot.img` añade la ventana
ANA-RX de SENINF (0x11c80000, 0x30000 bytes). El diagnóstico sigue
la secuencia del código vendor `mtk_csi_phy_3_0` para el reset del
MAC, selección D-PHY sin split, bandgap y habilitación de
calibración de offset. Usa offsets de MAC TOP 0x4000 y 0xc000 y
los bloques analógicos A en 0 y 0x8000. Conserva los valores
iniciales y los restaura con CAM_MAIN y CSI_RX aún alimentados.

Por USB se observó en ambos puertos PHY_CTRL `0x0 → 0x1 → 0x0`,
bandgap `0x670013`, calibración habilitada `0x203f0000` y
restauración confirmada. Es una verificación de los bits, no del
resultado de la calibración. El contador del MAC quedó en cero
sin sensor transmitiendo. CAM_MAIN, CAM_VCORE y CSI_RX volvieron
a `off-0` y se descargó el módulo. El módulo exacto de la prueba
está en `camera-preserve/phy-analog-module/tb375fc-camera-power.ko`.
El fuente actualizado también se compila con `build-camera-id.sh`.

Los dos descriptores de sensor de `imgsensor.ko` indican cuatro
carriles y 24 MHz. Para probar tráfico queda configurar timing y
carriles por puerto, aplicar los datos eFuse de calibración y
programar en el sensor una tabla de streaming de Lineage.

Arch estable expuso las dos palabras CSI en `mtk-devinfo`, offsets
0x1d4 y 0x1d8. Se verificó que ambas tienen datos. El driver futuro
debe leerlas como celdas NVMEM por puerto, ya que pertenecen a cada
unidad. Se restauró el boot estable tras la prueba y se comprobó en
el arranque siguiente SDDM activo, DSI habilitado, retroiluminación
a 73 y coincidencia de los seis hashes del slot B.

### Preparación de transmisión OV13B10 a 24 MHz

`scripts/extract-ov13b10-video.py` extrae los símbolos
`ov13b10_init_setting` y `ov13b10_normal_video_setting` del
`imgsensor.ko` de Aphelion. La salida de esta revisión contiene
183 escrituras y programa 4208 × 2368. El extractor y el módulo
reservan 0x0100 para el arranque y apagado explícitos del stream.

El módulo `tb375fc-camera-id.ko` conserva identificación por defecto.
Con `rear_stream=1`, y sólo tras validar el ID del OV13B10, lee
`lenovo/tb375fc/ov13b10-video.bin` del directorio de firmware de Arch.
Carga las tablas, comprueba el tamaño programado y solicita streaming
durante 300 ms. Luego solicita standby, verifica su lectura y libera
reset, reloj y alimentación. El módulo compila para 7.3.5-tb375fc.
La lectura de 0x0100 indica el modo del sensor y requiere además
medir el contador CSI para demostrar recepción.

Para CSI1, el código de MediaTek usa los bloques analógicos A/B en
0x8000 y 0x9000, D-PHY digital en 0xa000, MAC TOP en 0xc000 y
MAC CSI2 en 0xd000, relativos a ANA-RX. El modo de cuatro carriles
con un reloj usa índices de pads LC0=2, LD0=1, LD1=3, LD2=0, LD3=4.

**Resultado en hardware:** en el perfil temporal `camera-phy`,
`insmod /var/tmp/tb-ov13-stream.ko rear_stream=1` devolvió el ID
0x560d42, verificó el modo 4208 × 2368 y leyó 0x0100 activo y luego
en standby. El módulo volvió a identificar la frontal y dejó
ambos reguladores con cero consumidores. Se descargó el módulo
y se restauró `boot_b` mediante la consola USB. Este ensayo
verifica el estado de transmisión en el sensor. No se midió
tráfico simultáneo por CSI ni se obtuvo un cuadro.

Para la prueba combinada, el contador CSI1 está en ANA-RX + 0xd0dc
y se habilita con el bit 17 de ANA-RX + 0xd0e0. El estado de
interrupción es ANA-RX + 0xd0c8. `ov13b10_get_csi_param` del módulo
de Aphelion devuelve trail de 64, settle de 40 para reloj y datos,
y los indicadores `not_fixed_trail_settle` y
`not_fixed_dphy_settle`. El puerto no debe usar solamente el
valor de trail del DT cuando el sensor proporciona el suyo.
La entrada `frame_desc_video` de ese mismo binario describe VC0,
tipo CSI‑2 0x2b (RAW10), 4208 × 2368.

### CSI1 con la OV13B10 transmitiendo

La opción `csi1_packets=1` del diagnóstico de energía mantiene CSI1
activo unos tres segundos. Configura cuatro carriles, pad de reloj 2,
orden de datos 1/3/0/4, settle 40 y trail 64. Se activó el modo de
video de la OV13B10 dentro de esa ventana. Primera prueba: contador
0 → 0, sin cambios ni estado de interrupción.

La segunda versión agrega selección analógica de reloj, ecualización,
flush de FIFO asimétrico y el trim eFuse CSI1 leído de 0x1d8.
Resultado: contador 0 → 0 y estado MAC 0x07002000. Según el header
vendor, son error de resincronización y desbordamientos del FIFO de
resincronización en los carriles 0, 1 y 2. El MAC detectó actividad,
pero aún no reconoció paquetes válidos. Falta reproducir el merge de resincronización de Lineage, que usa
un umbral de 6 y deshabilita los ciclos dummy en D-PHY, y revisar
la secuencia completa PHY/MAC
antes de configurar la salida SENINF hacia un motor DMA.
Se descargaron los dos módulos y se restauró el kernel estable.

### Fuentes y comandos de inspección

Los comandos parten de `$LAB`. El código público sirve
para entender la secuencia y los campos de los registros. Los módulos
extraídos corresponden al build de Lineage/Aphelion usado en esta
tablet y permiten comprobar qué tablas y funciones están presentes.

```bash
cd $LAB
ref=repos/mt6897-camera-reference
phy="$ref/mtkcam/camsys/isp7sp/cam/mtk_csi_phy_3_0"
dlkm=builds/lineage24-aphelion/modules/current/vendor_dlkm/lib/modules
stock=builds/tb375fc-mainline/private/prc-recovery/stock-regulators.dts

git -C "$ref" remote get-url origin
git -C "$ref" rev-parse HEAD
rg -n 'csirx_mac_csi_setting|RESYNC_MERGE_CTRL|HDR_MODE_0' \
  "$phy/mtk_cam-seninf-hw_phy_3_0.c"
rg -n 'CSIRX_MAC_CSI2_(RESYNC_MERGE_CTRL|HDR_MODE_0|IRQ_STATUS|PACKET_CNT_STATUS)|RG_CSI2_RESYNC_.*_MASK' \
  "$phy/mtk_cam-seninf-csirx_mac_csi0.h"
rg -n -A 30 'seninf_top:|csi_efuse[01]:' "$stock"

llvm-nm --numeric-sort --print-size "$dlkm/mtk-cam-isp7sp.ko" |
  rg 'mtk_cam_seninf_set_csi_mipi'
llvm-objdump -dr --disassemble-symbols=mtk_cam_seninf_set_csi_mipi \
  "$dlkm/mtk-cam-isp7sp.ko" > /tmp/tb375fc-seninf-mipi.asm
llvm-nm --numeric-sort --print-size "$dlkm/imgsensor.ko" |
  rg 'ov13b10_.*setting|ov13b10_get_csi_param'
llvm-objdump -dr --disassemble-symbols=ov13b10_get_csi_param "$dlkm/imgsensor.ko"
python3 repos/tb375fc-arch/scripts/extract-ov13b10-video.py \
  "$dlkm/imgsensor.ko" /tmp/tb375fc-ov13b10-video.bin
```

La revisión pública usada es `6bceb1b8e3444dd6caf80ad7470c9e57bbdcd1ab`
de `mt6897-devs/android_vendor_mediatek_kernel_modules`, rama
`lineage-23.2`. `llvm-nm` muestra offsets de símbolos en el ELF
relocalizable. El extractor usa `llvm-objcopy --dump-section .data=…`
y lee pares little-endian de `u16` dentro de esa sección. No se
ejecutan los módulos Android en Arch. El binario ISP contiene dos
implementaciones de `mtk_cam_seninf_set_csi_mipi`; no se deben asumir
idénticas. Para esta prueba se reprodujo la configuración D-PHY de
PHY 3.0 que se inspeccionó en el fuente público.

### Resultado del merge de CSI1

Se reprodujo la configuración D-PHY de `csirx_mac_csi_setting()`:
cabecera en modo 0, umbral de 6, `CYCLE_CNT_OPT` y `DATAOUT_OPT`
activados, y ciclos dummy/LRTE desactivados. El registro
ANA-RX + 0xd010 devolvió `0x306`. Con la OV13B10 transmitiendo el
contador siguió en cero. El estado MAC cambió de `0x05002000` a
`0x07002000`.

Se repitió con reset MAC TOP y limpieza de IRQ antes de iniciar el
sensor. El estado pasó de `0x01000000` a `0x0f002000`; aparecieron
errores nuevos durante la ventana, incluida resincronización y
desbordamientos de los cuatro carriles al final. El contador volvió
a dar cero. El reset/limpieza tampoco eliminó todo el estado previo
a la transmisión. Los módulos se descargaron y se restauró boot_b
estable. Para aislar el fallo falta comparar la secuencia completa
ANA/DPHY/MAC y sus relojes con una captura de Lineage en streaming.

### Diagnóstico en vivo en Lineage

El driver público registra `status`, `err_status` y `debug_ops`
sobre el dispositivo de plataforma SENINF. Buscar la ruta real
antes de capturar, porque el nombre de plataforma puede variar:

```bash
adb shell 'id; getprop ro.build.type; getprop ro.boot.slot_suffix'
adb shell 'ls -l /sys/bus/platform/devices/*seninf*/status /sys/bus/platform/devices/*seninf*/err_status'
adb shell 'cmd package resolve-activity --brief -a android.media.action.STILL_IMAGE_CAMERA'
adb shell 'am start -a android.media.action.STILL_IMAGE_CAMERA'
adb shell 'dumpsys media.camera' > /tmp/tb375fc-lineage-camera.txt
adb shell 'for f in /sys/bus/platform/devices/*seninf*/status; do [ ! -f "$f" ] || cat "$f"; done'
```

`status` reporta fuente, puerto, número de carriles y, con el
sensor activo, conteos de líneas/cuadros/paquetes, settle, trail,
merge y frecuencia. El código `mtk_cam_seninf_show_status()`
reconoce bits de IRQ después de leerlos. Guardar la primera
lectura para conservar ese estado; `debug_ops` permite cambios y
queda fuera de esta prueba.

**Medición en el dispositivo.** El Arranque de Lineage A se hizo
desde Arch con un intento A/B. El selector habitual se detuvo por
ausencia de marca exitosa para A. Se guardó el bloque previo de
`misc` en `/var/tmp/tb-camera-misc-1795368313983988966.bin`
del rootfs de Arch, se comprobó su CRC y se actualizó únicamente
el bloque A/B. Lineage arrancó en `_a` y reportó boot completo.

El usuario `shell` de ADB pudo leer
`/sys/bus/platform/devices/1a00e000.seninf-top/status` en el build
instalado (`ro.debuggable=0`). No se usó root. El intent
`android.media.action.STILL_IMAGE_CAMERA` abrió Aperture y
`dumpsys media.camera` confirmó cámara 0 activa. Los registros
quedaron en `builds/tb375fc-mainline/private/camera/lineage-live/`
(`before-status-shell.txt`, `rear-status.txt`, `after-status.txt`,
`of-properties.txt` y `rear-camera-service.txt`).

| Campo | Vista previa trasera en Lineage |
| --- | --- |
| Puerto e interfaz | Puerto CSI1, interfaz SENINF 2, D-PHY de cuatro carriles |
| Frecuencia medida | ISP y CSI1 a 312 MHz |
| Timing | Settle de reloj y datos 0x28, trail 0x40 habilitado |
| Registro de merge | `0x0000011f` (umbral 31 y CYCLE_CNT_OPT, con DATAOUT_OPT a 0), frente al `0x306` ensayado en Arch |
| Registros adicionales | `CDPHY_RX_ANA_SETTING_1=0x04340244`, `DPHY_RX_SPARE0=0xf1` |
| Tráfico | VC0 RAW10, `packet_status=0x148c002b`, contador `0x0c310685` en la muestra guardada |
| Ruta | Fuente SENINF 2 a mux 6/cam 34 y mux 0/cam 2 |
| Tamaño | 4208 × 3120 en vista previa de Aperture. La prueba Arch usa 4208 × 2368 |
| Errores acumulados reportados | Cero CRC, ECC y errores de resincronización de carril |

Al cerrar Aperture, las frecuencias medidas volvieron a cero y el
enlace de la fuente perdió la marca activa. Usar estos valores de
hardware como referencia para el siguiente ensayo de Arch. La
diferencia de tamaño requiere alinear los modos al comparar parámetros
que dependan del formato.

### Ensayo de Arch con los valores medidos en Lineage

El extractor ahora usa `ov13b10_capture_setting` junto con la
tabla de inicialización. El archivo generado mantiene 183
escrituras y el módulo exige 4208 × 3120 antes de iniciar la
transmisión. El diagnóstico de CSI1 conserva la terminación eFuse,
cuatro carriles, settle 40 y trail 64. Aplica el merge `0x11f`,
`CDPHY_RX_ANA_SETTING_1=0x04340244` al banco A y
`DPHY_RX_SPARE0=0xf1`, tal como se leyeron en Aperture.
Las tablas y módulos del ensayo están en
`builds/tb375fc-mainline/camera-preserve/csi1-lineage/`.

**Resultado en hardware.** Arch confirmó por lectura `merge=0x11f`,
`ana=0x04340244` y `spare=0xf1`. La OV13B10 entró en modo 4208 × 3120
y volvió a standby. CSI1 reportó `0x00000000 → 0x0c3106b4`, con
14 cambios del contador durante la ventana. El estado MAC
`0x05000000 → 0x073f2324` incluye detección de inicio y fin de cuadro
y CRC correcto, además de errores de resincronización y FIFO.
El estado se tomó al final de la ventana y acumula eventos de arranque
y apagado. Esto confirma tráfico CSI-2 en Arch. Queda medir por fase
y encaminar el flujo a CAMSV o RAW para capturar un búfer de píxeles.
Los módulos se descargaron y se restauró el perfil estable.

### CAMSV0 y preparación del DMA (2026-11-23)

La ruta con actividad en Lineage `mux 0 → cam 2` cae en el rango
de CAMSV0. En el DTS de Lenovo, este motor figura como
`camsv1@1a100000` e ID de hardware 0. Su ventana de escritura a
memoria está en 0x1a110000 y la de cola de comandos en 0x1a120000.
Se agregaron los gates CAMSV_TOP (bit 11 del banco 0) y CAMSV_A
(bit 0 del banco 1) a partir del módulo de reloj de Aphelion.
El diagnóstico `camsv-probe.dtsi` permite leer el motor con los
relojes y dominios habilitados. Este paso no programa la dirección
de salida ni dispara DMA.

La prueba `isp7sp/unit_test/mtk_cam_ut-camsv.c` del árbol vendor
configura CAMSV y aplica una cola DMA que le entrega su llamador
(`ut_camsv_apply_cq`). Eso muestra una ruta de ensayo fuera de la HAL,
pero todavía no demuestra captura sin firmware en esta placa. La
cola y el búfer de píxeles necesitan direcciones DMA válidas para
sus puertos. En Lineage, LARB14 (0x1a002000) usa el IOMMU de display
(0x1e802000) en los puertos 0/1 para CQI y WDMA IMG1, y el IOMMU
MDP en el puerto 2 para la segunda salida. LARB14 llega a display
mediante el sub-common CAM 0x1a005000. El perfil estable de Arch
no tiene un grupo IOMMU para cámara. Antes de disparar WDMA hay
que habilitar y comprobar ese recorrido y asignar memoria con
la API DMA del dispositivo.

Resultado en hardware con `signed/camsv-probe/boot.img`: el módulo
leyó `DONE_STATUS=0`, `WDMA_SW_RST_CTL=0x2` e `IMG1=0:0` tras
encender CAM_MAIN. La lectura de 0x2 coincide con el bit de
DMA inactivo que verifica la secuencia de reset del vendor.
Después se liberaron CAM_MAIN, CAM_VCORE y CSI_RX y se descargó
el módulo. Se restauró boot_b estable desde la consola USB.
No se lanzó la cola ni se capturó un cuadro.

La prueba vendor de CAMSV aislado sí usa el compositor de firmware.
En `isp7sp/unit_test/mtk_cam_ut.c`, `cam_of_rproc()` toma
`mediatek,ccd` y `cam_composer_handler()` recibe por RPMsg el
offset y tamaño de la cola en `frame_result.camsv[0]` cuando
`single_sv_case()` es verdadero. El camino sin ese firmware
requiere generar una cola equivalente o demostrar que el motor
acepta la configuración directa de IMG1.

### Ensayo de mapeo DMA de CAMSV0

`camera-probe/camsv-dma.dtsi` conecta el consumidor de prueba al
IOMMU de display en LARB14/0 (CQI) y LARB14/1 (IMG1). LARB14 usa
el sub-common de cámara 0x1a005000, cuyo padre es el SMI common
de display. Ambos nodos de cámara tienen un solo reloj APB en el
DTS de Lineage. Se añadieron compatibles y soporte para ese caso
en `drivers/memory/mtk-smi.c`, preservando los requisitos de
los otros dispositivos SMI.

El módulo `tb375fc-camsv-dma.ko` exige un dominio IOMMU de la
API DMA. Reserva y libera un búfer coherente para el tamaño de
la prueba RAW10 (4208 × 3120, stride alineado a 16 bytes).
La reserva permite probar la traducción sin lanzar CAMSV.
El stride es una hipótesis de prueba hasta validar el formato
exacto que programa IMG1. La imagen de ensayo
`signed/camsv-dma-builtin/boot.img` incluye SMI e IOMMU integrados
para usar el driver SMI nuevo sin reemplazar módulos instalados.

En hardware, el IOMMU de display enlazó `1a002000.larb`, asignó
grupo 0 al consumidor y permitió reservar 16.423.680 bytes con
stride 5264 e IOVA `0x3ff000000`. Se liberó el búfer, se descargó
el módulo y no se programó IMG1. El IOMMU registró fallos de
traducción de lectura con LARB0/puerto 1 antes de cargar el módulo
y luego durante el funcionamiento del escritorio. Este ensayo
sólo declara LARB14 para el IOMMU compartido. Antes de activar
WDMA, falta identificar los clientes activos que siguen usando
la configuración anterior y preservar su acceso a memoria.
Se restauró la imagen estable en boot_b.

### Topología activa del IOMMU en Lineage (2026-11-23)

Captura reproducible desde la PC, con Lineage A y ADB disponibles:

```bash
cd $LAB
out="builds/tb375fc-mainline/private/camera/lineage-iommu-$(date +%Y%m%d-%H%M%S)"
repos/tb375fc-arch/scripts/capture-lineage-camera-iommu.sh "$out"
diff -u "$out/idle.txt" "$out/preview.txt" || test "$?" = 1
```

La captura verificada de esta sesión está en
`builds/tb375fc-mainline/private/camera/lineage-iommu/`. Contiene
`live-dt.tar` con las propiedades binarias del árbol activo,
`groups.txt` y las muestras antes/durante/después de Aperture.
Mantener el archivo del árbol en el directorio privado de la unidad.

| Consumidor o nodo | Configuración observada |
| --- | --- |
| OVL0 principal 0x14402000 | IOMMU 0x1e802000, LARB0 ports 1 y 0 |
| OVL0 secundario 0x14602000 | Mismo IOMMU, IDs 0x281 y 0x280 (LARB20 ports 1 y 0) |
| LARB0 0x1440c000 | Activo con cámara cerrada. Suministros SMI display 0x1e801000 y sub-common OVL SRAM 0x1440e000 |
| CAMSV0 0x1a100000 | LARB14. Se activa durante la vista previa |
| `camisp-l14-1` | IOMMU display, IDs 0x1c0 y 0x1c1 (CQI e IMG1) |
| `camisp-l14-2` | IOMMU MDP 0x1e810000, ID 0x1c2 (segunda salida) |
| LARB14 0x1a002000 | Suministros SMI 0x1a005000 hacia display y 0x1b203000 hacia MDP. La lectura runtime de LARB14 quedó suspendida, aunque CAMSV0 y el sub-common de display se activaron |
| IOMMU display 0x1e802000 | Tabla 0 y bancos adicionales declarados en 0x1e803000–0x1e806000 |

Ambos OVL y los auxiliares de puertos de LARB14 figuran en el grupo
0. El grupo muestra qué dispositivos comparten aislamiento, pero
no muestra el banco de hardware elegido ni su tabla activa.
ADB normal permitió obtener esta topología y leer SENINF. El build
reporta `ro.debuggable=0` y no expuso las rutas debugfs de SMI/IOMMU
inspeccionadas. No se instaló root.

Para leer el árbol capturado, extraer a un directorio temporal y
mostrar celdas big-endian con `xxd`:

```bash
tmp=$(mktemp -d)
tar -xf "$out/live-dt.tar" -C "$tmp"
xxd -g4 "$tmp/soc/disp-ovl0@14402000/iommus"
xxd -g4 "$tmp/soc/disp1-ovl0@14602000/iommus"
xxd -g4 "$tmp/camisp-l14-1/iommus"
xxd -g4 "$tmp/soc/iommu@1e802000/mediatek,iommu_banks"
```

En cada propiedad `iommus`, la primera celda del par identifica
el proveedor y la segunda es el ID del puerto. En MT6897 el ID
codifica LARB en los bits superiores y el puerto en los cinco
bits bajos. No tratar el ID del puerto como phandle.

Para replicarlo en Arch, el primer candidato debe integrar los
consumidores OVL activos al mismo tiempo que LARB14. El DRM del
port ya toma su dispositivo DMA del CRTC. Comprobar que los
búferes de scanout se mapeen mediante el dispositivo OVL y que
las dos ramas de DSI puedan leerlos. El DTS Android declara
LARB21 en la lista de componentes del IOMMU de display mientras
el ID DMA del segundo OVL decodifica LARB20. Revisar esa relación
antes de asignar el segundo puerto en el driver nativo. Verificar
la pantalla y la ausencia de nuevos faults mientras se dibuja
en Plasma antes de habilitar la escritura IMG1.

### Convivencia de scanout y LARB14 en Arch

`camera-probe/camsv-display-iommu.dtsi` añade a OVL0 y OVL1 los
IDs DMA medidos en Lineage y registra LARB0, LARB20 y LARB14
como componentes del IOMMU de display. El primer candidato
intentó enlazar LARB20 al SMI common de MDP tal como aparecía
en su primera referencia de Lineage. El driver nativo rechazó
la descripción con `mediatek,smi property is not right @larb20`
y el IOMMU no completó el probe. Lo mismo impidió la prueba de
búfer en ese arranque. El candidato v2 usa el mismo SMI common
de display como dependencia de los tres LARB. El driver de SMI
MT6897 preserva el selector de bus existente.

El perfil `signed/camsv-display-iommu-v2/boot.img` enlazó LARB0,
LARB20 y LARB14 a `1e802000.iommu`. Ambos OVL y el consumidor
CAMSV de prueba aparecieron en el grupo 0. Se reservó de nuevo
el búfer de 16.423.680 bytes a IOVA `0x3ff000000` y se descargó
el módulo. El DSI quedó habilitado, con CRTC activo, framebuffer
asignado y modo 2944 × 1840 a 144 Hz. En dos segundos el IRQ de
OVL principal avanzó de 4523 a 4813. El contador de mensajes
`mtk-iommu.*fault` dio cero en esa lectura. Aún falta verificar
visualmente Plasma y medir durante interacción. No se programó IMG1.
La imagen estable sigue en `signed/usb-c-dp-intf-test/boot.img`.

Para repetir el build v2 en la PC:

```bash
cd $LAB
b=$PWD/builds/tb375fc-mainline
k=$PWD/kernels/linux-tb375fc-native-7.3.5
repo=$PWD/repos/tb375fc-arch
"$k/scripts/config" --file "$b/native-arch/.config" \
  -e COMMON_CLK_MT6897_CAMSYS -e MTK_SMI -e MTK_IOMMU
cat "$b/camera-preserve/camsv-dma-base.dts" \
  "$repo/bringup/camera-probe/camsv-display-iommu.dtsi" \
  > "$b/camera-preserve/camsv-display-base.dts"
export LOCALVERSION=
"$repo/scripts/build-camera-id.sh" "$k" "$b/native-arch" \
  "$b/camera-preserve/camsv-display-base.dts" \
  "$b/private/prc-recovery/linux-development.pem" \
  "$b/signed/camsv-display-iommu-rebuild"
```

La validación visual de v2 falló. El usuario vio imagen a la
izquierda, negro a la derecha y táctil operativo. El kernel
reportaba DSI habilitado y cero faults, por lo que esas dos
señales no bastan para validar el scanout de ambos OVL.
Se guardó `private/camera/ovl-iommu-v2/diagnostic.txt` y se
restauró el kernel estable. Queda revisar el encaminamiento
de LARB20 y el mapeo que lee el OVL derecho. La dependencia
SMI unificada de v2 se usó para comprobar el probe del driver,
y la prueba visual impide adoptarla como configuración estable.

## Primera foto de la trasera (29 de diciembre de 2026)

La OV13B10 entregó un cuadro RAW10 completo de 4208x3120 en Arch
7.3.6, con las 3120 filas escritas, sin faults y con las zonas de
guarda intactas. La escena se reconoce. Sale algo desenfocada porque
el motor del lente no se maneja. CAMSV0 se programa directamente,
sin la cola de comandos del firmware de Android.

Recorrido: CSI1, SENINF 2, mux 0, cam-mux 2, CAMSV0 slot 2, buffer
contiguo debajo de 4 GiB. El módulo está en
[camera-capture](camera-capture/tb375fc-camera-capture.c) y las piezas
que deben existir al arrancar, en [camera.dtsi](camera.dtsi).

Lo que hubo que resolver:

- **Pantalla negra.** Con los dominios de cámara dentro del
  controlador de energía principal, su probe esperaba al regulador
  de `cam-main` y empezaba de nuevo. El reintento apagaba y prendía
  la pantalla y se perdía la configuración del bootloader: el OVL
  leía a través de los IOMMU y daba faults. Ahora la cámara tiene un
  controlador propio y la pantalla arranca bien. `MM_INFRA` queda en
  el principal, así que el módulo también lo mantiene encendido.
- **Buffer sin tocar.** Las escrituras de LARB14 pasan por el IOMMU
  `1e810000` aunque `MMU_EN` lea 0. El módulo mapea el buffer durante
  la captura, con IOVA igual a la dirección física, en la tabla que
  usa el decodificador de video. Antes comprueba que esté libre.
- **Cuatro píxeles buenos y cuatro en cero.** SENINF debe enviar
  8 píxeles por ciclo (`pix_mode=3`), que es lo que toma CAMSV0.

Uso, con el módulo cargado:

```bash
echo 1 > /sys/kernel/debug/tb375fc-camera/capture
cat /sys/kernel/debug/tb375fc-camera/frame > frame.raw
python3 raw10.py frame.raw frame.png BGGR lsb
```

`csi_trim` se toma de los eFuses (`mtk-devinfo`) y
`arm_only=1` revisa todo sin prender el sensor. Falta el enfoque y
la interfaz V4L2.

## Primera foto de la frontal (29 de diciembre de 2026)

La SC820CS entregó un cuadro RAW10 completo de 3264x2448, con las 2448
filas escritas, las zonas de guarda intactas y sin faults. El mismo
módulo maneja las dos cámaras, de a una por vez, con el parámetro
`sensor` (0 trasera, 1 frontal). No hizo falta otra imagen de arranque.

- Recorrido: CSI0, SENINF 0, mux 0 y desde ahí igual que la trasera.
  CSI0 lleva la misma configuración que CSI1, 0x8000 más abajo: cuatro
  carriles, settle 40 y trail 64, según `sc820cs_get_csi_param`.
- La tabla del sensor se extrae con
  `scripts/extract-ov13b10-video.py --sensor sc820cs` y va en
  `/lib/firmware/lenovo/tb375fc/sc820cs-video.bin`.
- `csi_trim` recibe las dos palabras eFuse, offsets 0x1d4 y 0x1d8.
- El orden de color BGGR es el que da tonos naturales. Falta
  confirmarlo con una carta de color.

## Capturas con la pantalla apagada (29 de diciembre de 2026)

Con la pantalla apagada el DMA se trababa a las pocas capturas
(`err=0x18001`, SRAM llena, ninguna fila escrita) y solo se recuperaba
reiniciando. Las escrituras quedaban retenidas en el SMI common
`1e80f000`. Con la pantalla encendida no pasaba, porque ella mantiene
esos relojes.

La causa era el orden: los relojes de los dos SMI common y del IOMMU
de MDP deben estar encendidos antes de dar energía a la cámara y hasta
después de quitársela. Impedir el reposo profundo de los procesadores
no lo resolvía.

| Módulo | Capturas con la pantalla apagada |
| --- | --- |
| Relojes tomados después de la energía | Se traba en la novena |
| Lo mismo, sin reposo profundo | Se traba en la tercera |
| Orden corregido, relojes fijos (`hold_path=Y`) | 50 de 50 |
| Orden corregido, relojes solo al capturar | 100 de 100 |

Las tandas son mitad frontal y mitad trasera. Las dos primeras de
orden corregido evitaban además el reposo profundo; las últimas 50
son del módulo final, sin esa opción. Si aun así se traba, el módulo
deja todo encendido y pide reiniciar, porque cortar la energía con
escrituras pendientes puede colgar el bus.

## Exposición y ganancia

`exposure` va en unidades del sensor y `gain` en 1/1024 (1024 es 1x),
hasta 15,5x en la trasera y 16x en la frontal. En la frontal la
ganancia va por pasos dobles en 0x3e08 y el resto en 0x3e07.

[shot.py](camera-capture/shot.py) corre en la tablet, con el módulo
cargado con `load.sh N`, y ajusta las dos cosas en unas tres tomas:

```bash
python3 shot.py rear foto.raw
```

Con poca luz las dos llegaron a la exposición máxima del modo, con
ganancia 13,5x la frontal y 15,5x la trasera. Para más luz sin más
ruido habría que alargar el cuadro. Falta el balance de blancos fijo
por cámara y la corrección de sombreado del lente.

## Video, enfoque y aplicaciones (29 de diciembre de 2026)

[camera-v4l2](camera-v4l2/tb375fc-camera.c) reemplaza al módulo de una
sola toma: cada sensor tiene su subdispositivo y su nodo de video. Con
libcamera 0.7.2 y su ISP por software, Plasma Camera reconoce las dos
cámaras y muestra la trasera a 30 cuadros por segundo.

| Cámara | Modo por defecto | Tamaño completo (`full_size=Y`) |
| --- | --- | --- |
| Trasera | 2104x1560, 30 fps | 4208x3120, unos 14 fps en Plasma Camera |
| Frontal | 1632x1224, 30 fps | 3264x2448, sin probar |

- **Buffers.** La dirección escrita durante un cuadro vale desde el
  siguiente. Son contiguos, con caché (sin ella, medir cada imagen
  llevaba 212 ms en vez de 1,2) y se mapean en el IOMMU de MDP con
  IOVA igual a la dirección física.
- **Formato.** Con el bit 4 de `FORMAT` CAMSV escribe los 8 bits altos
  de cada píxel, no 16 bits como sugiere el nombre `UNPACK_MODE`.
- **Modo de la mitad.** Trasera: registros de `ov13b10` de Linux con
  0x3813=4, para que el primer píxel siga siendo azul. Frontal: tabla
  de vista previa del fabricante.
- **Enfoque.** Solo la trasera tiene motor (GT9772B, 0x0c en i2c4,
  posición de 0 a 1023 en el registro 3). La frontal es de foco fijo.
  libcamera por software no enfoca, así que el driver busca el máximo
  contraste al empezar y cuando cambia la escena.
- **Suspensión.** Con la cámara en uso, el driver la rechaza.
  Libre, retiene el reloj `cam` hasta después de despertar; sin eso la
  tablet se colgaba (ver Suspensión en `PERIFERICOS.md`).

Instalación en la tablet:

| Archivo | Destino |
| --- | --- |
| `tb375fc-camera.ko` | `/lib/modules/<versión>/extra/` y `depmod -a` |
| `configuration.yaml` | `/etc/libcamera/` |
| `ov13b10.yaml`, `sc820cs.yaml` | `/etc/libcamera/ipa/simple/` |
| `tb375fc-camera.conf` | `/etc/modules-load.d/` |
| `70-tb375fc-camera.rules` | `/etc/udev/rules.d/` |
| `50-tb375fc-camera.conf` | `/etc/wireplumber/wireplumber.conf.d/` |

### Navegador

Con `pipewire-libcamera` 1.6.12 PipeWire ofrece las dos cámaras. Pide la
misma versión exacta de los demás paquetes de PipeWire. Firefox las usa
con `media.webrtc.camera.allow-pipewire`, que va en
`/usr/lib/firefox/defaults/pref/`
([tb375fc-camera.js](camera-v4l2/tb375fc-camera.js)). En una página de
prueba, a 1280x720, la trasera dio 29,6 cuadros por segundo y la frontal
28,2.

Las cámaras son de un solo programa a la vez. Si una aplicación tiene
una abierta cuando arranca WirePlumber, PipeWire no las encuentra: hay
que cerrarla y reiniciar `wireplumber`.

### Cambio de cámara en una llamada

Google Meet en Firefox no abría la frontal después de usar Plasma
Camera, y al cambiar de cámara dejaba el último cuadro. Eran dos causas:

- Había un solo nodo de video, con un enlace que se cambiaba de sensor.
  libcamera recuerda los enlaces y no ve los cambios de otro proceso:
  configuraba la frontal con la trasera conectada (`Broken pipe`). Ahora
  hay un nodo por sensor, con enlace fijo.
- Las páginas abren la cámara nueva antes de cerrar la anterior. El
  driver respondía `EBUSY` y Firefox no se recupera. Ahora la última que
  arranca toma el hardware, la otra queda en pausa sin cuadros y sigue
  sola cuando la nueva termina. No hay captura simultánea.

Con el cambio, ida y vuelta entre las dos en Firefox, a unos 28 cuadros
por segundo.

Queda un caso: si un programa cierra la cámara mientras arranca,
PipeWire 1.6.12 la da por encendida y no entrega cuadros hasta que
WirePlumber la suspende. El sensor arranca ahora en segundo plano, lo que
baja esa ventana de unos 140 ms a 20, y `50-tb375fc-camera.conf`
suspende las cámaras a 1 s de quedar libres, no a los 5. Cerrándola
entre 45 y 68 ms y abriéndola 1,8 s después, fallaban seis de seis y
ahora ninguna. Reabrirla antes de ese segundo todavía puede fallar.

### Reposo de la lente

La lente golpeaba al prender y al apagar la cámara. Medido con la imagen,
el motor trabaja en los dos sentidos: sin corriente la lente se apoya en
el tope de infinito, que ocupa de 425 a 1023, y 0 es el extremo opuesto.
El driver la dejaba en 0, así que al prender saltaba de punta a punta y
al cortar la alimentación el resorte la devolvía. El de Lenovo también
baja a 0, en pasos de 100.

Ahora parte de 512 y vuelve ahí antes de apagar. La imagen no cambia con
la primera orden. El enfoque busca entre 100 y 440, ya que más arriba la
lente no se mueve.

### Reinicio con el decodificador de video

La tablet se reinició al detener la cámara trasera, unos segundos después
de abrir Firefox: `SError` en `sv_stop`, con CAMSV leyendo cero.

El reloj `cam` (CLK_CFG_21, compuerta en el bit 7) no tiene compuerta en
el driver de relojes. La maneja un votante de hardware compartido con el
coprocesador de video. El arranque la deja abierta sin ningún voto y se
cierra apenas se enciende el decodificador; medido con las cámaras
apagadas, `00078109` pasa a `00078189` y queda así.

El driver ahora vota por ese reloj antes de encender y lo suelta al
final. Los registros salen de la tabla de `clk-mt6897.ko` de Lenovo: 0xd0
pone el voto, 0xd4 lo quita y 0x1c68 lo confirma. Si el reloj no se abre,
la captura falla con un error.

Con 16 arranques del decodificador durante seis capturas de 150 cuadros,
y con Firefox abriéndose durante otra de 540, no se perdió ningún cuadro
y la compuerta siguió abierta. No quedó identificado qué programa
encendió el decodificador antes del reinicio.

### Enfoque y color (30 de diciembre de 2026)

La primera versión del enfoque recorría toda la lente en cada búsqueda y
buscaba otra vez cuando la nitidez cambiaba durante un segundo. La
nitidez dependía de la exposición: al subirla el programa, se repetía
el barrido con la escena quieta.

- La lente acelera y frena, con pasos de hasta 10 por milisegundo (2
  cerca del tope), y
  usa el modo avanzado del GT9772B (0xed = 0xab), como el driver de
  Lenovo. Empieza en el último foco.
- Busca alrededor de donde está, en pasos de 40, y calcula el máximo con
  una parábola. El barrido completo queda para cuando no hay pendiente.
- Vuelve a buscar cuando cambia el reparto de luz entre 48 zonas o baja
  la nitidez con la misma luz, y espera a que la escena quede quieta. Un
  cambio de exposición no cuenta.

Desde cerca tarda unos 12 cuadros. Siete cambios de exposición con la
escena quieta no movieron la lente. Con dos distancias en el centro se
queda con la más cercana a donde estaba. El ruido mecánico queda por
debajo del ruido del acelerómetro: solo se puede juzgar de oído.

`ov13b10.yaml` y `sc820cs.yaml` van en `/etc/libcamera/ipa/simple/`. El
nivel de negro es 64 de 1023 y las matrices salen de `fwccm`, en la base
`ISP_param.db` del vendor: cinco por sensor, con las ganancias de blanco
de cada luz. Las dos fluorescentes se promedian, porque libcamera les
estima casi la misma temperatura.

Falta: reducción de ruido, exposición
más larga con poca luz y los 10 bits por píxel.
