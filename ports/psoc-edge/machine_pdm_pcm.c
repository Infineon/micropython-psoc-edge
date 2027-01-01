/*
 * This file is part of the MicroPython project, http://micropython.org/
 *
 * The MIT License (MIT)
 *
 * Copyright (c) 2026 Infineon Technologies AG
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in
 * all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
 * THE SOFTWARE.
 */

#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "cy_pdl.h"
#include "cybsp.h"

#include "clk.h"
#include "sys_int.h"

#include "extmod/vfs.h"
#include "py/mperrno.h"
#include "py/stream.h"
#include "py/runtime.h"


#define pdm_pcm_assert_raise_val(msg, ret)   if (ret != CY_PDM_PCM_SUCCESS) { \
        mp_raise_msg_varg(&mp_type_ValueError, MP_ERROR_TEXT(msg), ret); \
}

/* -------------------------------- Rx FIFO Ping-Pong Buffer -------------------------------- */

/**
 * Number of FIFO frames that will be stored
 * in each half of the ping-pong buffer.
 */
#define NUM_OF_RX_HW_FIFO_FRAMES_IN_RX_BUFFER         16
#define NUM_OF_RX_HW_FIFO_FRAMES_IN_HALF_RX_BUFFER    (NUM_OF_RX_HW_FIFO_FRAMES_IN_RX_BUFFER / 2)

/**
 * The PDM PCM peripheral has hardware FIFO capable
 * of up to 64 samples.
 * The IRQ trigger level is set to half of the FIFO size.
 * That way we can process the samples when the FIFO is
 * half full, ensuring that we read the samples before the
 * FIFO is full and we lose data.
 * Each half size FIFO read will compose a frame that will
 * be added to the ping-pong buffer.
 * As each sample is considered to be 8 bytes,
 * a frame match the actual size of the hardware FIFO for
 * a mono channel, or 2 halves FIFO for stereo.
 */
#define MAX_SAMPLES_RX_HW_FIFO                 64
#define NUM_OF_SAMPLES_IN_RX_HW_FIFO_FRAME     32
#define NUM_OF_WORDS_IN_RX_HW_FIFO_FRAME       (NUM_OF_SAMPLES_IN_RX_HW_FIFO_FRAME * 2)
#define RX_HW_FIFO_IRQ_TRIGGER_LEVEL           (NUM_OF_SAMPLES_IN_RX_HW_FIFO_FRAME)

/**
 * A ping-pong buffer implementation will store the samples read
 * from the PDM PCM hardware FIFO.
 *
 * Each sample will contain up to 8 bytes of data, being able
 * to store up to 32-bit stereo samples.
 * As the buffer is a uint32_t array, each sample will take
 * 2 positions in the buffer.
 * In case of mono audio, the odd positions will be empty.
 *
 * The buffer is split into two halves.
 * The active half will be the one used in the IRQ handler to
 * store the incoming samples from the FIFO.
 * The processing half will be used to copy the samples
 * into the ring buffer.
 *
 * The ring buffer will be used to transfer the data stream
 * into the application provided buffer.
 */
#define SIZEOF_RX_BUFFER_IN_SAMPLES            (NUM_OF_RX_HW_FIFO_FRAMES_IN_RX_BUFFER * NUM_OF_SAMPLES_IN_RX_HW_FIFO_FRAME)
#define SIZEOF_RX_BUFFER_IN_WORDS              (SIZEOF_RX_BUFFER_IN_SAMPLES * 2)
#define SIZEOF_HALF_RX_BUFFER_IN_SAMPLES       (SIZEOF_RX_BUFFER_IN_SAMPLES / 2)
#define SIZEOF_HALF_RX_BUFFER_IN_WORDS         (SIZEOF_HALF_RX_BUFFER_IN_SAMPLES * 2)

#define SIZEOF_PDM_PCM_SAMPLE_IN_BYTES          8

typedef struct _pcm_pdm_rx_fifo_ping_pong_buffer_t {
    uint32_t rx_fifo_buffer[SIZEOF_RX_BUFFER_IN_WORDS];
    uint32_t *active_half_rx_fifo_buf_ptr;
    uint32_t *processing_half_rx_fifo_buf_ptr;
    volatile uint8_t rx_hw_fifo_frame_count;
} pcm_pdm_rx_fifo_ping_pong_buffer_t;

static void pdm_pcm_rx_buffer_init(pcm_pdm_rx_fifo_ping_pong_buffer_t *self) {
    memset(self->rx_fifo_buffer, 0, sizeof(self->rx_fifo_buffer));
    self->active_half_rx_fifo_buf_ptr = self->rx_fifo_buffer;
    self->processing_half_rx_fifo_buf_ptr = &self->rx_fifo_buffer[SIZEOF_HALF_RX_BUFFER_IN_WORDS];
    self->rx_hw_fifo_frame_count = 0;
}

static inline bool pdm_pcm_rx_buffer_is_half_full(pcm_pdm_rx_fifo_ping_pong_buffer_t *self) {
    return self->rx_hw_fifo_frame_count == 0;
}

static void _pdm_pcm_rx_buffer_update_hw_fifo_frame_counter(pcm_pdm_rx_fifo_ping_pong_buffer_t *self) {
    self->rx_hw_fifo_frame_count++;
    if (self->rx_hw_fifo_frame_count == NUM_OF_RX_HW_FIFO_FRAMES_IN_HALF_RX_BUFFER) {
        self->rx_hw_fifo_frame_count = 0;
    }
}

