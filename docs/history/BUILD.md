> Historical lab record for one 12 GiB PRC unit. Paths and device values are examples. See the [current hardware status](../../README.md) before using it. Earlier camera bus assignments were superseded by the physical ID measurements.

## Modificar, compilar y grabar

Primero decidí si cambia solo un módulo o si cambia el DTB, Kconfig
de una función integrada o código `=y`. Para un módulo con ABI
compatible, compilá para el release activo con el `Module.symvers`
del build correspondiente. Compará `modinfo -F vermagic`, verificá
la transferencia por SHA-256, guardá el original y poné la nueva
copia en el directorio de módulos de ese release. Ejecutá
`depmod -a` y recargá el módulo o reiniciá. Para probar Wi-Fi, el
reinicio evita perder el único enlace SSH al descargar el módulo.
El parche diagnóstico actual de Wi-Fi se instaló así.

Para un cambio en el DTB o el kernel integrado, este ejemplo parte
del DTS de la imagen conocida y usa un directorio nuevo. Aplicá el
fragmento experimental al final del DTS. Si usa macros, preprocesá
con `clang -E -P -x assembler-with-cpp -nostdinc -undef -D__DTS__`
y las cabeceras `include/dt-bindings` del kernel. `-undef` evita que
el macro predefinido `linux` cambie propiedades como `linux,keycodes`.
Para reconstruir desde un FDT
capturado de LK, usá `scripts/build-native-arch.sh` con la captura,
el PARTUUID y los fragmentos del perfil en orden. Herramientas
usadas en la PC: Clang/LLVM, make, dtc/fdtget, lz4, mkbootimg,
avbtool y Android platform-tools.

```bash
cd $LAB
lab=$PWD/repos/tb375fc-arch
kernel=$PWD/kernels/linux-tb375fc-native-7.3.5
base=$PWD/builds/tb375fc-mainline
out=$base/camera-first-build
mkdir -p "$out/signed"
cp "$base/native-arch/.config" "$out/.config"
cp "$kernel/usr/default_cpio_list" "$out/root.list"
"$kernel/scripts/config" --file "$out/.config" \
    --set-str INITRAMFS_SOURCE "$out/root.list"
cp "$base/private/hdmi/usb-c-dp-intf-test.pre.dts" "$out/native.dts"
# Agregar aquí el fragmento de la prueba y preprocesar si usa macros.
dtc -I dts -O dtb -o "$out/tb375fc-diagnostic.dtb" "$out/native.dts"
make -C "$kernel" O="$out" ARCH=arm64 LLVM=1 LOCALVERSION= olddefconfig
make -C "$kernel" O="$out" ARCH=arm64 LLVM=1 LOCALVERSION= -j8 Image modules
cat "$out/include/config/kernel.release"
lz4 -l -9 -fq "$out/arch/arm64/boot/Image" "$out/Image.lz4"
mkbootimg --header_version 4 --kernel "$out/Image.lz4" --cmdline '' \
    -o "$out/boot-arch.img"
bash "$lab/scripts/sign-boot.sh" "$out/boot-arch.img" \
    "$base/private/prc-recovery/linux-development.pem" "$out/signed/boot.img"
(cd "$out/signed" && sha256sum -c boot.img.sha256)
```

Confirmá que el DTB nuevo está integrado en `Image`. En un build
incremental, si solo cambió el DTB, borrá el objeto generado
`arch/arm64/kernel/tb375fc-dtb.o` en la salida antes de recompilar.
Verificá el release para instalar los módulos correctos. Antes de
activar el nuevo kernel guardá la imagen anterior en la PC y
transferí la nueva imagen y los módulos necesarios al Arch activo.

El instalador de Arch para `boot_b` comprueba el dispositivo, los
seis hashes del perfil actual y el hash de la imagen nueva. Respalda
el kernel anterior, escribe y verifica por lectura, y actualiza el
manifiesto que usa OrangeFox. Reiniciá y repetí la comprobación
de los seis hashes. Para recuperación desde fastbootd usá la imagen
anterior y su manifiesto. [Procedimiento verificado](ARCH.md#grabar-un-kernel-en-b-desde-arch) · [Script](../../scripts/install-boot-b-from-arch.sh)
