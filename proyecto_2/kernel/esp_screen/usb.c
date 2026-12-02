// SPDX-License-Identifier: GPL-2.0
/*
 * CP210x transport for the screen project. Own USB control/bulk operations;
 * no dependency on cp210x, usbserial or TTY. Frame engine is in protocol.c.
 */
#include <linux/compat.h>
#include <linux/fs.h>
#include <linux/kref.h>
#include <linux/ktime.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/slab.h>
#include <linux/uaccess.h>
#include <linux/usb.h>

#include "uapi/esp_screen.h"
#include "common/screen_link_config.h"
#include "protocol.h"

#define ESP_SCREEN_MINOR_BASE 192
#define ESP_CONTROL_TIMEOUT_MS 1000

/* CP210x USB register protocol. See the references in SCREEN_KERNEL_DRIVER.md. */
#define CP_IFC_ENABLE 0x00
#define CP_LINE_CTL 0x03
#define CP_MODEM_CTL 0x07
#define CP_PURGE 0x12
#define CP_FLOW 0x13
#define CP_BAUDRATE 0x1e
#define CP_HOST_TO_INTERFACE 0x41
#define CP_8N1 0x0800
#define CP_DTR_RTS_INACTIVE 0x0300
#define CP_PURGE_ALL 0x000f

struct esp_screen_device {
    struct kref refs;
    struct usb_device *usb;
    struct usb_interface *interface;
    struct mutex io_lock;
    struct esp_screen_info info;
    struct esp_screen_config config;
    u8 *rx_buffer;
    u8 *tx_buffer;
    size_t rx_capacity;
    size_t rx_length;
    size_t rx_offset;
    int rx_error;
    bool uart_ready;
    bool disconnected;
    bool opened;
    bool framed_session;
    bool message_pending;
    struct esp_protocol_state protocol;
    struct esp_screen_message message;
};

/* Serializes lookup/open against disconnect. I/O uses the per-device lock. */
static DEFINE_MUTEX(esp_screen_lock);
static struct usb_driver esp_screen_driver;

static void esp_screen_delete(struct kref *ref)
{
    struct esp_screen_device *dev;

    dev = container_of(ref, struct esp_screen_device, refs);
    usb_put_intf(dev->interface);
    usb_put_dev(dev->usb);
    kfree(dev->rx_buffer);
    kfree(dev->tx_buffer);
    kfree(dev);
}

/* All transport helpers are called with io_lock held. Runtime autosuspend is
 * not supported, so USB core keeps the bound interface active.
 */
static int esp_control(struct esp_screen_device *dev, u8 request, u16 value,
                       const void *data, u16 length)
{
    int ret;

    ret = usb_control_msg_send(dev->usb, 0, request, CP_HOST_TO_INTERFACE,
                               value, dev->info.interface_number, data, length,
                               ESP_CONTROL_TIMEOUT_MS, GFP_KERNEL);
    if (ret)
        dev_err(&dev->interface->dev,
                "USB control request=0x%02x value=0x%04x length=%u failed: %d\n",
                request, value, length, ret);
    return ret;
}

static bool esp_config_valid(const struct esp_screen_config *cfg)
{
    return (cfg->baudrate == 115200 || cfg->baudrate == 921600) &&
           cfg->read_timeout_ms > 0 &&
           cfg->read_timeout_ms <= ESP_SCREEN_MAX_TIMEOUT_MS &&
           cfg->write_timeout_ms > 0 &&
           cfg->write_timeout_ms <= ESP_SCREEN_MAX_TIMEOUT_MS && !cfg->flags;
}

static int esp_set_baudrate(struct esp_screen_device *dev, u32 baudrate)
{
    __le32 rate = cpu_to_le32(baudrate);

    return esp_control(dev, CP_BAUDRATE, 0, &rate, sizeof(rate));
}

static int esp_purge(struct esp_screen_device *dev)
{
    int ret = esp_control(dev, CP_PURGE, CP_PURGE_ALL, NULL, 0);

    if (!ret) {
        dev->rx_length = 0;
        dev->rx_offset = 0;
        dev->rx_error = 0;
        dev->framed_session = false;
        dev->message_pending = false;
        esp_protocol_reset(&dev->protocol);
    }
    return ret;
}

