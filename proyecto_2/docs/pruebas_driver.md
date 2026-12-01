# Guía para probar el driver y el ESP32

Esta guía es para ejecutar las pruebas en la computadora que tiene conectado el ESP32. La idea es ir por partes: primero comprobar que todo compila, luego comunicarnos con la placa y finalmente probar pantalla, LCD y botones.

**Las pruebas de software ya pasaron. Las pruebas físicas de esta guía todavía están pendientes.** Que un comando compile no significa que el cableado o la pantalla estén correctos.

## 1. Preparar la computadora y el montaje

Necesitamos:

- ESP-IDF instalado para compilar y cargar el firmware del ESP32.
- El ESP32 conectado con un cable USB que permita transmitir datos.
- La TFT ST7735S, el LCD con adaptador PCF8574 y los botones conectados según el montaje acordado.

El programa está preparado para estos pines por defecto:

| Componente | Conexión |
|---|---|
| TFT | SCK 18, MOSI 23, CS 5, DC 17, RESET 16 |
| LCD | SDA 21, SCL 22; dirección I2C inicial `0x27` |
| Botones | switch 32, anterior 25, siguiente 27, confirmar 12 |

**Estos valores vienen principalmente del código anterior** Revisar el cableado antes de cargar el firmware. La dirección del LCD y los ajustes de la TFT pueden necesitar cambios.

Los botones están configurados para conectar el pin a GND al presionarlos. GPIO12 es un pin especial de arranque: no debe quedar elevado externamente durante el reset. Si el montaje utiliza otro pin, cambiarlo en la configuración.

Los pines del ESP32 usan señales de 3.3 V. Si el adaptador del LCD lleva SDA/SCL a 5 V mediante sus resistencias, hace falta adaptar los niveles antes de conectarlo. Revisar también cómo se alimenta el backlight de la TFT: no tiene un GPIO asignado por defecto.


## 2. Entrar al proyecto

Abrir una terminal dentro de `proyecto_2`. 

Mantener esta terminal abierta, más adelante guardaremos en ella el nombre de la conexión USB.

## 3. Comprobar las herramientas y compilar

```bash
uname -r
ls -ld /lib/modules/$(uname -r)/build
test -f /lib/modules/$(uname -r)/build/Makefile && echo "Headers disponibles"
```

El segundo comando muestra el enlace a los headers. El tercero comprueba que su contenido esté disponible. En la captura aparecía el kernel `7.0.0-44-generic`, pero debe usarse el que esté ejecutándose al hacer la prueba.

Si faltan el compilador o los headers, en Ubuntu se pueden instalar con:

```bash
sudo apt update
sudo apt install build-essential linux-headers-$(uname -r)
```

Si el paquete no está disponible, resolver eso antes de continuar.

Compilar el módulo, las bibliotecas y los programas de prueba:

```bash
make screen-kernel-build screen-kernel-info screen-library screen-driver-demo screen-control-demo
```

**Resultado esperado:** termina sin errores y se generan estos archivos:

```text
build/esp-screen-kernel/esp_screen.ko
output/esp-screen-info
output/screen-driver-demo
output/screen-control-demo
```

El `.ko` debe compilarse para el kernel de esta computadora; no conviene copiar uno compilado en otra con una versión diferente.

También se pueden repetir las pruebas sin hardware:

```bash
make screen-protocol-test
make screen-library-test
make screen-firmware-test
```

**Resultado esperado:** cada prueba termina mostrando una línea que empieza por `OK:`. Estas pruebas usan datos y periféricos simulados, todavía no demuestran comunicación con la placa.

## 4. Identificar el ESP32 y su puerto

Conectar la placa y ejecutar:

```bash
lsusb -d 10c4:ea60
ls /dev/ttyUSB*
```

Debe aparecer una línea parecida a:

```text
ID 10c4:ea60 Silicon Labs CP210x UART Bridge
```

El puerto suele ser `/dev/ttyUSB0`, pero puede tener otro número. Para identificarlo, comparar qué aparece al conectar la placa. Cerrar el monitor serial de Arduino, ESP-IDF o cualquier otro programa que use ese puerto.

En los siguientes ejemplos se usa `/dev/ttyUSB0`; reemplazarlo si corresponde.

Si en una prueba anterior la placa quedó asociada a nuestro módulo, primero seguir el paso 11 para devolverla a `cp210x`. **Para cargar el firmware necesitamos el puerto serial del sistema.**

## 5. Cargar el firmware normal

Después:

```bash
make esp-build
make esp-flash PORT=/dev/ttyUSB0
```

