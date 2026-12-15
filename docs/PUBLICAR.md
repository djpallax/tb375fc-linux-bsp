# Publicación inicial

El repositorio se preparó sin remoto. Desde su raíz, verificar primero el
estado, los nombres de autor y el contenido de las ramas. Sustituir USUARIO
por la cuenta elegida y crear en GitHub un repositorio vacío, sin README
ni licencia generados. Los siguientes comandos requieren acceso de escritura.

```sh
git status --short
git branch -v
git log --all --format='%an <%ae>' | sort -u
python3 tests/check.py
python3 tests/slot-control.py
reuse lint
gitleaks git --redact --log-opts=main .
git remote add origin git@github.com:USUARIO/linux-tb375fc.git
git push --dry-run origin main linux-7.3.6-tb375fc linux-7.3.5-tb375fc base/7.3.5 base/7.3.6
git push -u origin main
git push origin linux-7.3.6-tb375fc linux-7.3.5-tb375fc base/7.3.5 base/7.3.6
```

Si ya se configuró origin, comprobar su URL y omitir el comando que lo agrega.
Las ramas base facilitan la revisión de diferencias. Para revisar los cambios
de cada kernel usar también, por ejemplo,
`gitleaks git --redact --log-opts=base/7.3.6..linux-7.3.6-tb375fc .`.
En la auditoría inicial, las 242 coincidencias del historial completo se
ubicaron en la instantánea original de Linux 7.3.5. Los archivos coincidieron
con los del tarball, incluida la clave de pruebas de SGX distribuida
como archivo de clave privada de ejemplo. Ninguna de esas claves sirve para
una instalación real. Revisar cualquier coincidencia nueva.

Los resultados de compilación son parciales. Se verificaron las dos series
desde sus tarballs, el DT de perfil sintético, la prueba de slots, objetos de
drivers y los módulos de cámara y video con Module.symvers del build de
laboratorio 7.3.6. Quedan por validar una compilación completa desde cero y
un nuevo arranque físico antes de etiquetar una versión instalable.
