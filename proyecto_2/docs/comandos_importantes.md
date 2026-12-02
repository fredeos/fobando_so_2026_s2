
# Comandos utiles para la defensa

## 1. Que equipos y procesos se necesitan

Son **tres computadoras en total**. Tu computadora tambien es parte del cluster:

| Equipo | Funciones | Procesos MPI |
| --- | --- | --- |
| Computadora A | Cliente, circuito ESP32, coordinador y un trabajador | Rank 0 y rank 1 |
| Computadora B | Trabajador | Rank 2 |
| Computadora C | Trabajador | Rank 3 |

El cliente es un programa separado y no cuenta como trabajador MPI. Se inicia
en otra terminal de tu computadora. La ESP32 solo se conecta a la computadora.

```text
Computadora
  cliente -> biblioteca .a -> esp_screen.ko -> USB/ESP32 -> LCD y TFT
     |
     +-- TCP cifrado -> coordinador rank 0
                           +-- trabajador rank 1: tu computadora
                           +-- trabajador rank 2: computadora A
                           +-- trabajador rank 3: computadora B
```

No se inicia manualmente un servidor independiente en cada computadora:
`mpirun` inicia una misma aplicacion con diferentes ranks y funciones.


## 2. Preparacion de tu computadora

En todas las terminales locales de los ejemplos:

```bash
cd /home/user/fobando_so_2026_s2/proyecto_2
```

Para compilar las aplicaciones y las herramientas de demostracion:

```bash
make client-build server-build screen-kernel-info screen-kernel-ping
make screen-driver-demo screen-lcd-demo screen-buttons-demo
```

El modulo kernel se compila aparte:

```bash
uname -r
make screen-kernel-build
```

Se genera `build/esp-screen-kernel/esp_screen.ko`. Debe corresponder al kernel
que muestra `uname -r`; no copiar el .ko a otra computadora con otro kernel.
Los otros nodos no necesitan este modulo ni la ESP32.

## 3. Driver: cambiar la asociacion

`cp210x` es el driver habitual de Linux para esa familia de puentes. Cuando
controla la interfaz aparece normalmente `/dev/ttyUSB0`. Nuestro `esp_screen`
controla esa misma interfaz USB con codigo propio y ofrece `/dev/esp_screenN`.
Durante el uso normal no pasamos los datos por `/dev/ttyUSB0`.

### 3.1. Identificar la placa y la interfaz real

Conecta la placa y ejecuta:
Compilar .ko:
```bash
make screen-kernel-build
```

Retirar la version anterior del kernel:
```bash
sudo rmmod esp_screen
```

Cargar lo nuevo:
```bash
sudo insmod build/esp-screen-kernel/esp_screen.ko
```

comprobar que sirvio y ver el nodo
```bash
lsmod | grep '^esp_screen'
ls -l /dev/esp_screen*
```

ASOCIAR A NUESTRO DRIVER
```bash
printf '%s' '1-1:1.0' | sudo tee /sys/bus/usb/drivers/cp210x/unbind
printf '%s' '1-1:1.0' | sudo tee /sys/bus/usb/drivers/esp_screen/bind
ls -l /dev/esp_screen*
```

### 3.4. Dar acceso al usuario

Usar el nodo que acaba de aparecer:

```bash
SCREEN_DEV='/dev/esp_screen1'
sudo setfacl -m "u:$(id -un):rw" "$SCREEN_DEV"
getfacl "$SCREEN_DEV"
```

Con esta ACL puedes ejecutar el cliente y los demos sin sudo.
Tras desconectar y reconectar USB puede recrearse el nodo: verificar de nuevo
su nombre, asociacion y permisos.


## 4. Probar TFT, LCD y botones por separado

Todos los comandos de esta seccion usan la ESP32 asociada a esp_screen y el
firmware actual. Cerrar el cliente interactivo. Ejecutar un solo demo a la vez:
el driver tiene apertura exclusiva. No se necesita servidor ni DIPS_AES_KEY.

### 4.1. Solo la TFT