**Resultado esperado:** la compilación termina correctamente y el flasheo escribe el firmware y reinicia la placa.

Si aparece que ESP-IDF no está activo, indicar la ruta real de su archivo `export.sh`, por ejemplo:

```bash
make esp-build IDF_ACTIVATE=/ruta/al/esp-idf/export.sh
make esp-flash PORT=/dev/ttyUSB0 IDF_ACTIVATE=/ruta/al/esp-idf/export.sh
```

Usar **`esp-build` y `esp-flash`** para esta prueba. `esp-demo-build` selecciona el demo de LEDs, que no dibuja imágenes ni implementa los controles nuevos.

El firmware normal usa **921600 baudios**. No muestra mensajes de depuración por el puerto porque ese mismo puerto transporta nuestras tramas. Un monitor serial vacío no significa, por sí solo, que el programa falló.

## 6. Entregar la placa a nuestro driver

Ahora cambiaremos quién maneja la conexión: en lugar del driver `cp210x` del sistema, la manejará nuestro módulo. 
Primero identificar la **interfaz USB**:

```bash
ls -l /sys/bus/usb/drivers/cp210x/
```

Entre las entradas puede aparecer un nombre como `1-2:1.0`. Ese es un ejemplo de interfaz, **no el nombre del puerto `/dev/ttyUSB0`**. Si hay varios adaptadores, identificar cuál corresponde al ESP32; para esta primera prueba ayuda dejar conectado únicamente ese adaptador.

Guardar el nombre real en una variable. **No copiar el valor de ejemplo sin comprobarlo:**

```bash
ESP_USB_INTERFACE='1-2:1.0'
ESP_USB_DEVICE="${ESP_USB_INTERFACE%%:*}"
cat "/sys/bus/usb/devices/$ESP_USB_DEVICE/idVendor"
cat "/sys/bus/usb/devices/$ESP_USB_DEVICE/idProduct"
```

**Resultado esperado:** los dos últimos comandos muestran `10c4` y `ea60`. Si muestran otra cosa o el archivo no existe, detenerse y corregir la interfaz elegida.

Cargar nuestro módulo:

```bash
sudo insmod build/esp-screen-kernel/esp_screen.ko
lsmod | grep esp_screen
```

**Resultado esperado:** aparece `esp_screen` en la lista. Esto demuestra que Linux cargó el módulo, pero todavía no que se comunique con el ESP32.

Comprobar quién tiene la interfaz:

```bash
readlink -f "/sys/bus/usb/devices/$ESP_USB_INTERFACE/driver"
```

Si termina en `cp210x`, ejecutar estas dos líneas, en este orden y en la misma terminal:

```bash
printf '%s' "${ESP_USB_INTERFACE:?}" | sudo tee /sys/bus/usb/drivers/cp210x/unbind
printf '%s' "${ESP_USB_INTERFACE:?}" | sudo tee /sys/bus/usb/drivers/esp_screen/bind
```

La primera libera la interfaz y la segunda la asigna a nuestro módulo. Si ya estaba asociada a `esp_screen`, omitir ambas líneas.

Comprobar de nuevo:

```bash
readlink -f "/sys/bus/usb/devices/$ESP_USB_INTERFACE/driver"
ls -l /dev/esp_screen*
```

**Resultado esperado:** el enlace termina en `esp_screen` y aparece `/dev/esp_screen0`. Si aparece otro número, usar ese nombre en los comandos siguientes.

## 7. Comprobar comunicación real

Primero consultar el puente USB:

```bash
sudo ./output/esp-screen-info /dev/esp_screen0
```

Debe mostrar USB `10c4:ea60`, ABI `1`, capacidades `0x00000007` y configuración UART. Esta prueba comprueba el acceso al puente, no una respuesta del programa del ESP.

Ahora consultar al firmware:

```bash
sudo ./output/screen-control-demo /dev/esp_screen0 status
```

**Resultado esperado:** un JSON con `"status":"ok"` y campos como `panel_ready`, `lcd_ready` y `buttons_ready`.

Esta segunda prueba sí recorre biblioteca → nuestro módulo → USB → ESP32 → respuesta. Si funciona, ya hay comunicación real usando el driver.

Un `panel_ready: true` significa que la inicialización SPI terminó sin error; todavía hay que mirar la pantalla, porque SPI no confirma que los píxeles sean visibles. Si `lcd_ready` es falso, revisar dirección I2C, alimentación y conexiones.

## 8. Probar el LCD, los botones y la limpieza

### Texto en el LCD

