// SPDX-License-Identifier: MIT
#include "usb.h"
#include <libopencm3/usb/cdc.h>

#define DEVICE(vid, pid, cl, sub, proto)                                                           \
    {.bLength = USB_DT_DEVICE_SIZE,                                                                \
     .bDescriptorType = USB_DT_DEVICE,                                                             \
     .bcdUSB = 0x0200,                                                                             \
     .bDeviceClass = cl,                                                                           \
     .bDeviceSubClass = sub,                                                                       \
     .bDeviceProtocol = proto,                                                                     \
     .bMaxPacketSize0 = 64,                                                                        \
     .idVendor = vid,                                                                              \
     .idProduct = pid,                                                                             \
     .bcdDevice = 0x0100,                                                                          \
     .iManufacturer = 1,                                                                           \
     .iProduct = 2,                                                                                \
     .iSerialNumber = 3,                                                                           \
     .bNumConfigurations = 1}
const struct usb_device_descriptor devices[2] = {
    [DIRTY] = DEVICE(0x1209, 0xc0ca, 0xef, 2, 1),
    [ANLOGIC] = DEVICE(0x0547, 0x1002, 0, 0, 0),
};

#define ENDPOINT(addr, kind, size, interval)                                                       \
    {.bLength = USB_DT_ENDPOINT_SIZE,                                                              \
     .bDescriptorType = USB_DT_ENDPOINT,                                                           \
     .bEndpointAddress = addr,                                                                     \
     .bmAttributes = kind,                                                                         \
     .wMaxPacketSize = size,                                                                       \
     .bInterval = interval}
#define BULK(addr) ENDPOINT(addr, USB_ENDPOINT_ATTR_BULK, 64, 0)
static const struct usb_endpoint_descriptor dirty_eps[] = {BULK(DIRTY_OUT), BULK(JTAG_IN)};
static const struct usb_endpoint_descriptor legacy_eps[] = {BULK(JTAG_IN), BULK(ANLOGIC_OUT),
                                                            BULK(ANLOGIC_CONFIG)};
static const struct usb_endpoint_descriptor notify_eps[] = {
    ENDPOINT(NOTIFY_IN, USB_ENDPOINT_ATTR_INTERRUPT, 16, 16)};
static const struct usb_endpoint_descriptor data_eps[] = {BULK(UART_OUT), BULK(UART_IN)};

static const struct usb_iface_assoc_descriptor association = {
    .bLength = USB_DT_INTERFACE_ASSOCIATION_SIZE,
    .bDescriptorType = USB_DT_INTERFACE_ASSOCIATION,
    .bFirstInterface = CONTROL_IF,
    .bInterfaceCount = 2,
    .bFunctionClass = USB_CLASS_CDC,
    .bFunctionSubClass = USB_CDC_SUBCLASS_ACM,
    .bFunctionProtocol = USB_CDC_PROTOCOL_AT};
static const struct {
    struct usb_cdc_header_descriptor header;
    struct usb_cdc_call_management_descriptor call;
    struct usb_cdc_acm_descriptor acm;
    struct usb_cdc_union_descriptor link;
} functions = {
    .header = {5, CS_INTERFACE, USB_CDC_TYPE_HEADER, 0x0110},
    .call = {5, CS_INTERFACE, USB_CDC_TYPE_CALL_MANAGEMENT, 0, DATA_IF},
    .acm = {4, CS_INTERFACE, USB_CDC_TYPE_ACM, 2},
    .link = {5, CS_INTERFACE, USB_CDC_TYPE_UNION, CONTROL_IF, DATA_IF},
};

#define INTERFACE(index, cl, eps)                                                                  \
    .bLength = USB_DT_INTERFACE_SIZE, .bDescriptorType = USB_DT_INTERFACE,                         \
    .bInterfaceNumber = index, .bInterfaceClass = cl,                                              \
    .bNumEndpoints = sizeof(eps) / sizeof((eps)[0]), .endpoint = eps
static const struct usb_interface_descriptor dirty = {INTERFACE(0, USB_CLASS_VENDOR, dirty_eps)};
static const struct usb_interface_descriptor legacy = {INTERFACE(0, USB_CLASS_VENDOR, legacy_eps)};
static const struct usb_interface_descriptor control = {
    INTERFACE(CONTROL_IF, USB_CLASS_CDC, notify_eps), .bInterfaceSubClass = USB_CDC_SUBCLASS_ACM,
    .bInterfaceProtocol = USB_CDC_PROTOCOL_AT, .extra = &functions, .extralen = sizeof functions};
static const struct usb_interface_descriptor data = {INTERFACE(DATA_IF, USB_CLASS_DATA, data_eps)};
static const struct usb_interface composite[] = {
    {.num_altsetting = 1, .altsetting = &dirty},
    {.num_altsetting = 1, .altsetting = &control, .iface_assoc = &association},
    {.num_altsetting = 1, .altsetting = &data}};
static const struct usb_interface single[] = {{.num_altsetting = 1, .altsetting = &legacy}};
#define CONFIG(list)                                                                               \
    {.bLength = USB_DT_CONFIGURATION_SIZE,                                                         \
     .bDescriptorType = USB_DT_CONFIGURATION,                                                      \
     .bNumInterfaces = sizeof(list) / sizeof((list)[0]),                                           \
     .bConfigurationValue = 1,                                                                     \
     .bmAttributes = USB_CONFIG_ATTR_DEFAULT,                                                      \
     .bMaxPower = 250,                                                                             \
     .interface = list}
const struct usb_config_descriptor configs[2] = {[DIRTY] = CONFIG(composite),
                                                 [ANLOGIC] = CONFIG(single)};