```bash
python3 tools/generate_screen_pattern.py
./output/screen-driver-demo --kernel "$SCREEN_DEV" output/screen-color-test.raw 3
./output/screen-driver-demo --kernel "$SCREEN_DEV" output/screen-gray-test.raw 1
```

La primera prueba envia BGR888 de 128x160, la segunda GRAY8. Los argumentos
3 y 1 son canales por pixel. La salida debe terminar en Imagen aceptada por el
ESP32. Comprobar visualmente barras de color/degradado y borde blanco.


### 4.2. Solo el LCD

```bash
./output/screen-lcd-demo "$SCREEN_DEV" 0 "Prueba LCD completa"
./output/screen-lcd-demo "$SCREEN_DEV" 0 "Hola LCD"
./output/screen-lcd-demo "$SCREEN_DEV" 3 "Ultima fila"
./output/screen-lcd-demo "$SCREEN_DEV" 3 ""
```

### 4.3. Solo los botones

```bash
./output/screen-buttons-demo "$SCREEN_DEV"
```

Consulta durante 60 segundos, o hasta Ctrl+C. Para 120 segundos:

```bash
./output/screen-buttons-demo "$SCREEN_DEV" 120
```

| GPIO | Evento | Uso en el menu |
| --- | --- | --- |
| 32 | switch | Volver |
| 25 | prev | Anterior |
| 27 | next | Siguiente |
| 12 | confirm | Elegir/aplicar |


### 4.4. Pruebas avanzadas opcionales del driver

```bash
make screen-hardware-test-build
./output/esp-screen-hardware-test "$SCREEN_DEV" all
```

Incluye errores de argumentos, tiempos de espera, fragmentacion y recuperacion
de sesion. Cambia temporalmente configuraciones y provoca fallos intencionales:
es una prueba de laboratorio, no necesaria para cada arranque ni para la demo
corta. Ejecutarla con todos los otros programas del dispositivo cerrados.

Para mostrar manejo de desconexion, tambien de forma opcional:

```bash
./output/esp-screen-hardware-test "$SCREEN_DEV" disconnect
```

Esperar READY y desconectar solo el USB dentro de la ventana de 60 segundos.
El programa verifica error de transferencia, ENODEV y cierre. Despues reconectar
y repetir identificacion/asociacion/permisos antes de seguir. No retirar USB
durante una presentacion del cliente sin haber elegido esta prueba.

## 5. Ensayo local del procesamiento, sin otras computadoras

Sirve para revisar el software antes de preparar la red. No requiere circuito.
Usa un coordinador y tres trabajadores en tu misma computadora.

Ejemplo rapido que inicia el servidor, procesa una imagen y termina:

```bash
make cluster-demo   IMAGE="images/tamales.jpg"   RESIZE=128x160   FILTER=sharpen   RESULT=output/resultado.png
```

El script genera una clave temporal si no hay una configurada. El resultado
se guarda por defecto en output/processed.png. No usar este comando como
servidor permanente del cliente LCD: esta demostracion atiende una solicitud.

Para controlar servidor y cliente por separado, seguir la seccion 6.

## 6. Misma clave para cliente y servidor

Generar una clave de prueba **una vez**:

```bash
openssl rand -hex 32
```

Copiar los 64 caracteres producidos. En la terminal del servidor y en la del
cliente, sustituir CLAVE_HEX por esa misma cadena, no por una clave nueva:

```bash
export DIPS_AES_KEY='CLAVE_HEX'
```

Servidor permanente local, en terminal 1:

```bash
make cluster-server
```

Esperar Servidor TCP IPv4 escuchando en el puerto 5000. Dejar la terminal
abierta. En terminal 2, con la misma clave, cliente sin circuito:

```bash
./output/client 127.0.0.1 5000 images/michi.jpeg --filter blur --resize 128x160 --output output/processed.png
```

O cliente con circuito (despues de la seccion 3):

```bash
./output/client --screen 127.0.0.1 5000 /dev/esp_screen1 images
```

En una terminal nueva volver a definir SCREEN_DEV o escribir /dev/esp_screen1
directamente. Cliente por comandos y cliente LCD son modos alternativos;
no es necesario ejecutarlos juntos.

