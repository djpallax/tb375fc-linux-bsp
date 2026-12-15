> Historical lab record for one 12 GiB PRC unit. Paths and device values are examples. See the [current hardware status](../README.md) before using it. Earlier camera bus assignments were superseded by the physical ID measurements.

# Checkpoint camera — 2026-11-21 (para reanudar tras compaction)

## Verificado en vivo (serie, 16:46–16:50)
- i2c@11b73000 (trasera) status = **disabled**
- i2c@11d00000 (frontal) status = **disabled**
- debugfs montado (múltiples mounts redundantes); /sys/kernel/debug/clk/ existe, layout nuevo (un archivo por clock); hay clocks adsp/adsppll/aes_ufsfde/ap2conn_host/apll1… (listado no filtrado a topckgen = vacío en grep, pendiente confirmar)
- /sys/class/regulator/ Listo: regulator.0..regulator.50+ (último vistos: .50; total pendiente confirmar, se recuerda 77)
- En /proc/device-tree: `soc/spmi-arbiter@1cc00000/spmi@4000/pmic@5/regulators@30/` NO tiene vibr/vsim2 (ruta distinta; verificar of_node de los 77 reguladores en vez de esta rama DT)

## Bloqueo actual / siguiente paso
Ver CAMARA.md pendiente fase 1:
- Confirmar reguladores vsim2/vibr por of_node (77 reguladores) — pendiente.
- Topckgen clocks (idx 0x0e/0x10/0x8f) — pendiente confirmar (debugfs layout nuevo).
- Verificar driver `mediatek,imgsensor` y `gt9772b`/camera_eeprom en árbol del port.
- SCP: nodo `scp@1c400000` en stock-regulators.dts:15057; falta parche de compatibles + firmware scp_b.