static int esp_uart_start(struct esp_screen_device *dev)
{
    /* All zero: no CTS/DSR/DCD gating, XON/XOFF or automatic DTR/RTS. */
    __le32 flow[4] = {0};
    int ret;

    /* Reset an inherited event-insertion mode before treating RX as raw bytes. */
    ret = esp_control(dev, CP_IFC_ENABLE, 0, NULL, 0);
    if (ret)
        return ret;
    ret = esp_control(dev, CP_IFC_ENABLE, 1, NULL, 0);
    if (ret)
        return ret;
    ret = esp_control(dev, CP_LINE_CTL, CP_8N1, NULL, 0);
    if (ret)
        goto fail;
    ret = esp_set_baudrate(dev, dev->config.baudrate);
    if (ret)
        goto fail;
    ret = esp_control(dev, CP_FLOW, 0, flow, sizeof(flow));
    if (ret)
        goto fail;
    /* Deassert both modem lines together; no ESP boot/reset pulse sequence. */
    ret = esp_control(dev, CP_MODEM_CTL, CP_DTR_RTS_INACTIVE, NULL, 0);
    if (ret)
        goto fail;
    ret = esp_purge(dev);
    if (ret)
        goto fail;
    dev->uart_ready = true;
    return 0;
fail:
    esp_control(dev, CP_IFC_ENABLE, 0, NULL, 0);
    return ret;
}

static int esp_screen_open(struct inode *inode, struct file *file)
{
    struct usb_interface *interface;
    struct esp_screen_device *dev;
    int ret = -ENODEV;

    /* This synchronous milestone has bounded waits, not nonblocking/poll I/O. */
    if (file->f_flags & O_NONBLOCK)
        return -EOPNOTSUPP;
    mutex_lock(&esp_screen_lock);
    interface = usb_find_interface(&esp_screen_driver, iminor(inode));
    if (!interface)
        goto out;
    dev = usb_get_intfdata(interface);
    if (!dev)
        goto out;
    mutex_lock(&dev->io_lock);
    if (dev->disconnected)
        goto out_io;
    /* Only one owner may consume the future ACK/response stream at a time. */
    if (dev->opened) {
        ret = -EBUSY;
        goto out_io;
    }
    ret = nonseekable_open(inode, file);
    if (ret)
        goto out_io;
    /* This driver does not advertise supports_autosuspend or provide PM
     * callbacks. USB core leaves interface runtime PM disabled in that case;
     * usb_autopm_get_interface() would fail with -EACCES even while active.
     */
    ret = esp_uart_start(dev);
    if (ret)
        goto out_io;
    kref_get(&dev->refs);
    dev->opened = true;
    file->private_data = dev;
out_io:
    mutex_unlock(&dev->io_lock);
out:
    mutex_unlock(&esp_screen_lock);
    return ret;
}

static int esp_screen_release(struct inode *inode, struct file *file)
{
    struct esp_screen_device *dev = file->private_data;

    mutex_lock(&dev->io_lock);
    if (!dev->disconnected) {
        esp_control(dev, CP_IFC_ENABLE, 0, NULL, 0);
    }
    dev->uart_ready = false;
    dev->rx_length = dev->rx_offset = 0;
    dev->rx_error = 0;
    dev->opened = false;
    mutex_unlock(&dev->io_lock);
    kref_put(&dev->refs, esp_screen_delete);
    return 0;
}

static long esp_framed_ioctl(struct esp_screen_device *dev, unsigned int cmd,
                             void __user *argument);

