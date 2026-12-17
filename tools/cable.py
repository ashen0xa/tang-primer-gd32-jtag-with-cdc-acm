#!/usr/bin/env python3
"""Inspect a single probe or explicitly request a new USB personality. No flash writes."""

import argparse
import time
import sys

IDS = {"dirty": (0x1209, 0xC0CA), "anlogic": (0x0547, 0x1002),
       "dfu": (0x1209, 0xDB42)}
PRODUCTS = {"dirty": "DirtyJTAG + UART", "anlogic": "USB-JTAG-Cable"}
ENDPOINTS = {"dirty": {1, 0x82}, "anlogic": {6, 8, 0x82}}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("action", nargs="?", default="status",
                        choices=["status", "dirty", "anlogic", "dfu", "legacy-dfu"])
    parser.add_argument("--serial", help="select one device by USB serial")
    opts = parser.parse_args()
    import usb.core
    import usb.util

    targets = []
    for d in usb.core.find(find_all=True):
        for name, pair in IDS.items():
            if pair == (d.idVendor, d.idProduct):
                if not opts.serial or opts.serial == d.serial_number:
                    targets.append((name, d))
    if len(targets) != 1:
        sys.exit(f"Found {len(targets)} matching devices. Connect one or use --serial.")
    mode, dev = targets[0]
    path = dev.bus, dev.port_numbers
    print(f"{mode} {dev.idVendor:04x}:{dev.idProduct:04x}, "
          f"{dev.product}, serial {dev.serial_number}, USB path {path}")
    if opts.action in ("status", mode):
        return
    if mode == "dfu":
        sys.exit("Already in dapboot. Reconnect to boot the installed application.")
    cfg = dev.get_active_configuration()
    intf = cfg[(0, 0)]
    eps = {e.bEndpointAddress for e in intf if e.bmAttributes & 3 == 2 and e.wMaxPacketSize == 64}
    if intf.bInterfaceClass != 255 or eps != ENDPOINTS[mode]:
        sys.exit("Unexpected cable interface. Refusing reset.")
    legacy = opts.action == "legacy-dfu"
    if legacy and mode != "anlogic":
        sys.exit("legacy-dfu requires an Anlogic cable.")
    if not legacy and (dev.manufacturer != "Tang Primer" or dev.product != PRODUCTS[mode]):
        sys.exit("This is not the dual-mode build. Use legacy-dfu only on a known compatible board.")
    dest = "dfu" if legacy else opts.action
    if not path[1]:
        sys.exit("Cannot track the USB port across reset with this libusb backend.")
    usb.util.claim_interface(dev, 0)
    try:
        if legacy:
            if dev.write(8, b"\x5a\xa5", timeout=1000) != 2:
                sys.exit("Short bulk write")
        else:
            selector = {"dirty": 0, "anlogic": 1, "dfu": 2}[dest]
            dev.ctrl_transfer(0x41, 0x52, selector, 0, b"", timeout=1000)
    except usb.core.USBError as error:
        # A reset can race the return from the transfer. Verify the new device.
        print(f"{error}. Checking for reconnect.", file=sys.stderr)
    finally:
        usb.util.dispose_resources(dev)
    vid, pid = IDS[dest]
    for _ in range(60):
        time.sleep(0.1)
        for item in usb.core.find(find_all=True, idVendor=vid, idProduct=pid):
            if (item.bus, item.port_numbers) == path:
                print(f"Re-enumerated as {dest} {vid:04x}:{pid:04x} on the same port.")
                return
    sys.exit("Expected USB personality did not appear. Check lsusb and USER.")


if __name__ == "__main__":
    main()
