# Pruebas del driver conservando el firmware del companero

Esta guia corresponde a `feat/hw_driver`. Utiliza el firmware existente, **256 bytes por trama y 115200 baudios**. No hay que cargar el firmware alternativo que hicimos en `feature/screen_driver`.

## 1. Compilar en la computadora de la placa

Desde `proyecto_2`:

```bash
uname -r
ls -ld /lib/modules/$(uname -r)/build
make screen-kernel-build screen-kernel-info screen-kernel-ping screen-library
```

Debe generarse `build/esp-screen-kernel/esp_screen.ko` y los programas en `output/`. El modulo debe compilarse para el kernel donde se va a cargar.

Las pruebas sin placa son:

```bash
make screen-protocol-test
make screen-library-test
```

Deben terminar en `OK:`. No prueban el montaje fisico ni que el firmware reciba imagenes.

## 2. Preparar el firmware existente

Si la placa ya tiene el firmware de `feat/hw_driver`, no hace falta volver a flashearla. Si hay que cargarlo, usar los comandos que ya tiene esta rama:

```bash
make esp-build
make esp-flash PORT=/dev/ttyUSB0
```

Ajustar el puerto si tiene otro numero. ESP-IDF debe estar instalado; se puede indicar su activador con `IDF_ACTIVATE=/ruta/al/esp-idf/export.sh`.

El flasheo requiere que el dispositivo este asociado a `cp210x`, el driver serial del sistema. Nuestro modulo se asocia despues del flasheo. Los pines y la configuracion de las pantallas son los del companero.

## 3. Identificar la conexion USB

Cerrar monitores seriales y programas que usen la placa:

```bash
lsusb -d 10c4:ea60
ls -l /sys/bus/usb/drivers/cp210x/
```

Debe aparecer Silicon Labs CP210x. La segunda salida contiene una interfaz como `1-2:1.0`. **Es un ejemplo: identificar y usar la interfaz real de la placa.** Si hay varios CP210x, distinguirlos antes de continuar.

Guardar esa interfaz en la misma terminal y comprobarla:

```bash
ESP_USB_INTERFACE='1-2:1.0'
ESP_USB_DEVICE="${ESP_USB_INTERFACE%%:*}"
cat "/sys/bus/usb/devices/$ESP_USB_DEVICE/idVendor"
cat "/sys/bus/usb/devices/$ESP_USB_DEVICE/idProduct"
```

Deben salir `10c4` y `ea60`. Si no, detenerse y corregir la interfaz; no actuar sobre un hub u otro dispositivo.

## 4. Cargar y asociar nuestro modulo

```bash
sudo insmod build/esp-screen-kernel/esp_screen.ko
lsmod | grep esp_screen
readlink -f "/sys/bus/usb/devices/$ESP_USB_INTERFACE/driver"
```

Si `esp_screen` ya esta cargado, no repetir `insmod`. Si la interfaz sigue asociada a `cp210x`, liberarla y asociarla a nuestro driver:

```bash
printf '%s' "${ESP_USB_INTERFACE:?}" | sudo tee /sys/bus/usb/drivers/cp210x/unbind
printf '%s' "${ESP_USB_INTERFACE:?}" | sudo tee /sys/bus/usb/drivers/esp_screen/bind
```

Si ya estaba asociada a `esp_screen`, omitir esas dos lineas.

```bash
ls -l /dev/esp_screen*
sudo ./output/esp-screen-info /dev/esp_screen0
```

Usar el numero de nodo que realmente aparezca. El diagnostico debe identificar USB `10c4:ea60` y la configuracion inicial de 115200. Esto prueba acceso al puente, no todavia al programa del ESP.

## 5. Probar el recorrido completo de comunicacion

```bash
sudo ./output/esp-screen-ping /dev/esp_screen0
```

El programa configura 115200, envia el PING que ya reconoce el firmware y espera `PONG from ESP32` mediante nuestro modulo.

**Resultado esperado:** `OK: PONG del firmware existente usando nuestro modulo ...`.

Esto comprueba biblioteca de sistema/ioctl -> modulo propio -> USB -> ESP -> respuesta. No modifica las pantallas ni requiere agregar comandos nuevos al firmware.

Si `esp-screen-info` funciona pero PING no, revisar que se cargo el firmware correcto, que ambos usan las mismas tramas y que no hay otro programa usando UART0. Guardar tambien:

```bash
sudo dmesg | tail -40
```

Las pruebas fisicas siguen pendientes: no se ejecutaron con la placa al preparar esta integracion.

## 6. Devolver la placa al driver original

Cerrar los programas. Con la placa conectada y la interfaz correcta guardada:

```bash
sudo rmmod esp_screen
sudo modprobe cp210x
readlink -f "/sys/bus/usb/devices/$ESP_USB_INTERFACE/driver"
```

Si no se asocio automaticamente a `cp210x`:

```bash
printf '%s' "${ESP_USB_INTERFACE:?}" | sudo tee /sys/bus/usb/drivers/cp210x/bind
```

Debe volver a aparecer `/dev/ttyUSB0` u otro numero. Si hubo una reconexion, identificar de nuevo la interfaz antes de usarla. No forzar `rmmod` si algun programa mantiene abierto el dispositivo.

## Que no probar todavia

El envio de imagenes y los comandos nuevos de limpieza, LCD y consulta de botones necesitan un adaptador en la aplicacion del firmware existente. No ejecutar el antiguo procedimiento de `screen-control-demo` ni interpretar su ausencia como una averia del hardware.

La siguiente tarea es agregar ese adaptador reutilizando `controllers/`, `peripherals/` y `gpio/`, sin reemplazarlos. Ver [resumen de integracion](INTEGRACION_HW_DRIVER.md).