```bash
sudo ./output/screen-control-demo /dev/esp_screen0 lcd 3 "Hola desde Linux"
```

**Resultado esperado:** el texto aparece en la cuarta fila. Las filas se numeran desde cero: `0`, `1`, `2`, `3`.

Probar las etiquetas de configuración:

```bash
sudo ./output/screen-control-demo /dev/esp_screen0 configure foto01 blur
```

**Resultado esperado:** las primeras dos filas muestran la imagen y el filtro. Esto solo cambia lo mostrado en el LCD; todavía no ejecuta el procesamiento del servidor.

### Botones

Presionar y soltar un botón. Después ejecutar:

```bash
sudo ./output/screen-control-demo /dev/esp_screen0 events
```

**Resultado esperado:** un evento con una de estas acciones:

| Botón | Acción |
|---|---|
| Alternar imagen/filtro | `switch` |
| Anterior | `prev` |
| Siguiente | `next` |
| Confirmar | `confirm` |

El evento incluye `event_id`. Si hay varios pendientes, repetir el comando para leerlos. Cuando se vacía la cola debe aparecer `No hay eventos pendientes.`

Mantener un botón presionado: debe generar una sola pulsación, sin repetirse continuamente. Soltarlo y volver a presionar debe generar otra.

### Limpiar la TFT

```bash
sudo ./output/screen-control-demo /dev/esp_screen0 clear
```

**Resultado esperado:** la TFT queda negra. Si ya estaba negra, esta prueba no permite confirmar visualmente el cambio; repetirla después de enviar la imagen del paso siguiente.

## 9. Enviar una imagen de prueba fácil de reconocer

No podemos pasar directamente un PNG o JPEG al demo: necesita píxeles crudos. Este comando genera un archivo válido con cuatro zonas de color. No requiere instalar bibliotecas de imágenes:

```bash
python3 - <<'PY'
from pathlib import Path

pixels = bytearray()
for y in range(160):
    for x in range(128):
        if y < 80:
            r, g, b = (255, 0, 0) if x < 64 else (0, 255, 0)
        else:
            r, g, b = (0, 0, 255) if x < 64 else (255, 255, 255)
        pixels.extend((b, g, r))  # El formato del enlace es BGR888.

path = Path('output/prueba_colores.raw')
path.parent.mkdir(exist_ok=True)
path.write_bytes(pixels)
print(f'Archivo creado: {path} ({len(pixels)} bytes)')
PY
```

Debe indicar **61 440 bytes**. Enviar la imagen:

```bash
sudo ./output/screen-driver-demo --kernel /dev/esp_screen0 output/prueba_colores.raw 3
```

`--kernel` es importante: selecciona nuestro módulo. El `3` indica tres canales por píxel.

**Resultado esperado:** el programa llega al 100 %, informa que el ESP aceptó la imagen y la pantalla muestra:

| | Izquierda | Derecha |
|---|---|---|
| Arriba | Rojo | Verde |
| Abajo | Azul | Blanco |

El porcentaje representa fragmentos confirmados. La respuesta final llega después del envío de los píxeles al controlador de la TFT. **La comprobación definitiva de colores y orientación consiste en mirar el panel.**

Si rojo y azul están intercambiados, revisar el ajuste de color `MADCTL`. Si está invertida o desplazada, revisar orientación y offsets en `make esp-menuconfig`, recompilar y volver a flashear. Antes de flashear, restaurar el driver original con el paso 11.

Después de ver los colores, repetir `clear`: ahora debe apreciarse que la imagen desaparece.

### Prueba opcional en escala de grises

```bash
python3 - <<'PY'
from pathlib import Path
pixels = bytes(x * 255 // 127 for y in range(160) for x in range(128))
Path('output/prueba_grises.raw').write_bytes(pixels)
print(f'Archivo creado: {len(pixels)} bytes')
PY
sudo ./output/screen-driver-demo --kernel /dev/esp_screen0 output/prueba_grises.raw 1
```

**Resultado esperado:** archivo de 20 480 bytes y una transición de negro a blanco de izquierda a derecha. El `1` selecciona GRAY8.

## 10. Comprobar que los errores se manejan bien

Hacer estas pruebas después de que las anteriores funcionen, una a la vez.

### Evitar que dos programas usen el dispositivo al mismo tiempo

En una terminal dentro del proyecto:

```bash
sudo python3 - <<'PY'
import os
fd = os.open('/dev/esp_screen0', os.O_RDWR)
try:
    input('Dispositivo abierto. Prueba abrirlo desde otra terminal y luego pulsa Enter aquí. ')
finally:
    os.close(fd)
PY
```