static void _pdm_pcm_rx_buffer_swap_halves(pcm_pdm_rx_fifo_ping_pong_buffer_t *self) {
    if (pdm_pcm_rx_buffer_is_half_full(self)) {
        uint32_t *temp = self->active_half_rx_fifo_buf_ptr;
        self->active_half_rx_fifo_buf_ptr = self->processing_half_rx_fifo_buf_ptr;
        self->processing_half_rx_fifo_buf_ptr = temp;
    }
}

static inline uint32_t *pdm_pcm_rx_buffer_get_next_frame_to_fill(pcm_pdm_rx_fifo_ping_pong_buffer_t *self) {
    uint32_t *next_writable_frame_segment = &self->active_half_rx_fifo_buf_ptr[NUM_OF_WORDS_IN_RX_HW_FIFO_FRAME * self->rx_hw_fifo_frame_count];
    _pdm_pcm_rx_buffer_update_hw_fifo_frame_counter(self);
    _pdm_pcm_rx_buffer_swap_halves(self);
    return next_writable_frame_segment;
}

/* -------------------------------- Sample Rates -------------------------------- */

/**
 * The sample rate is the PDM clock (1.536 MHz, see pdm_pcm_block_init())
 * divided by the CIC, FIR0 and FIR1 decimations of each channel. As the PDM
 * clock is the same for all the rates, each channel can use a different one.
 *
 * Each CIC decimation halving lowers the level by 30 dB (5th order).
 * It is compensated with the FIR0 scale when FIR0 is used, keeping the full
 * gain range. Otherwise, with the FIR1 scale, which lowers the maximum gain.
 */

typedef struct _pdm_pcm_rate_config_t {
    uint32_t sample_rate;
    cy_en_pdm_pcm_ch_cic_decimcode_t cic_decim_code;
    cy_en_pdm_pcm_ch_fir0_decimcode_t fir0_decim_code;
    bool fir0_enable;
    uint8_t fir0_scale;
    cy_en_pdm_pcm_ch_fir1_decimcode_t fir1_decim_code;
    int8_t fir1_scale_offset;
} pdm_pcm_rate_config_t;

static const pdm_pcm_rate_config_t pdm_pcm_rate_configs[] = {
    { SAMPLE_RATE_8000,  CY_PDM_PCM_CHAN_CIC_DECIM_32, CY_PDM_PCM_CHAN_FIR0_DECIM_3, true,  14, CY_PDM_PCM_CHAN_FIR1_DECIM_2, 0 },
    { SAMPLE_RATE_16000, CY_PDM_PCM_CHAN_CIC_DECIM_16, CY_PDM_PCM_CHAN_FIR0_DECIM_3, true,  9,  CY_PDM_PCM_CHAN_FIR1_DECIM_2, 0 },
    { SAMPLE_RATE_32000, CY_PDM_PCM_CHAN_CIC_DECIM_8,  CY_PDM_PCM_CHAN_FIR0_DECIM_3, true,  4,  CY_PDM_PCM_CHAN_FIR1_DECIM_2, 0 },
    { SAMPLE_RATE_48000, CY_PDM_PCM_CHAN_CIC_DECIM_16, CY_PDM_PCM_CHAN_FIR0_DECIM_1, false, 0,  CY_PDM_PCM_CHAN_FIR1_DECIM_2, -5 },
};

static const pdm_pcm_rate_config_t *pdm_pcm_rate_config_get(uint32_t sample_rate) {
    for (uint8_t i = 0; i < MP_ARRAY_SIZE(pdm_pcm_rate_configs); i++) {
        if (pdm_pcm_rate_configs[i].sample_rate == sample_rate) {
            return &pdm_pcm_rate_configs[i];
        }
    }
    return NULL;
}

/**
 * FIR0 lowpass for its decimation by 3 (8, 16 and 32 kHz rates). It passes up
 * to 1/12 of its input rate (the final band) and attenuates at least 68 dB from
 * 1/4 of it (the band aliased by the decimation). The coefficients are shared
 * by all the channels.
 * It is a 30 taps symmetric filter (Kaiser window, beta 7). The hardware takes
 * taps 0 to 15 and mirrors taps 13 to 0, so tap 15 equals tap 14. The sum of
 * the taps is 2^14, unity gain with a FIR0 scale of 14.
 */
static const cy_stc_pdm_pcm_fir_coeff_t pdm_pcm_fir0_coeffs[8] = {
    { 1, 8 }, { 10, -19 }, { -69, -57 }, { 91, 275 },
    { 202, -293 }, { -842, -615 }, { 947, 3359 }, { 5194, 5194 },
};

/* -------------------------------- PDM Block -------------------------------- */

typedef struct _pdm_pcm_block_obj_t {
    uint8_t id;
    PDM_Type *periph;
    en_clk_dst_t clk;
    uint8_t mmio_peri_nr;
    uint8_t mmio_group_nr;
    uint8_t mmio_slave_nr;
    uint8_t owner_count;
} pdm_pcm_block_obj_t;

/**
 * For the current PSE8x family there is only one PDM block.
 */
#define PDM_PCM_NUM_BLOCKS (1)
static pdm_pcm_block_obj_t pdm_pcm_block_obj[PDM_PCM_NUM_BLOCKS] = { { 0, PDM0, PCLK_PDM0_CLK_IF_SRSS, CY_MMIO_PDM0_PERI_NR, CY_MMIO_PDM0_GROUP_NR, CY_MMIO_PDM0_SLAVE_NR, 0 } };

/**
 * The clock divider object is allocated on the GC heap. As the block
 * objects are not, it is kept in a root pointer to not be collected.
 */
MP_REGISTER_ROOT_POINTER(struct _pclk_div_obj_t *machine_pdm_pcm_pclk_div[PDM_PCM_NUM_BLOCKS]);

