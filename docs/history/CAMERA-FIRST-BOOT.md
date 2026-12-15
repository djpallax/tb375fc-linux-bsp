> Historical lab record for one 12 GiB PRC unit. Paths and device values are examples. See the [current hardware status](../../README.md) before using it. Earlier camera bus assignments were superseded by the physical ID measurements.

# Cámara TB375FC — Mapa de caminos reales y estado

> Nota: este documento reemplaza a cualquier "Fase 0" con
> i2c4=11b73000/i2c9=11d00000. Esa tabla estaba **incorrecta**.
> Fuente de verdad: el ROM Lineage que viene con la tablet
> (roms/LineageOS/lineageos-24/) y el árbol de dispositivos
> en vivo (adb shell) en la tablet arranqueada en Lineage.

## 1. Sensores (en vivo)

| Rol | Bus | Nodo raíz | Status | Sensores |
|---|---|---|---|---|
| Rear | `i2c@11b71000` (i2c4 en kernel nativo) | `sensor0@10` | okay | `gc13a0_mipi_raw`, `ov13b10_mipi_raw` |
| Front | `i2c@11cc1000` (i2c9 en kernel nativo) | `sensor1@10` | okay | `s5k4h7_mipi_raw`, `sc820cs_mipi_raw` |

- AF rear: `camera-af-main@c` (gt9772b), compatible `mediatek,gt9772b`
- EEPROM rear: `camera-eeprom0@50`, compatible `mediatek,camera_eeprom`, status okay
- EEPROM front: `camera-eeprom1@50` (i2c9)
- Sensores colgantes de cada bus (no de seninf); remote-endpoint = phandle 0x3ed (rear), 0x3e1 (AF rear)

### Clocks sensores (topckgen phandle, desde vivo)
Rear (sensor0@10): `0x96, 0x95, 0xbd, 0x94, 0x93, 0x8f, 0x8e` + reloj mclk `0x0e`
Front (sensor1@10): `0x96, 0x95, 0xbd, 0x94, 0x93, 0x8f, 0x8e` + reloj mclk `0x10`

### Supplies
Rear (sensor0): dovdd = phandle 0x000002be, afvdd = phandle 0x000000fd
Front (sensor1): dovdd = phandle 0x000002be

### Pinctrl rear (sensor0@10)
`mclk_off, mclk_2mA, mclk_4mA, mclk_6mA, mclk_8mA, avdd1_off, avdd1_on, dvdd1_off, dvdd1_on, rst_low, rst_high`
(7 bits pinctrl-0..10, pinctrl-names comillas nulas `\0`)

### i2c@11b71000 / i2c@11cc1000
status = okay, con clocks topckgen; sensores presentes.

## 2. Estado del kernel nativo (mainline 7.3.5, tb375fc)

- Sin nodos camera: ni `seninf`, ni `scn`, ni `cam-camsys`, ni `topckgen_csi`, ni AF, ni EEPROM.
- `i2c4 = i2c@11b71000` (backend rear) — status disabled, reg 0 0x11b71000 0 0x1000
- `i2c9 = i2c@11cc1000` (backend front) — status disabled, reg 0 0x11cc1000 0 0x1000
- `topckgen` existe como nodo syscon pero sin clocks CAM
- No hay scp@1c400000 (en Lineage está en okay)
- No hay camisp-* ni seninf-*

## 3. Estado de drivers

- Lineage: `vendor_dlkm/lib/modules/` contiene `oplus_camera_*.ko`, `camera_eeprom_v4l2.ko`, etc.
- App: `init.svc.camerahalserver = running`, `cameraserver = running`
- `mtk-cam-isp7sp.ko` está en módulos vendor_dlkm (referencia ISP7SP)

## 4. SCP (Lineage)

- `scp@1c400000` status okay, `mediatek,scp`, core-0 enable
- No existe en el kernel nativo

## 5. Qué falta / próximos pasos

1. Reemplazar el mapa de Fase 0 de GUIA-AGENTE-LOCAL.md/camara.md:
   bus correcto = i2c4/i2c9. NO11b73000/11d00000.
2. Agregar al kernel nativo: nodos `i2c4`/`i2c9` habilitados con los
   nodos sensores/AF/eeprom, links seninf/pinctrl, y pinctrl/regulators.
