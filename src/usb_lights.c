/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          USB port lights: which shown ports a device's traffic passes
 *          through, so usb.c lights the device's port and each hub port
 *          above it.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <stdint.h>
#include <stddef.h>
#include <86box/usb_dev.h>
#include <86box/usb_lights.h>

int
usb_lights_path(const usb_dev_t *const *shown, int n, const usb_dev_t *dev, int *path, int max)
{
    int lit = 0;

    for (; (dev != NULL) && (lit < max); dev = dev->parent) {
        for (int k = 0; k < n; k++) {
            if (shown[k] == dev) {
                path[lit++] = k;
                break;
            }
        }
    }

    return lit;
}