static void pdm_pcm_block_clk_init(pdm_pcm_block_obj_t *block) {
    pclk_div_slave_init(block->clk, block->mmio_peri_nr, block->mmio_group_nr, block->mmio_slave_nr);

    uint32_t clock_freq = pclk_div_get_input_freq(block->clk);
    if (clock_freq == 0) {
        mp_raise_msg_varg(&mp_type_ValueError, MP_ERROR_TEXT("failed to get clock frequency for PDM PCM(%u)"), block->id);
    }

    /**
     * The master clock is set to 12.288 MHz.
     * This value is chosen because from it the provided
     * sampling rates can be derived using the available dividers.
     */
    #define PDM_PCM_MASTER_CLOCK_FREQ 12288000
    /**
     * DPLL output is slightly off from the ideal (e.g. 49151999 vs 49152000 Hz),
     * so plain integer division would truncate to the wrong quotient.
     * Rounding compensates for this.
     */
    #define DIV_ROUND(x, d)    (((x) + (d) / 2) / (d))
    uint32_t divider = DIV_ROUND(clock_freq, PDM_PCM_MASTER_CLOCK_FREQ) - 1;

    MP_STATE_PORT(machine_pdm_pcm_pclk_div[block->id]) = pclk_div_init(block->clk, divider, 0);
    if (MP_STATE_PORT(machine_pdm_pcm_pclk_div[block->id]) == NULL) {
        mp_raise_msg_varg(&mp_type_ValueError, MP_ERROR_TEXT("failed to initialize clock divider for PDM PCM(%u)"), block->id);
    }
#undef PDM_PCM_MASTER_CLOCK_FREQ
#undef DIV_ROUND
}

static void pdm_pcm_block_clk_deinit(pdm_pcm_block_obj_t *block) {
    pclk_div_deinit(MP_STATE_PORT(machine_pdm_pcm_pclk_div[block->id]));
    MP_STATE_PORT(machine_pdm_pcm_pclk_div[block->id]) = NULL;
    pclk_div_slave_deinit(block->mmio_peri_nr, block->mmio_group_nr, block->mmio_slave_nr);
}

static void pdm_pcm_block_init(pdm_pcm_block_obj_t *block) {
    /* Only initialize if not already owned */
    if (block->owner_count > 0) {
        block->owner_count++;
        return;
    }

    /* -- Clock configuration -- */
    pdm_pcm_block_clk_init(block);

    /**
     * Additionally the PDM peripheral clock divider is
     * set to 7, which will divide the master clock by 8.
     * This will result in a PDM clock of 1.536 MHz.
     * And that supports the following sample rates:
     * - 8 kHz: 1.536 MHz / 192
     * - 16 kHz: 1.536 MHz / 96
     * - 32 kHz: 1.536 MHz / 48
     * - 48 kHz: 1.536 MHz / 32
     *
     * The dividing factor will be then set by the
     * CIC, FIR0 and FIR1 decimation factors.
     */
    #define PDM_PCK_BLOCK_DIVIDER (7)

    /**
     * The data routing is set per channel when it is initialized.
     * See pdm_pcm_channel_route().
     */
    cy_stc_pdm_pcm_config_v2_t pdm_pcm_block_conf = {
        .clkDiv = PDM_PCK_BLOCK_DIVIDER,
        .clksel = CY_PDM_PCM_SEL_SRSS_CLOCK,
        .halverate = CY_PDM_PCM_RATE_FULL,
        .route = 0,
        .fir0_coeff_user_value = true,
        .fir1_coeff_user_value = false,
    };
    memcpy(pdm_pcm_block_conf.fir0_coeff, pdm_pcm_fir0_coeffs, sizeof(pdm_pcm_fir0_coeffs));

    cy_en_pdm_pcm_status_t ret = Cy_PDM_PCM_Init(block->periph, &pdm_pcm_block_conf);
    pdm_pcm_assert_raise_val("PDM PCM initialization failed with code: %d \r\n", ret);
#undef PDM_PCK_BLOCK_DIVIDER
    block->owner_count++;
}

static inline void pdm_pcm_block_deinit(pdm_pcm_block_obj_t *block) {
    block->owner_count--;
    if (block->owner_count > 0) {
        return;
    }
    Cy_PDM_PCM_DeInit(block->periph);
    pdm_pcm_block_clk_deinit(block);
}

/* -------------------------------- PDM Channel -------------------------------- */

#define MICROPY_PY_MACHINE_FOR_ALL_PDM_PCM(DO) \
    DO(0) \
    DO(1) \
    DO(2) \
    DO(3) \
    DO(4) \
    DO(5)

#define MICROPY_PY_MACHINE_PDM_PCM_NUM_ENTRIES 6

/**
 * At 48 kHz, the FIFO is full 0.67 ms after the interrupt is triggered.
 * A priority above the lowest one (used by most of the drivers) keeps it
 * from overflowing while other interrupts are serviced.
 */
#define PDM_PCM_IRQ_PRIORITY (SYS_INT_IRQ_LOWEST_PRIORITY - 1)

typedef struct _pdm_pcm_channel_obj_t {
    pdm_pcm_block_obj_t *block;
    uint8_t id;
    sys_int_cfg_t irq;
    mp_obj_t parent;
    bool initialized;
} pdm_pcm_channel_obj_t;

/* Forward declaration */
static void pdm_pcm_channel_irq_handler(uint8_t pdm_pcm_channel);

#define DEFINE_PDM_PCM_CHANNEL_IRQ_HANDLER(pdm_pcm_channel) \
    void PDM_PCM##pdm_pcm_channel##_Channel_IRQ_Handler(void) { \
        pdm_pcm_channel_irq_handler(pdm_pcm_channel); \
    }