static long esp_screen_ioctl(struct file *file, unsigned int cmd,
                            unsigned long arg)
{
    struct esp_screen_device *dev = file->private_data;
    struct esp_screen_info info;
    struct esp_screen_config cfg;
    int ret = 0;

    switch (cmd) {
    case ESP_SCREEN_IOC_GET_INFO:
    case ESP_SCREEN_IOC_GET_CONFIG:
    case ESP_SCREEN_IOC_PURGE:
    case ESP_SCREEN_IOC_SEND:
    case ESP_SCREEN_IOC_RECEIVE:
        break;
    case ESP_SCREEN_IOC_SET_CONFIG:
        if (copy_from_user(&cfg, (void __user *)arg, sizeof(cfg)))
            return -EFAULT;
        if (!esp_config_valid(&cfg))
            return -EINVAL;
        break;
    default:
        return -ENOTTY;
    }
    if (mutex_lock_interruptible(&dev->io_lock))
        return -ERESTARTSYS;
    if (dev->disconnected) {
        mutex_unlock(&dev->io_lock);
        return -ENODEV;
    }
    switch (cmd) {
    case ESP_SCREEN_IOC_GET_INFO:
        info = dev->info;
        ret = copy_to_user((void __user *)arg, &info, sizeof(info)) ? -EFAULT : 0;
        break;
    case ESP_SCREEN_IOC_GET_CONFIG:
        ret = copy_to_user((void __user *)arg, &dev->config,
                           sizeof(dev->config)) ? -EFAULT : 0;
        break;
    case ESP_SCREEN_IOC_SET_CONFIG:
        if (!dev->uart_ready) {
            ret = -EIO;
            break;
        }
        if (cfg.baudrate != dev->config.baudrate) {
            if (dev->framed_session) {
                ret = -EBUSY;
                break;
            }
            ret = esp_set_baudrate(dev, cfg.baudrate);
            /* A failed USB request may leave the chip in an uncertain state.
             * Fail closed; close/reopen reinitializes the full UART setup.
             */
            if (ret)
                dev->uart_ready = false;
        }
        if (!ret)
            dev->config = cfg;
        break;
    case ESP_SCREEN_IOC_PURGE:
        ret = esp_purge(dev);
        break;
    case ESP_SCREEN_IOC_SEND:
    case ESP_SCREEN_IOC_RECEIVE:
        ret = esp_framed_ioctl(dev, cmd, (void __user *)arg);
        break;
    }
    mutex_unlock(&dev->io_lock);
    return ret;
}

#ifdef CONFIG_COMPAT
static long esp_screen_compat_ioctl(struct file *file, unsigned int cmd,
                                   unsigned long arg)
{
    return esp_screen_ioctl(file, cmd, (unsigned long)compat_ptr(arg));
}
#endif

/* Fill a packet-sized buffer; callers consume only the bytes they need. */
static int esp_rx_fill(struct esp_screen_device *dev, unsigned int timeout)
{
    int actual = 0, ret;

    if (dev->rx_offset != dev->rx_length)
        return 0;
    if (dev->rx_error) {
        ret = dev->rx_error;
        dev->rx_error = 0;
        return ret;
    }
    dev->rx_length = dev->rx_offset = 0;
    ret = usb_bulk_msg(dev->usb,
                       usb_rcvbulkpipe(dev->usb, dev->info.bulk_in),
                       dev->rx_buffer, dev->rx_capacity, &actual, timeout);
    if (actual > 0) {
        dev->rx_length = actual;
        dev->rx_error = ret;
        return 0;
    }
    return ret ? ret : -ETIMEDOUT;
}

static ssize_t esp_screen_read(struct file *file, char __user *buf,
                              size_t count, loff_t *offset)
{
    struct esp_screen_device *dev = file->private_data;
    size_t n, missing;
    ssize_t ret;

    if (file->f_flags & O_NONBLOCK)
        return -EOPNOTSUPP;
    if (mutex_lock_interruptible(&dev->io_lock))
        return -ERESTARTSYS;
    ret = -ENODEV;
    if (dev->disconnected)
        goto out;
    ret = 0;
    if (!count)
        goto out;
    ret = -EIO;
    if (!dev->uart_ready)
        goto out;
    ret = -EBUSY;
    if (dev->framed_session)
        goto out;
    ret = esp_rx_fill(dev, dev->config.read_timeout_ms);
    if (ret)
        goto out;
    n = min_t(size_t, count, dev->rx_length - dev->rx_offset);
    missing = copy_to_user(buf, dev->rx_buffer + dev->rx_offset, n);
    n -= missing;
    dev->rx_offset += n;
    ret = n ? (ssize_t)n : -EFAULT;
out:
    mutex_unlock(&dev->io_lock);
    return ret;
}