## 7. Preparar tres computadoras fisicas

Esta configuracion tambien sirve para ensayar con tu computadora y dos VM
Linux ya creadas, con las salvedades de la seccion 10.

### 7.1. Dependencias y datos de red

En Ubuntu/Debian, instalar en los tres equipos desde su propia cuenta con sudo:

```bash
sudo apt update
sudo apt install build-essential openmpi-bin libopenmpi-dev libssl-dev libpng-dev libjpeg-dev openssh-server rsync
sudo systemctl enable --now ssh
hostname
hostname -I
mpirun --version
```

Usar versiones compatibles de OpenMPI y la misma arquitectura al copiar el
ejecutable. En esta computadora se identifico OpenMPI 4.1.6. Para equipos de
otra arquitectura hay que compilar el mismo codigo en cada equipo.

En tu computadora, si faltan herramientas del driver:

```bash
sudo apt install acl "linux-headers-$(uname -r)"
```

Los paquetes de encabezados corresponden al kernel local; no instalar el .ko
de esta computadora en los otros nodos. ESP-IDF solo hace falta si se va a
recompilar/flashear firmware, no para arrancar este sistema ya preparado.

Ejemplo de direcciones, que debes reemplazar por las de la red real:

| Equipo | IP de ejemplo | Usuario |
| --- | --- | --- |
| Computadora A | 192.168.1.10 | user_a |
| Computadora B | 192.168.1.21 | user_b |
| Computadora C | 192.168.1.22 | user_c |

Elegir IPs de una red donde los tres equipos se alcancen, no una IP de Docker,
loopback o una interfaz virtual aislada. Verificar desde tu computadora:

```bash
ping -c 2 192.168.1.21
ping -c 2 192.168.1.22
ssh usuario_a@192.168.1.21 hostname
ssh usuario_b@192.168.1.22 hostname
```

Que ping falle no prueba por si solo que SSH falle; comprobar ambos. Resolver
la conectividad antes de lanzar el programa MPI.

### 7.2. SSH desde tu computadora hacia las otras dos

Verificar si ya tienes una clave publica:

```bash
ls ~/.ssh/*.pub
```

Si no tiene, crear una con ssh-keygen; no sobrescribir una clave existente:

```bash
ssh-keygen -t ed25519
```

Enviar la clave publica elegida a los otros dos equipos. Ejemplo con el nombre
predeterminado id_ed25519:

```bash
ssh-copy-id -i ~/.ssh/id_ed25519.pub usuario_a@192.168.1.21
ssh-copy-id -i ~/.ssh/id_ed25519.pub usuario_b@192.168.1.22
```

Para usuarios distintos, editar o agregar las entradas correspondientes en
~/.ssh/config de la computadora, conservando las configuraciones que ya tenga:

```text
Host 192.168.1.21
    User usuario_a
    IdentityFile ~/.ssh/id_ed25519

Host 192.168.1.22
    User usuario_b
    IdentityFile ~/.ssh/id_ed25519
```

Ejecutar las conexiones manuales una vez para comprobar la identidad de los
equipos. Si la clave tiene passphrase, cargarla en el agente de tu sesion con
`ssh-add ~/.ssh/id_ed25519`. Antes de MPI deben pasar sin pedir contrasena:

```bash
ssh -o BatchMode=yes 192.168.1.21 hostname
ssh -o BatchMode=yes 192.168.1.22 hostname
```

### 7.3. Misma ruta del ejecutable en los tres equipos

Para evitar que las rutas /home/USUARIO diferentes rompan el lanzamiento MPI,
usaremos `/opt/dips/proyecto_2/output/server` en todos los nodos.

En **cada uno de los tres equipos**, desde su cuenta de usuario habitual:

```bash
sudo install -d -m 755 -o "$(id -un)" -g "$(id -gn)" /opt/dips/proyecto_2/output
```

En tu computadora, desde la raiz del proyecto:

```bash
make server-build
cp output/server /opt/dips/proyecto_2/output/server
rsync -av output/server 192.168.1.21:/opt/dips/proyecto_2/output/server
rsync -av output/server 192.168.1.22:/opt/dips/proyecto_2/output/server
```

