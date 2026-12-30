# NPU (MediaTek APU, MT6897)

Medido el 30 de diciembre de 2026 en Arch con el kernel 7.3.6. El módulo
[`tb375fc-apu`](npu) arranca la NPU al primer uso, le pasa trabajos y la deja
apagarse sola. Es experimental, sólo para root, y todavía no hay
aplicaciones que lo usen.

## Resultado

| Prueba en el MDLA | Resultado |
| --- | --- |
| Producto de matrices int8, 5 casos de 64×64×64 a 512×256×512, 100 veces cada uno | todas las salidas iguales a las de la CPU |
| Control: una fila de entrada alterada | sólo cambia esa fila |
| MNIST, red 784-256-128-32 en int8 | 9813 de 10000 (98,13 %); 320000 salidas iguales a las de la CPU |
| 8100 trabajos, con uno y con cuatro programas a la vez | ninguna salida incorrecta |
| 46 programas terminados con SIGKILL | toda la memoria devuelta |
| Suspender con la NPU apagada, recién usada y recién arrancada, una vez cada una | despierta y sigue funcionando |
| Pedir y devolver memoria sin ejecutar trabajos | se apaga sola las 11 veces |

El firmware informa 7 µs para 64×64×64 y 29 µs para 512×256×512, en un
núcleo: unos 2,3 billones de multiplicaciones por segundo. De punta a punta
cada trabajo tarda alrededor de medio milisegundo; casi todo es mensajería.

## Contextos que pierden el resultado

Después de cada encendido el firmware reparte los trabajos entre 32
contextos, y luego entre los últimos 30 en ronda. El segundo trabajo corre e
informa éxito, pero su salida nunca llega a la memoria: 67 de 67 encendidos
en una medición, sin fallar otro lugar. En arranques en frío también falló el
quinto, con el segundo o sin él.

La causa no se conoce. No lo cambiaron las pausas, la potencia, la sesión, la
tabla de permisos, los saludos de los controladores de MediaTek ni repetir la
memoria en la dirección sin desplazar. El módulo ocupa esos dos lugares con
trabajos vacíos. Si otro contexto fallara, el módulo no lo notaría:
`stress.py` compara cada salida.

## Cómo arranca

1. LK deja cargado el firmware del controlador (un RISC-V); no hace falta
   copiarlo ni redistribuirlo.
2. TF-A enciende el bloque y arranca el controlador con la SMC `0x51e`.
3. Linux arma la tabla de páginas de los IOMMU `0x19010000` y `0x19015000`.
   El hipervisor mantiene una copia, que es la que usa el hardware: después
   de cada mapeo hay que avisarle con la SMC `0xbb00ffa7`, tabla 1.
4. La configuración, con los búferes de mensajes, registro y MVPU, se
   entrega en `0x190e1048`.
5. El firmware responde por el buzón `0x190e1000` en unos 5 ms.

Los trabajos usan la versión 4 de los mensajes de MediaTek. El saludo
informa las unidades MDLA (2 núcleos), VPU (1), EDMA_LITE (2), MVPU y uP.
Sólo se probó el MDLA. Los datos se direccionan 512 MiB por debajo de su
dirección de E/S; los búferes de comandos, sin desplazar.

Las secuencias salen del código GPL de MediaTek publicado por Motorola. Las
instrucciones del MDLA las genera
[arch-in-npu](https://github.com/LemonFan-maker/arch-in-npu) (MIT), escrito para
el MDLA 5.1 del MT6989; en este 5.0 funcionaron sin cambios.

## Encendido

- El primer uso arranca el firmware en unos 26 ms.
- El firmware pide apagarse cuando pasa el tiempo indicado por el último
  trabajo (`keep_ms`): con 20, 100 y 500 ms se apagó a los 21, 100 y 500.
  Tras el primer arranque espera 5 s.
- Al siguiente uso despierta en unos 5 ms. Hay que devolverles a los IOMMU
  sus registros y la tabla de páginas.
- Sólo pide apagarse después de un trabajo. Si se enciende para cambiar la
  tabla de páginas, el módulo agrega uno vacío.

`/sys/class/misc/apu/state` y `power_ons` muestran el estado y la cantidad de
encendidos.

## Uso

[`npu/tb375fc-apu.h`](npu/tb375fc-apu.h) define tres operaciones sobre
`/dev/apu`: pedir memoria, devolverla y ejecutar un trabajo.
[`npu/apu.py`](npu/apu.py) las envuelve. Para compilar el módulo:

```sh
make -C $KERNEL O=$SALIDA ARCH=arm64 LLVM=1 M=$PWD/bringup/npu modules
```

Las pruebas se generan en la PC, desde `bringup/npu`, con `arch-in-npu` en
`$A` y los cuatro archivos de MNIST en `mnist`:

```sh
cc -O3 -march=native -ffast-math -fopenmp -shared -fPIC -I$A/include \
  -o libmdla5.so $A/src/mdla5_emit.c reference.c
mkdir -p gemm net
python3 gemm_gen.py gemm
python3 mnist_gen.py mnist net && cp mnist/t10k-* net/
```

En la tablet, como root:

```sh
insmod tb375fc-apu.ko
python3 gemm_run.py gemm
python3 mnist_run.py net
python3 stress.py gemm
```

## Límites

- El módulo no se puede descargar: el hipervisor conserva la tabla de
  páginas. Para cambiar de versión hay que reiniciar.
- Los programas comparten un espacio de direcciones en la NPU, y un trabajo
  puede leer y escribir la memoria de los demás. Por eso `/dev/apu` es sólo
  para root.
- Los trabajos se ejecutan de a uno, en un núcleo del MDLA.
- La memoria interna del MDLA limita cada trabajo a
  `entrada/128 + pesos/256 ≤ 2047`, en bytes.
- Hay 112 MiB de direcciones para los programas, hasta 32 MiB por pedido.

Para proponerlo al kernel falta declarar los IOMMU en `mtk_iommu`, aislar los
programas, y pasar a `drivers/accel`, que hoy no está en la configuración.