3. Recompilar el kernel (Image.lz4 + dtb) — verificado que el build funciona.
4. En esa base, implementar subdispositivo V4L2 + prueba de ID del sensor
   (objetivo inmediato), luego receptor CSI y seninf, luego ISP7SP.

## 6. Fuentes
- ROM: $LAB/roms/LineageOS/lineageos-24/ (línea 2026-10-06, CP2A.260605.016, userdebug)
- Kernel nativo: kernels/linux-tb375fc-native-7.3.5/arch/arm64/boot/dts/mediatek/mt6897.dtsi
- GUIA-AGENTE-LOCAL.md (correcciones de bus como referencia de plan)
- adb shell en tablet arranqueada en Lineage (árbol /proc/device-tree)

## 7. Intento de flasheo boot_b — kernel experimental-media (2026-11-21)

Objetivo: grabar el kernel experimental en boot_b, activar B y arrancar Arch.

### Verificaciones previas (todas pasaron)
- Imagen experimental-media firmada: 67108864 bytes, sha256 coincide, AVB verifica
  (footer/vbmeta SHA256_RSA2048 + boot sha256).
- Fastbootd A, serial DEVICE_SERIAL: is-userspace=yes, current-slot=a,
  snapshot-update-status=none, partition-size:boot_b=0x4000000.
- Respaldo boot_b existente: builds/tb375fc-mainline/private/before-dualboot/boot_b.img
  (5aa7ca06...), coincide con slots.txt / perfil actual.
- Rollback: LineageOS A intacto (set_active a / reboot normal), boot_b recuperable
  desde el respaldo.

### Cambios en scripts/boot-trial-b.sh
- Causa raíz confirmada con prueba: fastboot getvar all escribe la tabla en STDERR
  (stdout siempre vacío). El script antiguo buscaba solo stdout -> nunca encontraba
  valores. Corregido: getvar all 1>stderr 2>archivo, parseo posterior de
  "(bootloader) key:value".
- Se eliminó expect() (getvar individual + grep -Fx); se reemplazó por verify_state(),
  que usa UN dump getvar all coherente + verificación de todos los valores esperados,
  con reintentos y hard-fail. Se conservan todos los controles de seguridad.
- Se añadió modo check (verifica sin escribir) y modo normal/recovery intactos.

### Resultado — BLOQUEADO en la activación de B
- flash boot_b <imagen>: OKAY (65536 KB, exit 0). Partición boot_b contiene la imagen nueva.
- set_active b: fastboot: error: Device does not support slots (exit 1, reproducido de forma aislada).
- El dump (getvar all) reporta has-slot:boot=yes y current-slot=a, pero el comando
  set_active falla de forma determinista — el dispositivo lo rechaza.
- Estado final: fastbootd A, slot activo a, LineageOS Intacta. Nada más se escribió
  ni rebooté.

### Próximos pasos
- Investigar el mecanismo de activación de slot en este firmware: ¿el flujo original
  (reboot bootloader -> OrangeFox) ya no depende de set_active? ¿el firmware usa
  otra variable de estado? Confirmar con evidencia real antes de intentar cualquier
  otro comando.

## 8. Activación i2c4/i2c9 + OV13B10 — 2026-11-21 (actualizado)

