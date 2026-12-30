#pragma once
/* GPIO_NUM_x as numbers: board_def.h only names pins */
typedef int gpio_num_t;
#define GPIO_NUM_NC (-1)
enum
{
    GPIO_NUM_1 = 1, GPIO_NUM_2, GPIO_NUM_3, GPIO_NUM_4, GPIO_NUM_5, GPIO_NUM_6, GPIO_NUM_7, GPIO_NUM_8, GPIO_NUM_9,
    GPIO_NUM_33 = 33, GPIO_NUM_34, GPIO_NUM_35, GPIO_NUM_36, GPIO_NUM_37, GPIO_NUM_38
};