Mientras espera, abrir otra terminal en `proyecto_2` y ejecutar:

```bash
sudo ./output/esp-screen-info /dev/esp_screen0
```

**Resultado esperado:** la segunda apertura falla con un mensaje de dispositivo ocupado. Volver a la primera terminal y pulsar Enter para liberarlo. Después debe poder abrirse normalmente.

### Desconectar y volver a conectar

1. Cerrar los programas de prueba y desconectar el USB.
2. Comprobar que desaparece el nodo `/dev/esp_screenN` correspondiente.
3. Reconectar la placa.
4. Repetir la identificación y asociación del paso 6: el nombre de interfaz o el número del nodo pueden cambiar. Si el módulo sigue cargado, no repetir `insmod`.
5. Ejecutar nuevamente `status` y enviar la imagen.

**Resultado esperado:** vuelve a funcionar sin reiniciar Linux. Si se desconecta durante un envío, el programa debe terminar con error o timeout, sin bloquear indefinidamente la computadora. Después hay que reabrir y enviar la imagen desde el comienzo.

Para revisar los mensajes recientes del sistema:

```bash
sudo dmesg | tail -40
```

Guardar cualquier error. No debería aparecer un fallo del kernel como `BUG`, `Oops` o una traza causada por nuestro módulo.

## 11. Dejar la placa con su driver original

Al terminar las pruebas, o antes de volver a flashear, cerrar los programas y mantener la placa conectada. Usar la interfaz real guardada en el paso 6; si hubo una reconexión, identificarla otra vez.

```bash
sudo rmmod esp_screen
sudo modprobe cp210x
readlink -f "/sys/bus/usb/devices/$ESP_USB_INTERFACE/driver"
```

Si el último comando ya termina en `cp210x`, no hace falta hacer nada más. Si todavía no tiene driver, asociarla:

```bash
printf '%s' "${ESP_USB_INTERFACE:?}" | sudo tee /sys/bus/usb/drivers/cp210x/bind
```

Comprobar:

```bash
ls /dev/ttyUSB*
```

Debe reaparecer el puerto serial. Si `rmmod` dice que el módulo está en uso, cerrar el programa que lo tenga abierto; no forzar la descarga.

## Si algo falla

| Lo que aparece | Qué revisar primero |
|---|---|
| `idf.py` no encontrado | Activar ESP-IDF o indicar su `export.sh` con `IDF_ACTIVATE`. |
| Error al flashear | Puerto correcto, permisos, monitor serial cerrado y asociación a `cp210x`. |
| `File exists` al hacer `insmod` | Revisar `lsmod`: puede estar cargado. Para cargar una versión nueva, cerrar programas y descargar primero la anterior. |
| `Invalid module format` | Compilar el módulo para el kernel que muestra `uname -r`. |
| `Key was rejected by service` | El sistema exige una firma de módulo aceptada. Resolver firma/registro de clave; no es un error de comunicación con el ESP. |
| No aparece `/dev/esp_screen0` | Revisar interfaz elegida, asociación a `esp_screen` y mensajes de `dmesg`. |
| `esp-screen-info` funciona pero `status` falla | Firmware normal cargado, velocidad 921600, UART0 libre de otros programas y placa arrancando correctamente. |
| LCD sin texto o `lcd_ready: false` | Dirección I2C, alimentación, SDA/SCL, mapeo del adaptador y contraste del LCD. |
| TFT sin imagen aunque el envío termina | Backlight, alimentación, CS/DC/RESET, cableado SPI y configuración del panel. |
| Colores/orientación incorrectos | `MADCTL` y offsets X/Y; no cambiar el formato BGR del enlace al azar. |
| Botón sin evento o eventos inesperados | Pin, conexión a GND, polaridad y resistencias del montaje. |

Si un paso falla, guardar su salida y resolverlo antes de pasar al siguiente. Una fotografía de la pantalla y el comando que se ejecutó ayudan a distinguir problemas de comunicación, configuración y montaje.

## Evidencia que conviene guardar

- Salida de `uname -r` y `lsusb`.
- Compilación correcta y pruebas que terminan en `OK:`.
- `lsmod` mostrando `esp_screen` y la asociación USB a nuestro módulo.
- Respuesta de `status`.
- Foto del patrón de colores y del LCD.
- Eventos de los cuatro botones.
- Resultado de desconexión/reconexión y mensajes relevantes de `dmesg`.

Con eso podremos demostrar que el módulo se carga, que el ESP responde a través de él y que los periféricos funcionan. La conexión con el servidor/clúster es una prueba posterior y separada.
