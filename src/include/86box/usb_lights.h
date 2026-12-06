/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          Definitions for the USB port lights: which shown ports a
 *          device's traffic passes through. usb.c lights them.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#ifndef EMU_USB_LIGHTS_H
#define EMU_USB_LIGHTS_H

#ifdef __cplusplus
extern "C" {
#endif

/* The ports a device's traffic passes, as a real hub's port lights for
   whatever goes through it: the device's own port, then the port of each
   hub above it up to the root port. shown[k] is the device in port k of
   n. Puts at most max port numbers in path and answers how many. */
extern int usb_lights_path(const usb_dev_t *const *shown, int n, const usb_dev_t *dev, int *path, int max);

#ifdef __cplusplus
}
#endif

#endif