static ssize_t esp_screen_write(struct file *file, const char __user *buf,
                               size_t count, loff_t *offset)
{
    struct esp_screen_device *dev = file->private_data;
    size_t n = min_t(size_t, count, ESP_SCREEN_MAX_TRANSFER);
    int actual = 0, err;
    ssize_t ret;

    if (file->f_flags & O_NONBLOCK)
        return -EOPNOTSUPP;
    if (mutex_lock_interruptible(&dev->io_lock))
        return -ERESTARTSYS;
    ret = -ENODEV;
    if (dev->disconnected)
        goto out;
    ret = 0;
    if (!count)
        goto out;
    ret = -EIO;
    if (!dev->uart_ready)
        goto out;
    ret = -EBUSY;
    if (dev->framed_session)
        goto out;
    ret = -EFAULT;
    if (copy_from_user(dev->tx_buffer, buf, n))
        goto out;
    err = usb_bulk_msg(dev->usb,
                       usb_sndbulkpipe(dev->usb, dev->info.bulk_out),
                       dev->tx_buffer, n, &actual,
                       dev->config.write_timeout_ms);
    /* Do not retransmit an already delivered prefix after a partial timeout. */
    ret = actual > 0 ? actual : (err ? err : -EIO);
out:
    mutex_unlock(&dev->io_lock);
    return ret;
}

static unsigned long long esp_now_ms(void *context)
{
    return ktime_to_ms(ktime_get());
}

static int esp_protocol_read_bytes(void *context, __u8 *buffer, size_t count,
                                   unsigned int timeout)
{
    struct esp_screen_device *dev = context;
    size_t n;
    int ret = esp_rx_fill(dev, timeout);

    if (ret)
        return ret;
    n = min_t(size_t, count, dev->rx_length - dev->rx_offset);
    memcpy(buffer, dev->rx_buffer + dev->rx_offset, n);
    dev->rx_offset += n;
    return n;
}

static int esp_protocol_write_bytes(void *context, const __u8 *buffer,
                                    size_t count, unsigned int timeout)
{
    struct esp_screen_device *dev = context;
    int actual = 0, ret;

    if (!count || count > ESP_SCREEN_MAX_TRANSFER)
        return -EINVAL;
    memcpy(dev->tx_buffer, buffer, count);
    ret = usb_bulk_msg(dev->usb,
                       usb_sndbulkpipe(dev->usb, dev->info.bulk_out),
                       dev->tx_buffer, count, &actual, timeout);
    return actual > 0 ? actual : (ret ? ret : -EIO);
}

/* io_lock spans each complete frame operation, including its ACK. */
static long esp_framed_ioctl(struct esp_screen_device *dev, unsigned int cmd,
                             void __user *argument)
{
    struct esp_protocol_ops ops = {
        .context = dev,
        .read = esp_protocol_read_bytes,
        .write = esp_protocol_write_bytes,
        .now_ms = esp_now_ms,
    };
    struct esp_screen_message message;
    int ret;

    if (!dev->uart_ready)
        return -EIO;
    if (copy_from_user(&message, argument, sizeof(message)))
        return -EFAULT;
    if (!message.timeout_ms || message.timeout_ms > ESP_SCREEN_MAX_TIMEOUT_MS ||
        message.reserved || (cmd == ESP_SCREEN_IOC_SEND &&
        (!message.length || message.length > PROTOCOL_PAYLOAD_BYTES ||
         message.relevance > 255)))
        return -EINVAL;
    dev->framed_session = true;
    if (cmd == ESP_SCREEN_IOC_SEND) {
        if (dev->message_pending)
            return -EBUSY;
        return esp_protocol_send(&dev->protocol, &ops, &message);
    }
    if (!dev->message_pending) {
        memset(&dev->message, 0, sizeof(dev->message));
        dev->message.timeout_ms = message.timeout_ms;
        ret = esp_protocol_receive(&dev->protocol, &ops, &dev->message);
        if (ret)
            return ret;
        dev->message_pending = true;
    }
    /* Retain an ACKed response if userspace supplied an invalid output address.
     * The next RECEIVE can fetch it without consuming another wire frame.
     */
    if (copy_to_user(argument, &dev->message, sizeof(dev->message)))
        return -EFAULT;
    dev->message_pending = false;
    return 0;
}

static const struct file_operations esp_screen_fops = {
    .owner = THIS_MODULE,
    .open = esp_screen_open,
    .release = esp_screen_release,
    .read = esp_screen_read,
    .write = esp_screen_write,
    .unlocked_ioctl = esp_screen_ioctl,
#ifdef CONFIG_COMPAT
    .compat_ioctl = esp_screen_compat_ioctl,
#endif
    .llseek = noop_llseek,
};

