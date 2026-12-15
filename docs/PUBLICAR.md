# Mantenimiento de las dos publicaciones

El BSP publica únicamente main. El fork linux-tb375fc conserva los commits
de Linux stable. Consultá las bases exactas en [la guía](WORKSPACE.md).
Trabajá desde la raíz del BSP con el kernel en build/linux.

```sh
git status --short
git -C build/linux status --short
python3 tests/check.py
python3 tests/slot-control.py
tests/profile.sh build/linux
reuse lint
gitleaks git --redact --log-opts=main .
gitleaks git --redact --log-opts=1a0388846138eda9f6eb4258ff227a223afc2f52..tb375fc-7.3.6 build/linux
```

Para 7.3.5 sustituí la revisión, rama y ruta por las correspondientes.
Exportá los cambios de cada versión en orden, actualizá el manifiesto y
los créditos y verificá que la reconstrucción desde el tarball produzca
el mismo árbol Git. Revisá los autores y los diffs antes de publicar
cada rama explícitamente. Evitá subir capturas, claves y compilaciones.

La verificación inicial incluyó ambas series, el DT sintético, la prueba de
slots, objetos de drivers y módulos de cámara y video con Module.symvers
del laboratorio 7.3.6. Validá una compilación completa y un arranque físico
antes de etiquetar una versión instalable.
