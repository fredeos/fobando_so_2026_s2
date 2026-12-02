#!/usr/bin/env bash
# Flash the already-built hardware firmware, restore esp_screen and test access.
# Does not build as root, alter firmware sources, unload modules or change GPIO.
set -euo pipefail

if [[ $EUID != 0 || $# != 2 ]]; then
    echo "Uso: sudo bash tools/esp_screen_flash_test.sh INTERFAZ_USB USUARIO_PRUEBAS" >&2
    exit 1
fi
interface=$1
test_user=$2
project_dir=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
interface_path="/sys/bus/usb/devices/$interface"
usb_device=${interface%%:*}
firmware_build="$project_dir/build/esp32-driver-check"
esp_python=/home/maarigonzalezz/.espressif/python_env/idf5.4_py3.12_env/bin/python

[[ $interface =~ ^[0-9]+-[0-9]+(\.[0-9]+)*:[0-9]+\.[0-9]+$ ]]
id "$test_user" >/dev/null
command -v setfacl >/dev/null
[[ $(cat "/sys/bus/usb/devices/$usb_device/idVendor") == 10c4 ]]
[[ $(cat "/sys/bus/usb/devices/$usb_device/idProduct") == ea60 ]]
[[ -d $interface_path && -e /sys/bus/usb/drivers/esp_screen/bind ]]
[[ -e /sys/bus/usb/drivers/cp210x/bind && -x $esp_python ]]
for image in esp32.bin bootloader/bootloader.bin partition_table/partition-table.bin flash_args; do
    [[ -f "$firmware_build/$image" ]]
done

get_driver() {
    if [[ -L "$interface_path/driver" ]]; then
        basename -- "$(readlink -f -- "$interface_path/driver")"
    else
        echo none
    fi
}

echo "Placa verificada: $interface, USB 10c4:ea60; firmware: $firmware_build/esp32.bin"
case $(get_driver) in
    esp_screen) printf '%s' "$interface" > /sys/bus/usb/drivers/esp_screen/unbind ;;
    cp210x|none) ;;
    *) echo 'La interfaz pertenece a un driver inesperado; detener.' >&2; exit 1 ;;
esac
if [[ $(get_driver) == none ]]; then
    printf '%s' "$interface" > /sys/bus/usb/drivers/cp210x/bind
fi
[[ $(get_driver) == cp210x ]]

ports=()
for tty_path in /sys/class/tty/ttyUSB*; do
    [[ -e $tty_path ]] || continue
    tty_device=$(readlink -f -- "$tty_path/device")
    if [[ $tty_device == *"/$interface/"* ]]; then
        ports+=("/dev/${tty_path##*/}")
    fi
done
[[ ${#ports[@]} == 1 ]] || { echo 'No se identificó un único puerto serial para esta placa.' >&2; exit 1; }
echo "Flasheando exclusivamente ${ports[0]}..."
(
    cd -- "$firmware_build"
    PYTHONDONTWRITEBYTECODE=1 "$esp_python" -m esptool --chip esp32 \
        -p "${ports[0]}" -b 460800 --before default_reset --after hard_reset \
        write_flash @flash_args
)

sleep 2
printf '%s' "$interface" > /sys/bus/usb/drivers/cp210x/unbind
printf '%s' "$interface" > /sys/bus/usb/drivers/esp_screen/bind
[[ $(get_driver) == esp_screen ]]
nodes=()
for node_path in /sys/class/usbmisc/esp_screen*; do
    [[ -e $node_path ]] || continue
    if [[ $(readlink -f -- "$node_path/device") == $(readlink -f -- "$interface_path") ]]; then
        nodes+=("/dev/${node_path##*/}")
    fi
done
[[ ${#nodes[@]} == 1 ]] || { echo 'No se identificó un único nodo esp_screen para esta placa.' >&2; exit 1; }
setfacl -m "u:$test_user:rw" "${nodes[0]}"
echo "OK: firmware cargado; driver restaurado y acceso de prueba para $test_user en ${nodes[0]}"
