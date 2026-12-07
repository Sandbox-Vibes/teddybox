#pragma once
#define GPIO_INTR_POSEDGE 1
static inline int gpio_set_intr_type(int p, int t) { (void)p; (void)t; return 0; }
static inline int gpio_isr_handler_add(int p, void (*f)(void *), void *a) { (void)p; (void)f; (void)a; return 0; }
