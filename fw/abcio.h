#ifndef ABCIO_H

#include <stddef.h>
#include <stdint.h>

struct abc_dev {
    uint8_t *out_buf;
    size_t out_cnt;

    const uint8_t *inp_buf;
    size_t inp_cnt;

    uint16_t callback_mask;

    uint8_t status_first_out_mask;
    uint8_t status_first_inp_mask;

    uint8_t out_data[6];	/* [1] is devsel, all 8 bits */
    union {
	uint8_t inp_data[2];
	uint16_t inp_data_w;
    };

    void (*callback_out)(struct abc_dev *, uint8_t addr, uint8_t data);
    void (*callback_inp)(struct abc_dev *, uint8_t addr);
};

extern struct abc_dev *abc_device[64];

#endif /* ABCIO_H */