MICROPY_PY_MACHINE_FOR_ALL_PDM_PCM(DEFINE_PDM_PCM_CHANNEL_IRQ_HANDLER)

#define MAP_PDM_PCM_CONFIG(pdm_pcm_channel) \
    [pdm_pcm_channel] = { \
        &pdm_pcm_block_obj[0], \
        pdm_pcm_channel, \
        { \
            pdm_0_interrupts_##pdm_pcm_channel##_IRQn, \
            PDM_PCM_IRQ_PRIORITY, \
            PDM_PCM##pdm_pcm_channel##_Channel_IRQ_Handler \
        }, \
        NULL, \
    },

static pdm_pcm_channel_obj_t pdm_pcm_channel_obj[MICROPY_PY_MACHINE_PDM_PCM_NUM_ENTRIES] = {
    MICROPY_PY_MACHINE_FOR_ALL_PDM_PCM(MAP_PDM_PCM_CONFIG)
};

static pdm_pcm_channel_obj_t *pdm_pcm_channel_alloc(uint8_t channel_id, mp_obj_t parent) {
    if (pdm_pcm_channel_obj[channel_id].parent != NULL) {
        mp_raise_msg_varg(&mp_type_ValueError, MP_ERROR_TEXT("PDM0 channel %u is already in use by another instance."), channel_id);
    }
    pdm_pcm_channel_obj[channel_id].parent = parent;
    return &pdm_pcm_channel_obj[channel_id];
}

static void pdm_pcm_channel_free(pdm_pcm_channel_obj_t *chan_obj) {
    chan_obj->parent = NULL;
}

/**
 * Each PDM receiver has a 1-bit data select field. When set, the receiver
 * samples the data input of its pair channel (id ^ 1) instead of its own.
 * This is how the second channel of a stereo pair reads the shared data line.
 * The PDL only sets the whole register for all channels on the block init.
 */
static void pdm_pcm_channel_route(pdm_pcm_channel_obj_t *chan_obj, bool use_pair_channel_data) {
    uint32_t data_sel_mask = _VAL2FLD(PDM_ROUTE_CTL_DATA_SEL, 1UL << chan_obj->id);
    if (use_pair_channel_data) {
        PDM_PCM_ROUTE_CTL(chan_obj->block->periph) |= data_sel_mask;
    } else {
        PDM_PCM_ROUTE_CTL(chan_obj->block->periph) &= ~data_sel_mask;
    }
}

static void pdm_pcm_channel_init(pdm_pcm_channel_obj_t *chan_obj, const pdm_pcm_rate_config_t *rate, pdm_pcm_word_length_t word_length, bool second_channel) {

    pdm_pcm_block_init(chan_obj->block);
    chan_obj->initialized = true;

    Cy_PDM_PCM_Channel_Enable(chan_obj->block->periph, chan_obj->id);

    /**
     * Configuration notes:
     * - For stereo channels, the second channel should
     *   set a sample delay. See more in the
     *   PSOC™ Edge E8x2, E8x3, E8x5, E8x6 architecture reference manual Rev. *A
     *   Section 29.3.3, page 773.
     * - The FIR1 scale is the gain, set by pdm_pcm_set_gain().
     */
    cy_stc_pdm_pcm_channel_config_t channel_config = {
        .sampledelay = (second_channel) ? 5: 1,
        .wordSize = (word_length == BITS_16) ? CY_PDM_PCM_WSIZE_16_BIT : CY_PDM_PCM_WSIZE_32_BIT,
        .signExtension = true,
        .rxFifoTriggerLevel = RX_HW_FIFO_IRQ_TRIGGER_LEVEL - 1,
        .fir0_enable = rate->fir0_enable,
        .cic_decim_code = rate->cic_decim_code,
        .fir0_decim_code = rate->fir0_decim_code,
        .fir0_scale = rate->fir0_scale,
        .fir1_decim_code = rate->fir1_decim_code,
        .fir1_scale = CY_PDM_PCM_CH_FIR1_SCALE_DEFAULT,
        .dc_block_disable = false,
        .dc_block_code = CY_PDM_PCM_CHAN_DCBLOCK_CODE_16,
    };

    cy_en_pdm_pcm_status_t ret = Cy_PDM_PCM_Channel_Init(chan_obj->block->periph, &channel_config, chan_obj->id);
    pdm_pcm_assert_raise_val("PDM PCM channel initialization failed with code: %d \r\n", ret);

    pdm_pcm_channel_route(chan_obj, second_channel);
}

static void pdm_pcm_channel_deinit(pdm_pcm_channel_obj_t *chan_obj) {
    if (!chan_obj->initialized) {
        return;
    }
    Cy_PDM_PCM_DeActivate_Channel(chan_obj->block->periph, chan_obj->id);
    pdm_pcm_channel_route(chan_obj, false);
    Cy_PDM_PCM_Channel_DeInit(chan_obj->block->periph, chan_obj->id);
    Cy_PDM_PCM_Channel_Disable(chan_obj->block->periph, chan_obj->id);
    chan_obj->initialized = false;
    pdm_pcm_block_deinit(chan_obj->block);
}

static void pdm_pcm_channel_irq_init(pdm_pcm_channel_obj_t *chan_obj) {
    Cy_PDM_PCM_Channel_ClearInterrupt(chan_obj->block->periph, chan_obj->id, CY_PDM_PCM_INTR_MASK);
    Cy_PDM_PCM_Channel_SetInterruptMask(chan_obj->block->periph, chan_obj->id, CY_PDM_PCM_INTR_MASK);

    /* sys_int_deinit() resets the priority to the lowest one. */
    chan_obj->irq.priority = PDM_PCM_IRQ_PRIORITY;
    sys_int_init(&(chan_obj->irq));
}