### Hallazgos offline (verificados)
- `experimental-media/.config`: `CONFIG_MEDIA=y`, `CONFIG_VIDEO_V4L2=y`, `CONFIG_VIDEO_OV13B10=y`, `CONFIG_I2C_MT65XX=y`, `CONFIG_I2C_MT65XX_DMA=y`, `CONFIG_VIDEO_MEDIATEK_*` según las dependencias reales.
- kernel `arch/arm64/boot/Image` (7.3.5-tb375fc): el DTB embebido es el `tb375fc-diagnostic.dtb` fresco (generado 21:14 desde `mt6897-lenovo-tb375fc.dts` editado 21:12 + `early-dts.py` con overlays), verificado por descompilación: nodos i2c4 y i2c9 con `status = "okay"`, clocks `imp_iic_wrap_en` (0x4b) y `pericfg_ao` (0x32) con `status = "okay"`, `topckgen` habilitado, `clock-frequency = <1000000>` (1 MHz) en i2c4 y `<400000>` en i2c9, `clock-div = <0x01>` en ambos.
- `sign-boot.sh` (repetido con la imagen fresco): AVB verifica (footer SHA256_RSA2048 + boot sha256) — formato `ANDROID!`, 64 MiB, `Original image size: 18653184`. Digest sha256 de la imagen FIRMA: `[local digest]`. El AVB anterior (`signed/boot.img`, 18:48) era STALE: era la firma de una build vieja (antes de los cambios del 21:12), saltó al comparar los salts (`7d3770f8...` vs. el sha256 real `0f1d5a5f...`).
- `boot-trial-b.sh` / `boot-trial-b`: pre-flash debe comprobar que la imagen firmada es la nueva (digest exacto), sumidero de localización por PARTLABEL, confirm. Patrón: backup `before-dualboot/boot_b.img` (sha256 `5aa7ca06...`), la imagen original está intacta y en `/tmp/arch-b-backup/previous-boot.img` en la tablet.
- `install-boot-b-from-arch.sh` (verificado en tablet): verifica root Arch (`archroot`), DT compatibles, PARTLABEL boot_b → /dev/sdc66, tamaño, digest y perfil, crea respaldo nuevo con rollback on failure, y reasigna el perfil tras escribir.

### Frecuencias I²C (driver i2c-mt65xx.c 7.3.5)
- `i2c4` (rear, 1 MHz = I²C_MAX_FAST_MODE_PLUS_FREQ): el driver entra al path "high speed mode", usa TL_MODE_PERF... max_clk_div = MAX_CLOCK_DIV_5BITS (32). Suficientemente soportado.
- `i2c9` (front, 400 kHz = I²C_MAX_FAST_MODE_FREQ): path normal de fast mode.
- `clock-frequency` faltante → default 100 kHz (no es el caso aquí).

### Resultado tras el reboot (verificado 2026-11-21 23:01)
- Kernel en ejecución: `Linux alarm 7.3.5-tb375fc #1 SMP PREEMPT 2026-11-21 00:00:00 +0000 aarch64 GNU/Linux` (la build 21:15, NO la 11-18 anterior).
- `systemctl is-system-running`: `degraded` — única razón: `systemd-networkd-wait-online.service` falló (WiFi ausente, ver arriba). No es error de la instalación.
- `/dev/i2c-11` → `/sys/devices/platform/soc/11b71000.i2c/i2c-11` (rear i2c4) ✓ — nombre i2c-mt65xx ✓.
- `/dev/i2c-12` → `/sys/devices/platform/soc/11cc1000.i2c/i2c-12` (front i2c9) ✓ — nombre i2c-mt65xx ✓.
- `/proc/config.gz` en ejecución: `CONFIG_I2C_MT65XX=y` ✓, `CONFIG_VIDEO_OV13B10=y` ✓ (compilado in-kernel, no hay módulo .ko).
- `i2cdetect -y -r 11` y `-y -r 12`: escáner completo, sin dispositivos en ningún rango (0x00–0x70). Esperable: sensores/reguladores/alimentación deshabilitados (no inicializados).
- WiFi: NO presente en el arranque (`wlan0` ausente, `ip link` muestra solo `lo`). `/sys/class/net/` solo tiene lo. `modprobe mt76`, `mt7921soc`, `mt7921e` todos RC=0 sin añadir interfaz. El DTB nativo no tiene nodo de wifi/wlan (confirmado: no se encuentra ninguno en `/proc/device-tree`). Los módulos mt76 están presentes en el rootfs (`/lib/modules/7.3.5-tb375fc/.../mt76/`). **Pendiente**: confirmar si el WiFi depende de un driver o DTB distinto al nativo.
- `systemd-networkd-wait-online` falló por falta de conectividad de red (esperable si WiFi está ausente).
- Log de arranque (`last -x`): `system boot 7.3.5-tb375fc Sat Nov 21 22:57 still running` ✓.

### Pendiente (próximos pasos)
- Decidir cómo restaurar WiFi si es necesario para el port (drivers/DTB WiFi ausentes en el árbol nativo).
- Identificación física del sensor trasero (comparación LineageOS + secuencia de alimentación/reset — planificado, fuera de este flasheo).
- Mantener los sensores, reguladores y actuadores deshabilitados hasta conocer requisitos eléctricos y MCLK.
