/* SPDX-License-Identifier: MIT */
#define _GNU_SOURCE
#include "ntintegration.h"

#include <libusb.h>
int nti_usb_count(void){libusb_context *c=NULL;int r=libusb_init(&c);if(r<0)return r;libusb_device **l=NULL;ssize_t n=libusb_get_device_list(c,&l);if(n>=0)libusb_free_device_list(l,1);libusb_exit(c);return (int)n;}