static void pdm_pcm_channel_irq_deinit(pdm_pcm_channel_obj_t *chan_obj) {
    sys_int_deinit(&(chan_obj->irq));
    Cy_PDM_PCM_Channel_ClearInterrupt(chan_obj->block->periph, chan_obj->id, CY_PDM_PCM_INTR_MASK);
}

/* -------------------------------- PDM PCM Object -------------------------------- */

typedef struct _machine_pdm_pcm_obj_t {
    mp_obj_base_t base;
    uint8_t id;     // PDM channel. For stereo, the second channel is its pair (id ^ 1).
    mp_hal_pin_obj_t sck;
    mp_hal_pin_obj_t data;
    io_mode_t io_mode;
    format_t format;
    uint8_t bits;
    uint32_t sample_rate;
    float gain_db;
    pdm_pcm_channel_obj_t *channels[2];
    pdm_pcm_channel_obj_t *irq_channel;
    pcm_pdm_rx_fifo_ping_pong_buffer_t rx_buffer;
    ringbuf_t ring_buffer;
    mp_obj_t callback_for_non_blocking;
    non_blocking_descriptor_t non_blocking_descriptor;
    volatile uint8_t discard_rx_hw_fifo_frames;
} machine_pdm_pcm_obj_t;

static void pdm_pcm_read_half_rx_fifo_into_rx_buffer(machine_pdm_pcm_obj_t *self, uint32_t *rx_buf_next_frame_start_ptr) {
    for (uint32_t index = 0; index < RX_HW_FIFO_IRQ_TRIGGER_LEVEL; index++)
    {
        uint32_t data = (uint32_t)Cy_PDM_PCM_Channel_ReadFifo(self->channels[0]->block->periph, self->channels[0]->id);
        /**
         * The mono/stereo first channel uses the even indexes.
         */
        rx_buf_next_frame_start_ptr[index * 2] = data;
        if (self->format == STEREO) {
            data = Cy_PDM_PCM_Channel_ReadFifo(self->channels[1]->block->periph, self->channels[1]->id);
            /**
             * The stereo second channel uses the odd indexes.
             */
            rx_buf_next_frame_start_ptr[index * 2 + 1] = data;
        }
    }
}

static void pdm_pcm_discard_half_rx_fifo(machine_pdm_pcm_obj_t *self) {
    for (uint32_t index = 0; index < RX_HW_FIFO_IRQ_TRIGGER_LEVEL; index++) {
        (void)Cy_PDM_PCM_Channel_ReadFifo(self->channels[0]->block->periph, self->channels[0]->id);
        if (self->format == STEREO) {
            (void)Cy_PDM_PCM_Channel_ReadFifo(self->channels[1]->block->periph, self->channels[1]->id);
        }
    }
}

static void pdm_pcm_read_into_rx_buffer(machine_pdm_pcm_obj_t *self) {
    uint32_t *rx_buf_next_frame_start_ptr = pdm_pcm_rx_buffer_get_next_frame_to_fill(&self->rx_buffer);
    pdm_pcm_read_half_rx_fifo_into_rx_buffer(self, rx_buf_next_frame_start_ptr);
}

/* -------------------------------- Ring Buffer Transfer IRQ -------------------------------- */

#define PDM_PCM_RX_FRAME_SIZE_IN_BYTES     (8)
#define PDM_PCM_SIZEOF_NON_BLOCKING_COPY_IN_BYTES    (SIZEOF_HALF_RX_BUFFER_IN_SAMPLES * PDM_PCM_RX_FRAME_SIZE_IN_BYTES)

static const int8_t pdm_pcm_frame_map[4][PDM_PCM_RX_FRAME_SIZE_IN_BYTES] = {
    { 0,  1, -1, -1, -1, -1, -1, -1 },  // Mono, 16-bits
    { 0,  1,  2,  3, -1, -1, -1, -1 },  // Mono, 32-bits
    { 0,  1, -1, -1,  2,  3, -1, -1 },  // Stereo, 16-bits
    { 0,  1,  2,  3,  4,  5,  6,  7 },  // Stereo, 32-bits
};

int8_t get_frame_mapping_index(int8_t bits, format_t format) {
    if (format == MONO) {
        if (bits == 16) {
            return 0;
        } else if (bits == 32) {
            return 1;
        }
    } else { // STEREO
        if (bits == 16) {
            return 2;
        } else if (bits == 32) {
            return 3;
        }
    }
    return -1;
}

static void pdm_pcm_copy_rx_buffer_to_ringbuf(machine_pdm_pcm_obj_t *self) {
    uint8_t *rx_buf_sample_ptr = (uint8_t *)self->rx_buffer.processing_half_rx_fifo_buf_ptr;
    uint32_t num_bytes_needed_from_ringbuf = SIZEOF_HALF_RX_BUFFER_IN_SAMPLES * SIZEOF_PDM_PCM_SAMPLE_IN_BYTES;

    // when space exists, copy samples into ring buffer
    if (ringbuf_free(&self->ring_buffer) >= num_bytes_needed_from_ringbuf) {
        uint8_t f_index = get_frame_mapping_index(self->bits, self->format);
        uint32_t i = 0;
        while (i < num_bytes_needed_from_ringbuf) {
            for (uint8_t j = 0; j < SIZEOF_PDM_PCM_SAMPLE_IN_BYTES; j++) {
                int8_t r_to_a_mapping = pdm_pcm_frame_map[f_index][j];
                if (r_to_a_mapping != -1) {
                    ringbuf_put(&self->ring_buffer, rx_buf_sample_ptr[i]);
                } else { // r_a_mapping == -1
                    ringbuf_put(&self->ring_buffer, -1);
                }
                i++;
            }
        }
    }
}