Los destinos remotos usan los usuarios definidos en SSH config. Se copia el
ejecutable, no las imagenes ni resultados. Los datos de procesamiento viajan
por la aplicacion cifrada, sin montar directorios compartidos.

Comprobar carga de bibliotecas en las tres computadoras:

```bash
ldd /opt/dips/proyecto_2/output/server
ssh 192.168.1.21 'ldd /opt/dips/proyecto_2/output/server'
ssh 192.168.1.22 'ldd /opt/dips/proyecto_2/output/server'
```

No debe aparecer not found. Si hay incompatibilidad de arquitectura, glibc o
bibliotecas, compilar el mismo codigo en el equipo correspondiente y colocar
su ejecutable en esa misma ruta. No hace falta que el driver este instalado
en A o B.

### 7.4. Verificar el lanzamiento remoto antes de usar el servidor

En la terminal de tu computadora que iniciara el coordinador:

```bash
CLUSTER_HOSTS='192.168.1.10:2,192.168.1.21:1,192.168.1.22:1'
mpirun --oversubscribe -np 4 --map-by slot --host "$CLUSTER_HOSTS" hostname
```

Debe aparecer el hostname de tu computadora dos veces y los de A y B una
vez cada uno. Esto prueba que se lanzan procesos en los equipos correctos;
no prueba todavia el procesamiento de imagenes ni su cifrado.

`:2` y `:1` indican slots para este lanzamiento. Con este orden, map-by slot y
cuatro procesos, el coordinador y un trabajador quedan en tu computadora;
los otros dos trabajadores quedan en A y B.

### 7.5. Iniciar el cluster real

En esa misma terminal de tu computadora, con DIPS_AES_KEY ya configurada:

```bash
mpirun --oversubscribe -np 4 --map-by slot --host "$CLUSTER_HOSTS" -wdir /opt/dips/proyecto_2 -x DIPS_AES_KEY /opt/dips/proyecto_2/output/server 5000 --verify
```

Esperar el mensaje Servidor TCP IPv4 escuchando en el puerto 5000 y los
registros de tres trabajadores con sus hostnames. Dejar la terminal abierta.
No ejecutar otro make cluster-server simultaneamente en el mismo puerto.

Se usa mpirun directamente porque make cluster-server toma la ruta absoluta
de tu carpeta de trabajo; aqui desplegamos el ejecutable en una ruta comun.
`-wdir` tambien evita depender del directorio local de cada usuario remoto.

`--verify` compara contra una ejecucion secuencial y debe informar IGUALES.
Es util para demostrar correccion; agrega trabajo extra y no debe usarse para
medir solamente la mejora de tiempo del procesamiento distribuido.

## 8. Probar el cluster remoto con cliente por comandos, sin circuito

Con el servidor de 7.5 activo, abrir otra terminal en tu computadora. Ir al
proyecto y configurar la misma DIPS_AES_KEY. Como cliente y coordinador estan
en esta misma computadora, usar 127.0.0.1, aunque los trabajadores sean remotos:

```bash
./output/client 127.0.0.1 5000 images/michi.jpeg --filter blur --resize 128x160 --output output/michi-blur.png
./output/client 127.0.0.1 5000 images/michi.jpeg --filter sharpen --resize 128x160 --output output/michi-sharpen.png
./output/client 127.0.0.1 5000 images/michi.jpeg --filter sobel --resize 128x160 --output output/michi-sobel.png
```

El cliente debe informar Resultado autenticado guardado. Abrir los archivos
con el visor de imagenes de tu escritorio. El servidor muestra tareas y
resultados provenientes de ranks con los hostnames de las tres computadoras.

Los nombres de imagen son ejemplos que existen actualmente en images/; puedes
cambiar la ruta por otra PNG/JPEG. `images/` es local al cliente, no una carpeta
compartida entre nodos. Para conservar el tamano original se admite
`--resize original` en este modo por comandos.

