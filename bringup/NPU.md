# NPU (MediaTek APU, MT6897)

Medido el 30 de diciembre de 2026 en Arch con el kernel 7.3.6. La NPU
arranca y ejecuta trabajos desde Linux mediante una sonda de laboratorio.
Todavía no hay un controlador para uso diario.

## Resultado

Con los contextos defectuosos salteados, como se explica abajo:

| Prueba en el MDLA | Resultado |
| --- | --- |
| Producto de matrices int8, 5 casos de 64×64×64 a 512×256×512, 100 veces cada uno | todas las salidas iguales a las de la CPU |
| Control: una fila de entrada alterada | sólo cambia esa fila |
| MNIST, red 784-256-128-32 en int8, 5 pasadas | 9813 de 10000 (98,13 %); 320000 salidas iguales a las de la CPU en cada una |

El firmware informa 8 µs para 64×64×64 y 24 µs para 512×256×512, en un
núcleo: unos 2,8 billones de multiplicaciones por segundo. Cada trabajo
tarda unos 280 µs de punta a punta; casi todo es mensajería. Las 10000
imágenes ocuparon la NPU 2,6 ms.

## Contextos que no ejecutan

En tres de cuatro arranques, uno o dos trabajos de cada 30 terminaron sin
ejecutarse. El firmware informa éxito y la salida queda sin escribir. Sin
saltearlos, MNIST bajó a entre 81 % y 89 %.

- El firmware recorre 32 lugares en la primera vuelta y 30 en las
  siguientes. Fallaron siempre los trabajos 1, 4 o ambos de la primera, y
  los mismos lugares después.
- Ocurrió con el módulo de esta carpeta y con los anteriores.
- No lo cambiaron las pausas, la potencia pedida, la sesión, la tabla de
  permisos, el búfer auxiliar del MDLA ni los saludos que hacen los
  controladores de MediaTek. Los IOMMU no registraron fallos.

La cantidad coincide con los contextos del APUMMU en el código de MediaTek,
pero la causa no está confirmada. `Apu.calibrate()` mide qué lugares fallan
con un producto conocido, y `run()` los ocupa con un trabajo vacío. Sólo
sirve con un programa por vez.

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

## Repetir la prueba

[`npu-probe`](npu-probe) contiene el módulo y los programas. En la PC, con
`arch-in-npu` en `$A` y los cuatro archivos de MNIST en `mnist`:

```sh
cc -O3 -march=native -ffast-math -fopenmp -shared -fPIC -I$A/include \
  -o libmdla5.so $A/src/mdla5_emit.c reference.c
mkdir -p gemm net
python3 gemm_gen.py gemm
python3 mnist_gen.py mnist net && cp mnist/t10k-* net/
```

En la tablet, como root:

```sh
insmod tb375fc-apu-probe.ko
python3 apu.py
python3 gemm_run.py gemm
python3 mnist_run.py net gemm
```

## Límites

- El módulo se carga una sola vez por arranque y no se descarga. Un segundo
  intento de crear la tabla de páginas coincidió con un reinicio; la causa
  no está confirmada.
- Mientras está cargado, impide la suspensión, que no se probó con la NPU
  encendida. La NPU queda encendida hasta reiniciar: el firmware no volvió a
  pedir el apagado por ocio, y TF-A rechaza prepararla dos veces.
- `/dev/apu0` es sólo para root: un trabajo puede leer y escribir toda la
  memoria mapeada para la NPU.
- La memoria interna del MDLA limita cada trabajo a
  `entrada/128 + pesos/256 ≤ 2047`, en bytes.

Para un controlador falta declarar los IOMMU en `mtk_iommu`, administrar el
encendido y la suspensión, y exponer los trabajos por `drivers/accel`.