static void pdm_pcm_channel_irq_handler(uint8_t pdm_pcm_channel) {
    machine_pdm_pcm_obj_t *pdm_pcm_obj = (machine_pdm_pcm_obj_t *)pdm_pcm_channel_obj[pdm_pcm_channel].parent;
    PDM_Type *periph = pdm_pcm_obj->irq_channel->block->periph;
    uint8_t irq_channel_id = pdm_pcm_obj->irq_channel->id;
    volatile uint32_t intr_status = Cy_PDM_PCM_Channel_GetInterruptStatusMasked(periph, irq_channel_id);
    if (CY_PDM_PCM_INTR_RX_TRIGGER & intr_status) {
        if (pdm_pcm_obj->discard_rx_hw_fifo_frames > 0) {
            pdm_pcm_discard_half_rx_fifo(pdm_pcm_obj);
            pdm_pcm_obj->discard_rx_hw_fifo_frames--;
        } else {
            pdm_pcm_read_into_rx_buffer(pdm_pcm_obj);
            if (pdm_pcm_rx_buffer_is_half_full(&pdm_pcm_obj->rx_buffer)) {
                pdm_pcm_copy_rx_buffer_to_ringbuf(pdm_pcm_obj);
                if ((pdm_pcm_obj->io_mode == NON_BLOCKING) && (pdm_pcm_obj->non_blocking_descriptor.copy_in_progress)) {
                    fill_appbuf_from_ringbuf_non_blocking(pdm_pcm_obj);
                }
            }
        }
        Cy_PDM_PCM_Channel_ClearInterrupt(periph, irq_channel_id, CY_PDM_PCM_INTR_RX_TRIGGER);
    }

    /* The error flags are cleared even without a trigger, or the interrupt would keep firing. */
    uint32_t intr_errors = intr_status & (CY_PDM_PCM_INTR_RX_FIR_OVERFLOW | CY_PDM_PCM_INTR_RX_OVERFLOW |
        CY_PDM_PCM_INTR_RX_IF_OVERFLOW | CY_PDM_PCM_INTR_RX_UNDERFLOW);
    if (intr_errors) {
        Cy_PDM_PCM_Channel_ClearInterrupt(periph, irq_channel_id, intr_errors);
    }
}

/* -------------------------------- Private Functions -------------------------------- */

#define PDM_PCM_NUM_PINS            (2)

#define PDM_PCM_DEFAULT_GAIN_DB     (23.0)
#define PDM_PCM_MIN_GAIN_DB         (-103.0)
#define PDM_PCM_MAX_GAIN_DB         (83.0)
#define PDM_PCM_GAIN_STEP_DB        (6.0)

// The rates compensating their level with the FIR1 scale have a lower maximum gain.
static float pdm_pcm_get_valid_gain_db(const pdm_pcm_rate_config_t *rate, float gain_db) {
    float max_gain_db = PDM_PCM_MAX_GAIN_DB + PDM_PCM_GAIN_STEP_DB * rate->fir1_scale_offset;
    if (gain_db < PDM_PCM_MIN_GAIN_DB) {
        return PDM_PCM_MIN_GAIN_DB;
    } else if (gain_db > max_gain_db) {
        return max_gain_db;
    } else {
        return gain_db;
    }
}

static cy_en_pdm_pcm_gain_sel_t pdm_pcm_gain_db_to_scale(const pdm_pcm_rate_config_t *rate, float gain_db) {
    /**
    * The gain scale goes from PDM_PCM_MIN_GAIN_DB to PDM_PCM_MAX_GAIN_DB in
    * steps of 6 dB. The db gains map to an enum in the range from 0 to
    * (PDM_PCM_MAX_GAIN_DB - PDM_PCM_MIN_GAIN_DB) / 6 dB, shifted by the
    * level compensation of the rate.
    */
    return (cy_en_pdm_pcm_gain_sel_t)(roundf((PDM_PCM_MAX_GAIN_DB - gain_db) / PDM_PCM_GAIN_STEP_DB) + rate->fir1_scale_offset);
}

static void pdm_pcm_set_gain(machine_pdm_pcm_obj_t *self) {
    cy_en_pdm_pcm_gain_sel_t gain_scale = pdm_pcm_gain_db_to_scale(pdm_pcm_rate_config_get(self->sample_rate), self->gain_db);
    Cy_PDM_PCM_SetGain(self->channels[0]->block->periph, self->channels[0]->id, gain_scale);
    if (self->format == STEREO) {
        Cy_PDM_PCM_SetGain(self->channels[1]->block->periph, self->channels[1]->id, gain_scale);
    }
}

// Resolves the id and the pin AF config from the pins given (None if not given).
static machine_pin_af_unit_t pdm_pcm_pins_resolve(mp_hal_pin_af_config_t *pins_af_config, machine_pin_af_unit_t pdm_pcm_id, const mp_obj_t *pins) {
    pins_af_config[0] = MP_HAL_PIN_AF_CONF_INIT_GPIO_SIGNAL(CY_GPIO_DM_STRONG_IN_OFF, 1, MACHINE_PIN_AF_SIGNAL_PDM_CLK);
    pins_af_config[1] = MP_HAL_PIN_AF_CONF_INIT_GPIO_SIGNAL(CY_GPIO_DM_HIGHZ, 1, MACHINE_PIN_AF_SIGNAL_PDM_DATA);
    return mp_hal_periph_pins_af_resolve(pins_af_config, PDM_PCM_NUM_PINS, MACHINE_PIN_AF_FN_PDM, pdm_pcm_id, pins);
}

/**
 * The stereo pairs are formed by consecutive even + odd channels.
 * XORing a channel id with 0x01 gives the other channel of the pair.
 */
