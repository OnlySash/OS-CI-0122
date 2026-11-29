# NachOS – Memoria virtual (directorio `vm`)

Carga de páginas por demanda, TLB y área de SWAP, con **Second Chance** para el
reemplazo de marcos y de entradas de la TLB (no se usó LRU).

Todo se compila y se corre desde `code/vm/`. Los símbolos `VM` y `USE_TLB`
ya están en `vm/Makefile`.

## 1. Compilar el kernel

```bash
cd code/vm
make clean && make 2>&1 | tee ../make_vm.log     # genera ./nachos
```

- Si `make` dice que no hay regla para `/usr/include/c++/NN/...`, la lista de
  dependencias del Makefile es de otra versión de g++: `make depend` (necesita `ed`)
  y luego `make clean && make`.
- Cantidad de marcos: en `machine/machine.h`, `const int NumPhysPages = 32;`.
  Para la prueba con 4 marcos se cambia a `4` y se repite `make clean && make`.

## 2. Compilar los programas de usuario

```bash
cd code/test
make halt shell sort matmult todos               # usa el compilador cruzado de ../bin
```

Los `.lab` (`halt.2.lab`, `matmult5.lab`, `matmult20.lab`, `sort.lab`) ya vienen
compilados y deben estar en `code/test/`. No se abren: se ejecutan con `nachos`.

## 3. Pruebas (desde `code/vm`)

Banderas útiles: `-d a` (accesos a memoria), `-d v` (páginas cargadas),
`-d e` (muestra el `Exit status`).

| Qué se prueba | Comando | Resultado con 32 marcos |
|---|---|---|
| Fallos de página básicos | `./nachos -d v -x ../test/halt.2.lab` | 3 faltas, `Machine halting!` |
| Programa compilado en `test/` | `./nachos -x ../test/halt` | 3 faltas |
| matmult 5x5 | `./nachos -d e -x ../test/matmult5.lab` | Exit 80, 11 faltas, 999 PFE, sin swap |
| matmult 20x20 | `./nachos -d e -x ../test/matmult20.lab` | Exit 7220, 81 faltas, ~58828 PFE, swap 34 lect. / 40 escr. |
| sort | `./nachos -d e -x ../test/sort.lab` | Exit 1023, 2300 faltas, ~1057708 PFE, swap 2249 / 2256 |
| Varios procesos | `./nachos -x ../test/shell` y escribir `../test/sort` y luego `../test/halt` | 2428 faltas, swap 2365 / 2371 |

Con `NumPhysPages = 4` (mismos comandos): matmult5 → 999 faltas, swap 540/262;
matmult20 → 58826 faltas, swap 33183/17202; sort → 1057622 faltas,
swap 271118/271150. Los tres mantienen el mismo `Exit status` (80, 7220, 1023).

En el `shell`, el `--` es su prompt: se escribe solo la ruta (`../test/sort`) y Enter.

## 4. Qué imprime al final

- `Paging: faults N` → páginas que no estaban en memoria y hubo que cargar.
- `PageFaultException (fallos de TLB): N` → todas las excepciones de TLB.
- `Maxima posicion del SWAP ocupada: N` (`-1` = no se usó el swap).
- `Disk I/O` → lecturas y escrituras del swap.

## 5. Archivos modificados

`threads/system.h`, `threads/system.cc` (tabla de marcos, archivo `SWAP`),
`userprog/addrspace.h`, `userprog/addrspace.cc` (carga por demanda, TLB, swap,
reemplazo), `userprog/exception.cc` (manejo de `PageFaultException`),
`userprog/progtest.cc` y `userprog/syscall.h` (constantes `SC_Msg*`), `vm/Makefile`
(dependencias regeneradas).

## 6. Problemas conocidos

- Al terminar la prueba del `shell` (`halt` desde un proceso hijo) aparece
  `Assertion failed ... thread.cc` después de imprimir las estadísticas:
  `Cleanup()` borra el hilo actual y solo el hilo `main` puede hacerlo.
- Si el compilador dice que faltan `SC_MsgGet/Ctl/Recv/Send`, reponer en
  `userprog/syscall.h` (después de `SC_Shutdown`): 100, 101, 102 y 103.
- Cada prueba crea un archivo `SWAP` en `vm/`; se borra al cerrar normalmente.
  Si se interrumpe con Ctrl+C o Ctrl+Z, borrarlo con `rm -f SWAP`.