Este modo guarda el PNG del servidor y no aplica el giro para la TFT. No
requiere modulo, USB, ACL, ESP32 ni firmware.

## 9. Probar el mismo cluster con el circuito fisico

No cambiar el servidor ni sus trabajadores. Cerrar el cliente por comandos
si aun estuviera ejecutandose y verificar en tu computadora la seccion 3.
La ESP32 se queda conectada a tu computadora, no a A o B.

En la terminal del cliente, en la raiz del proyecto y con la misma clave:

```bash
./output/client --screen 127.0.0.1 5000 /dev/esp_screen1 images
```

Usar el numero real de dispositivo. Recorrido esperado:

1. LCD: Escoge la imagen. prev/next recorren los nombres; confirm elige.
2. LCD: Escoge el filtro. prev/next recorren Blur, Sharpen y Sobel; confirm elige.
3. LCD: Revisar y aplicar. switch vuelve a corregir; confirm envia el trabajo.
4. LCD: Procesando. Los nodos ejecutan resize y filtro.
5. Cliente recibe el PNG, lo decodifica, gira los pixeles 180 grados y envia
   BGR888 o GRAY8 por libscreen.a y esp_screen.ko a la TFT.
6. LCD: Imagen lista en TFT. confirm permite otra seleccion.

El modo fisico siempre solicita 128x160. No guarda un PNG adicional en disco.
La entrada original en images/ se conserva. Las pulsaciones durante el trabajo
se descartan al volver al menu para evitar que apliquen acciones atrasadas.

En terminal deben aparecer Boton recibido y Menu cuando navegas. No es
necesario ejecutar los demos de tools junto al cliente; impedirian compartir
el dispositivo por su apertura exclusiva.

## 10. Ensayar con dos VM y tu computadora

Solo para ensayo: para la defensa aplicar el requisito sin VM del enunciado.
No hace falta que el cliente este virtualizado ni pasar el USB a una VM.

1. Crear o usar dos VM Linux, con nombres distintos y OpenMPI compatible.
2. Conectar host y VM a una red comun. Usar modo puente, o una red host-only
   donde tu computadora alcance ambas VM y ellas se alcancen entre si. Si
   host-only no ofrece Internet, usar otra interfaz NAT solo para instalar
   paquetes. Dos NAT aislados con direcciones repetidas no sirven para MPI.
3. Obtener las IP con hostname -I. Ejemplo host-only: tu computadora
   192.168.56.1, VM A 192.168.56.101 y VM B 192.168.56.102. Son ejemplos, no IP
   garantizadas de tu hipervisor.
4. Repetir 7.1 a 7.3, usando las IP y usuarios de las VM en SSH config y rsync.
5. Sustituir la lista de hosts:

```bash
CLUSTER_HOSTS='192.168.56.1:2,192.168.56.101:1,192.168.56.102:1'
mpirun --oversubscribe -np 4 --map-by slot --host "$CLUSTER_HOSTS" hostname
```

6. Arrancar el servidor con el comando de 7.5 y esa lista de hosts.
7. Ensayo sin circuito: ejecutar los clientes de la seccion 8.
8. Ensayo con circuito: ejecutar el cliente --screen de la seccion 9, en tu
   computadora fisica, con el USB y nuestro driver tambien en tu computadora.

Si hay multiples interfaces y OpenMPI 4 elige una red no alcanzable, se puede
restringir la red usada para el ensayo, ajustando el CIDR real de los tres
equipos. Ejemplo para la red host-only anterior:

```bash
mpirun --oversubscribe -np 4 --map-by slot --host "$CLUSTER_HOSTS" --mca btl self,tcp --mca btl_tcp_if_include 192.168.56.0/24 --mca oob_tcp_if_include 192.168.56.0/24 -wdir /opt/dips/proyecto_2 -x DIPS_AES_KEY /opt/dips/proyecto_2/output/server 5000 --verify
```

Estas opciones de diagnostico corresponden a OpenMPI 4; comprobar la version
si se usa otra. La red MPI entre nodos necesita mas conectividad que abrir
solo el puerto 5000: tambien intervienen SSH y conexiones de control/datos MPI.