static inline uint8_t pdm_pcm_pair_channel_id(uint8_t channel_id) {
    return channel_id ^ 0x01;
}

static void pdm_pcm_check_channel_available(machine_pdm_pcm_obj_t *self, uint8_t channel_id) {
    machine_pdm_pcm_obj_t *owner = (machine_pdm_pcm_obj_t *)pdm_pcm_channel_obj[channel_id].parent;
    if (owner != NULL && owner != self) {
        mp_raise_msg_varg(&mp_type_ValueError, MP_ERROR_TEXT("PDM channel %u is used by PDM_PCM(%u)"), channel_id, owner->id);
    }
}

static inline bool pdm_pcm_is_active(machine_pdm_pcm_obj_t *self) {
    return self->channels[0] != NULL;
}

// Releases the interrupt and channels of the object. Safe on an inactive or partially initialized object.
static void pdm_pcm_release(machine_pdm_pcm_obj_t *self) {
    if (self->irq_channel != NULL) {
        pdm_pcm_channel_irq_deinit(self->irq_channel);
        self->irq_channel = NULL;
    }
    for (uint8_t i = 0; i < MP_ARRAY_SIZE(self->channels); i++) {
        if (self->channels[i] != NULL) {
            pdm_pcm_channel_deinit(self->channels[i]);
            pdm_pcm_channel_free(self->channels[i]);
            self->channels[i] = NULL;
        }
    }
    /* Freed now, or a re-init would need the old and the new buffer at the same time. */
    if (self->ring_buffer.buf != NULL) {
        m_del(uint8_t, self->ring_buffer.buf, self->ring_buffer.size);
        self->ring_buffer.buf = NULL;
    }
    if (MP_STATE_PORT(machine_pdm_pcm_obj[self->id]) == self) {
        MP_STATE_PORT(machine_pdm_pcm_obj[self->id]) = NULL;
    }
}

// Claims the channel(s), configures the pins and the hardware, and starts the reception.
static void pdm_pcm_acquire(machine_pdm_pcm_obj_t *self, const mp_hal_pin_af_config_t *pins_af_config, size_t ring_buffer_len) {
    self->channels[0] = pdm_pcm_channel_alloc(self->id, self);
    if (self->format == STEREO) {
        self->channels[1] = pdm_pcm_channel_alloc(pdm_pcm_pair_channel_id(self->id), self);
    }

    mp_hal_periph_pins_af_init(pins_af_config, PDM_PCM_NUM_PINS);

    ringbuf_alloc(&self->ring_buffer, ring_buffer_len);
    pdm_pcm_rx_buffer_init(&self->rx_buffer);

    /**
     * For stereo, the interrupt is taken from the second channel,
     * which samples with a longer delay than the first one.
     */
    const pdm_pcm_rate_config_t *rate = pdm_pcm_rate_config_get(self->sample_rate);
    pdm_pcm_channel_obj_t *irq_channel = self->channels[0];
    pdm_pcm_channel_init(self->channels[0], rate, self->bits, false);
    if (self->format == STEREO) {
        pdm_pcm_channel_init(self->channels[1], rate, self->bits, true);
        irq_channel = self->channels[1];
    }
    pdm_pcm_channel_irq_init(irq_channel);
    self->irq_channel = irq_channel;

    pdm_pcm_set_gain(self);

    /**
     * The samples of the first 60 ms after the start are discarded:
     * - The filters output saturated samples while they settle (up to 64 samples).
     * - The KIT_PSE84_AI microphones output a burst when they wake up with the clock,
     *   12 to 17 ms after the start, which decays in about 40 ms.
     */
    #define PDM_PCM_START_DISCARD_MS (60)
    self->discard_rx_hw_fifo_frames = (self->sample_rate * PDM_PCM_START_DISCARD_MS / 1000 + RX_HW_FIFO_IRQ_TRIGGER_LEVEL - 1) / RX_HW_FIFO_IRQ_TRIGGER_LEVEL;
#undef PDM_PCM_START_DISCARD_MS

    MP_STATE_PORT(machine_pdm_pcm_obj[self->id]) = self;

    Cy_PDM_PCM_Activate_Channel(self->channels[0]->block->periph, self->channels[0]->id);
    if (self->format == STEREO) {
        Cy_PDM_PCM_Activate_Channel(self->channels[1]->block->periph, self->channels[1]->id);
    }
}

/* -------------------------------- Extmod API -------------------------------- */