static struct usb_class_driver esp_screen_class = {
    .name = "esp_screen%d",
    .fops = &esp_screen_fops,
    .minor_base = ESP_SCREEN_MINOR_BASE,
};

static int esp_screen_probe(struct usb_interface *interface,
                            const struct usb_device_id *id)
{
    struct usb_device *usb = interface_to_usbdev(interface);
    struct usb_endpoint_descriptor *bulk_in, *bulk_out;
    struct esp_screen_device *dev;
    int ret;

    ret = usb_find_common_endpoints(interface->cur_altsetting,
                                   &bulk_in, &bulk_out, NULL, NULL);
    if (ret)
        return ret;
    if (!usb_endpoint_maxp(bulk_in) || usb_endpoint_maxp(bulk_in) > 1024)
        return -ENODEV;
    dev = kzalloc(sizeof(*dev), GFP_KERNEL);
    if (!dev)
        return -ENOMEM;
    kref_init(&dev->refs);
    mutex_init(&dev->io_lock);
    dev->usb = usb_get_dev(usb);
    dev->interface = usb_get_intf(interface);
    dev->rx_capacity = roundup(ESP_SCREEN_MAX_TRANSFER,
                                usb_endpoint_maxp(bulk_in));
    dev->rx_buffer = kmalloc(dev->rx_capacity, GFP_KERNEL);
    dev->tx_buffer = kmalloc(ESP_SCREEN_MAX_TRANSFER, GFP_KERNEL);
    if (!dev->rx_buffer || !dev->tx_buffer) {
        kref_put(&dev->refs, esp_screen_delete);
        return -ENOMEM;
    }
    dev->info.abi_version = ESP_SCREEN_ABI_VERSION;
    dev->info.vendor_id = le16_to_cpu(usb->descriptor.idVendor);
    dev->info.product_id = le16_to_cpu(usb->descriptor.idProduct);
    dev->info.interface_number = interface->cur_altsetting->desc.bInterfaceNumber;
    dev->info.bulk_in = bulk_in->bEndpointAddress;
    dev->info.bulk_out = bulk_out->bEndpointAddress;
    dev->info.capabilities = ESP_SCREEN_CAP_RAW_IO | ESP_SCREEN_CAP_UART_CONFIG |
                             ESP_SCREEN_CAP_PROTOCOL;
    dev->config.baudrate = SCREEN_LINK_BAUDRATE;
    dev->config.read_timeout_ms = 100;
    dev->config.write_timeout_ms = 1000;

    usb_set_intfdata(interface, dev);
    ret = usb_register_dev(interface, &esp_screen_class);
    if (ret) {
        usb_set_intfdata(interface, NULL);
        kref_put(&dev->refs, esp_screen_delete);
        return ret;
    }
    dev_info(&interface->dev,
             "CP210x registrado; minor=%d, UART 8N1 configurable\n",
             interface->minor);
    return 0;
}

static void esp_screen_disconnect(struct usb_interface *interface)
{
    struct esp_screen_device *dev = usb_get_intfdata(interface);

    /* Remove the minor first: USB core excludes new opens before we free state. */
    usb_deregister_dev(interface, &esp_screen_class);
    mutex_lock(&esp_screen_lock);
    mutex_lock(&dev->io_lock);
    usb_set_intfdata(interface, NULL);
    dev->disconnected = true;
    dev->uart_ready = false;
    mutex_unlock(&dev->io_lock);
    mutex_unlock(&esp_screen_lock);
    /* Existing file descriptors keep their own reference until release(). */
    kref_put(&dev->refs, esp_screen_delete);
    dev_info(&interface->dev, "CP210x desconectado\n");
}

static const struct usb_device_id esp_screen_ids[] = {
    { USB_DEVICE(ESP_SCREEN_USB_VENDOR, ESP_SCREEN_USB_PRODUCT) },
    { }
};
MODULE_DEVICE_TABLE(usb, esp_screen_ids);

static struct usb_driver esp_screen_driver = {
    .name = "esp_screen",
    .probe = esp_screen_probe,
    .disconnect = esp_screen_disconnect,
    .id_table = esp_screen_ids,
};
module_usb_driver(esp_screen_driver);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Proyecto 2: transporte USB-UART propio para pantalla ESP32 via CP210x");
