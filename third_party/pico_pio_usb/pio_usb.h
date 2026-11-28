
#pragma once

#include "pio_usb_configuration.h"
#include "usb_definitions.h"

#ifdef __cplusplus
 extern "C" {
#endif

// Host functions
usb_device_t *pio_usb_host_init(const pio_usb_configuration_t *c);
int pio_usb_host_add_port(uint8_t pin_dp, PIO_USB_PINOUT pinout);
void pio_usb_host_task(void);
uint32_t pio_usb_host_get_frame_number(void);
// NESmite: polls the device's interrupt IN endpoints every interval frames (1 ms), rather than at
// their bInterval
void pio_usb_host_set_poll_interval(uint8_t device_address, uint8_t interval);

// NESmite: call this every 1 ms (no alarm pool)
void pio_usb_host_frame(void);

// Device functions
usb_device_t *pio_usb_device_init(const pio_usb_configuration_t *c,
                                  const usb_descriptor_buffers_t *buffers);
void pio_usb_device_task(void);

#ifdef __cplusplus
 }
#endif