// (Re)configures the object. Arguments not given are reset to their defaults.
static void mp_machine_pdm_pcm_init_helper(machine_pdm_pcm_obj_t *self, mp_arg_val_t *args) {
    /* -- Validate all the parameters before touching the hardware -- */
    const mp_obj_t pins[PDM_PCM_NUM_PINS] = { args[ARG_sck].u_obj, args[ARG_data].u_obj };
    mp_hal_pin_af_config_t pins_af_config[PDM_PCM_NUM_PINS];
    pdm_pcm_pins_resolve(pins_af_config, self->id, pins);

    format_t format = args[ARG_format].u_int;
    if ((format != MONO) && (format != STEREO)) {
        mp_raise_ValueError(MP_ERROR_TEXT("invalid format"));
    }

    mp_int_t bits = args[ARG_bits].u_int;
    if ((bits != BITS_16) && (bits != BITS_32)) {
        mp_raise_ValueError(MP_ERROR_TEXT("invalid word length"));
    }

    const pdm_pcm_rate_config_t *rate = pdm_pcm_rate_config_get(args[ARG_sample_rate].u_int);
    if (rate == NULL) {
        mp_raise_ValueError(MP_ERROR_TEXT("rate not supported"));
    }

    /* The samples are copied to the ring buffer in blocks, so it must fit at least one. */
    mp_int_t ring_buffer_len = args[ARG_ibuf].u_int;
    if (ring_buffer_len <= PDM_PCM_SIZEOF_NON_BLOCKING_COPY_IN_BYTES) {
        mp_raise_msg_varg(&mp_type_ValueError, MP_ERROR_TEXT("ibuf must be larger than %d"), PDM_PCM_SIZEOF_NON_BLOCKING_COPY_IN_BYTES);
    }

    float gain_db = PDM_PCM_DEFAULT_GAIN_DB;
    if (args[ARG_gain].u_obj != mp_const_none) {
        gain_db = pdm_pcm_get_valid_gain_db(rate, mp_obj_get_float(args[ARG_gain].u_obj));
    }

    pdm_pcm_check_channel_available(self, self->id);
    if (format == STEREO) {
        pdm_pcm_check_channel_available(self, pdm_pcm_pair_channel_id(self->id));
    }

    /* -- Release the current configuration (if any) and apply the new one -- */
    pdm_pcm_release(self);

    self->sck = pins_af_config[0].pin;
    self->data = pins_af_config[1].pin;
    self->format = format;
    self->bits = bits;
    self->sample_rate = rate->sample_rate;
    self->gain_db = gain_db;
    self->io_mode = BLOCKING;
    self->callback_for_non_blocking = MP_OBJ_NULL;
    self->non_blocking_descriptor.copy_in_progress = false;

    nlr_buf_t nlr;
    if (nlr_push(&nlr) == 0) {
        pdm_pcm_acquire(self, pins_af_config, ring_buffer_len);
        nlr_pop();
    } else {
        pdm_pcm_release(self);
        nlr_raise(nlr.ret_val);
    }
}

// Returns the live object for the id (resolved from the pins if not given), or a new one.
static machine_pdm_pcm_obj_t *mp_machine_pdm_pcm_make_new_instance(mp_obj_t id_obj, mp_arg_val_t *args) {
    mp_int_t pdm_pcm_id;
    if (id_obj == MP_OBJ_NULL) {
        const mp_obj_t pins[PDM_PCM_NUM_PINS] = { args[ARG_sck].u_obj, args[ARG_data].u_obj };
        mp_hal_pin_af_config_t pins_af_config[PDM_PCM_NUM_PINS];
        pdm_pcm_id = pdm_pcm_pins_resolve(pins_af_config, MACHINE_PIN_AF_UNIT_NONE, pins);
    } else {
        if (!mp_obj_is_int(id_obj)) {
            mp_raise_TypeError(MP_ERROR_TEXT("PDM_PCM id must be an integer"));
        }
        pdm_pcm_id = mp_obj_get_int(id_obj);
        if (pdm_pcm_id < 0 || pdm_pcm_id >= MICROPY_PY_MACHINE_PDM_PCM_NUM_ENTRIES) {
            mp_raise_ValueError(MP_ERROR_TEXT("PDM_PCM id out of range"));
        }
    }

    machine_pdm_pcm_obj_t *self = MP_STATE_PORT(machine_pdm_pcm_obj[pdm_pcm_id]);
    if (self == NULL) {
        // Registered only once initialized, so it is just collected if the init fails.
        self = mp_obj_malloc(machine_pdm_pcm_obj_t, &machine_pdm_pcm_type);
        self->id = pdm_pcm_id;
        self->channels[0] = NULL;
        self->channels[1] = NULL;
        self->irq_channel = NULL;
        self->ring_buffer.buf = NULL;
        self->non_blocking_descriptor.copy_in_progress = false;
    }

    return self;
}

static bool mp_machine_pdm_pcm_is_active(machine_pdm_pcm_obj_t *self) {
    return pdm_pcm_is_active(self);
}

static void mp_machine_pdm_pcm_irq_update(machine_pdm_pcm_obj_t *self) {
    /** TODO: Implementation of non-blocking  */
}

static mp_obj_t machine_pdm_pcm_gain(size_t n_args, const mp_obj_t *args) {
    machine_pdm_pcm_obj_t *self = MP_OBJ_TO_PTR(args[0]);

    if (n_args == 1) {
        return mp_obj_new_float(self->gain_db);
    }

    if (!pdm_pcm_is_active(self)) {
        mp_raise_OSError(MP_EPERM);
    }
    self->gain_db = pdm_pcm_get_valid_gain_db(pdm_pcm_rate_config_get(self->sample_rate), mp_obj_get_float(args[1]));
    pdm_pcm_set_gain(self);
    return mp_const_none;
}
static MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(machine_pdm_pcm_gain_obj, 1, 2, machine_pdm_pcm_gain);


#define MICROPY_PY_MACHINE_PDM_PDM_CLASS_EXTRAS \
    { MP_ROM_QSTR(MP_QSTR_gain),            MP_ROM_PTR(&machine_pdm_pcm_gain_obj) }, \


static void mp_machine_pdm_pcm_deinit(machine_pdm_pcm_obj_t *self) {
    pdm_pcm_release(self);
}

void machine_pdm_pcm_deinit_all(void) {
    for (uint8_t i = 0; i < MICROPY_PY_MACHINE_PDM_PCM_NUM_ENTRIES; i++) {
        machine_pdm_pcm_obj_t *pdm_pcm_obj = MP_STATE_PORT(machine_pdm_pcm_obj[i]);
        if (pdm_pcm_obj != NULL) {
            pdm_pcm_release(pdm_pcm_obj);
        }
    }
}

MP_REGISTER_ROOT_POINTER(struct _machine_pdm_pcm_obj_t *machine_pdm_pcm_obj[MICROPY_PY_MACHINE_PDM_PCM_NUM_ENTRIES]);
