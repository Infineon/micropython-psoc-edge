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

// std includes
#include <string.h>

// micropython includes
#include "py/runtime.h"
#include "py/mperrno.h"
#include "py/objarray.h"
#include "py/objint.h"
#include "py/mphal.h"
#include "modpsocedge.h"

// MTB includes
#include "cybsp.h"
#include "cy_graphics.h"
#include "cy_mipidsi.h"
#include "cy_syspm_ppu.h"

#if MICROPY_PY_PSOC_EDGE_DISPLAY

#define DISPLAY_NUM_BUFFERS (2)
#define DISPLAY_BYTES_PER_PIXEL (2)
// The display controller fetches lines in 128-byte AXI bursts.
#define DISPLAY_STRIDE_ALIGN (128 / DISPLAY_BYTES_PER_PIXEL)
#define DISPLAY_MAX_DIMENSION (2048)
#define DISPLAY_MAX_LANES (2)
#define DISPLAY_MAX_LANE_RATE (2500000000U)
#define DISPLAY_FRAME_TIMEOUT_MS (100)
#define DISPLAY_FORMAT_RGB565 (0)

// Framebuffers live in the BSP's non-cacheable graphics memory (gfx_mem), so
// the display controller sees CPU writes without cache maintenance.
static uint8_t display_fb[DISPLAY_NUM_BUFFERS][MICROPY_HW_DISPLAY_FB_BYTES]
__attribute__((section(".cy_gpu_buf"), aligned(128)));

typedef struct _psoc_edge_display_obj_t {
    mp_obj_base_t base;
    bool active;
    uint16_t width;
    uint16_t height;
    uint16_t stride;
    cy_stc_gfx_context_t context;
    cy_stc_mipidsi_display_params_t timing;
    cy_stc_mipidsi_config_t dsi;
} psoc_edge_display_obj_t;

static psoc_edge_display_obj_t psoc_edge_display_obj = {
    .base = { &psoc_edge_display_type },
};

static void display_release(psoc_edge_display_obj_t *self) {
    if (self->active) {
        Cy_GFXSS_DeInit(GFXSS, &self->context);
        self->active = false;
    }
}

// Called by main.c on soft reset, before the GC heap is swept.
void psoc_edge_display_deinit(void) {
    display_release(&psoc_edge_display_obj);
}

static psoc_edge_display_obj_t *display_get_active(mp_obj_t self_in) {
    psoc_edge_display_obj_t *self = MP_OBJ_TO_PTR(self_in);
    if (!self->active) {
        mp_raise_OSError(MP_ENODEV);
    }
    return self;
}

static void display_power_on(void) {
    // Boot normally powers these domains, and the framebuffers and IPC rings
    // live in SOCMEM. Reprogramming SOCMEM while it is in use can stall the
    // bus, so only power up domains that are off.
    if (cy_pd_ppu_get_power_mode((struct ppu_v1_reg *)CY_PPU_PD1_BASE) != PPU_V1_MODE_ON) {
        Cy_System_EnablePD1();
    }
    if (cy_pd_ppu_get_power_mode((struct ppu_v1_reg *)CY_PPU_SOCMEM_BASE) != PPU_V1_MODE_ON) {
        Cy_SysEnableSOCMEM(true);
    }
    // Cy_GFXSS_DeInit() accesses GPU registers even with GPU rendering off.
    Cy_SysClk_PeriGroupSlaveInit(CY_MMIO_GFXSS_GPU_PERI_NR,
        CY_MMIO_GFXSS_GPU_GROUP_NR, CY_MMIO_GFXSS_GPU_SLAVE_NR,
        CY_MMIO_GFXSS_GPU_CLK_HF_NR);
    Cy_SysClk_PeriGroupSlaveInit(CY_MMIO_GFXSS_DC_PERI_NR,
        CY_MMIO_GFXSS_DC_GROUP_NR, CY_MMIO_GFXSS_DC_SLAVE_NR,
        CY_MMIO_GFXSS_DC_CLK_HF_NR);
    Cy_SysClk_PeriGroupSlaveInit(CY_MMIO_GFXSS_MIPIDSI_PERI_NR,
        CY_MMIO_GFXSS_MIPIDSI_GROUP_NR, CY_MMIO_GFXSS_MIPIDSI_SLAVE_NR,
        CY_MMIO_GFXSS_MIPIDSI_CLK_HF_NR);
}

static void display_wait_frame(psoc_edge_display_obj_t *self) {
    Cy_GFXSS_Clear_DC_Interrupt(GFXSS, &self->context);
    mp_uint_t start = mp_hal_ticks_ms();
    for (;;) {
        uint32_t status = GFXSS->GFXSS_DC.DCNANO.GCREGDISPLAYINTR;
        if (status & (GFXSS_DC_BUS_ERROR_MASK | GFXSS_DC_PANEL_UNDERFLOW_MASK)) {
            Cy_GFXSS_Clear_DC_Interrupt(GFXSS, &self->context);
            mp_raise_OSError(MP_EIO);
        }
        if (status & GFXSS_DC_DISP0_INT_MASK) {
            Cy_GFXSS_Clear_DC_Interrupt(GFXSS, &self->context);
            return;
        }
        if ((mp_uint_t)(mp_hal_ticks_ms() - start) >= DISPLAY_FRAME_TIMEOUT_MS) {
            mp_raise_OSError(MP_ETIMEDOUT);
        }
        mp_hal_delay_ms(1);
    }
}

static mp_uint_t display_arg_range(mp_obj_t arg, mp_uint_t min, mp_uint_t max, qstr name) {
    // Unsigned, because lane rates up to 2.5 Gbit/s don't fit in mp_int_t.
    if (mp_obj_is_int(arg) && mp_obj_int_sign(arg) >= 0) {
        mp_uint_t value = mp_obj_int_get_uint_checked(arg);
        if (value >= min && value <= max) {
            return value;
        }
    } else {
        // Raises TypeError for objects that aren't integers.
        mp_obj_get_int(arg);
    }
    mp_raise_msg_varg(&mp_type_ValueError, MP_ERROR_TEXT("%q out of range"), name);
}

// Display(width, height, *, hsync_front_porch, hsync_back_porch, hsync_pulse_width,
//         vsync_front_porch, vsync_back_porch, vsync_pulse_width, pixel_clock,
//         lanes, lane_rate, stride=None, format=Display.RGB565)
static mp_obj_t psoc_edge_display_make_new(const mp_obj_type_t *type, size_t n_args, size_t n_kw, const mp_obj_t *all_args) {
    enum {
        ARG_width, ARG_height,
        ARG_hsync_front_porch, ARG_hsync_back_porch, ARG_hsync_pulse_width,
        ARG_vsync_front_porch, ARG_vsync_back_porch, ARG_vsync_pulse_width,
        ARG_pixel_clock, ARG_lanes, ARG_lane_rate, ARG_stride, ARG_format,
    };
    static const mp_arg_t allowed_args[] = {
        { MP_QSTR_width, MP_ARG_REQUIRED | MP_ARG_OBJ, {.u_obj = MP_OBJ_NULL} },
        { MP_QSTR_height, MP_ARG_REQUIRED | MP_ARG_OBJ, {.u_obj = MP_OBJ_NULL} },
        { MP_QSTR_hsync_front_porch, MP_ARG_REQUIRED | MP_ARG_KW_ONLY | MP_ARG_OBJ, {.u_obj = MP_OBJ_NULL} },
        { MP_QSTR_hsync_back_porch, MP_ARG_REQUIRED | MP_ARG_KW_ONLY | MP_ARG_OBJ, {.u_obj = MP_OBJ_NULL} },
        { MP_QSTR_hsync_pulse_width, MP_ARG_REQUIRED | MP_ARG_KW_ONLY | MP_ARG_OBJ, {.u_obj = MP_OBJ_NULL} },
        { MP_QSTR_vsync_front_porch, MP_ARG_REQUIRED | MP_ARG_KW_ONLY | MP_ARG_OBJ, {.u_obj = MP_OBJ_NULL} },
        { MP_QSTR_vsync_back_porch, MP_ARG_REQUIRED | MP_ARG_KW_ONLY | MP_ARG_OBJ, {.u_obj = MP_OBJ_NULL} },
        { MP_QSTR_vsync_pulse_width, MP_ARG_REQUIRED | MP_ARG_KW_ONLY | MP_ARG_OBJ, {.u_obj = MP_OBJ_NULL} },
        { MP_QSTR_pixel_clock, MP_ARG_REQUIRED | MP_ARG_KW_ONLY | MP_ARG_OBJ, {.u_obj = MP_OBJ_NULL} },
        { MP_QSTR_lanes, MP_ARG_REQUIRED | MP_ARG_KW_ONLY | MP_ARG_OBJ, {.u_obj = MP_OBJ_NULL} },
        { MP_QSTR_lane_rate, MP_ARG_REQUIRED | MP_ARG_KW_ONLY | MP_ARG_OBJ, {.u_obj = MP_OBJ_NULL} },
        { MP_QSTR_stride, MP_ARG_KW_ONLY | MP_ARG_OBJ, {.u_obj = mp_const_none} },
        { MP_QSTR_format, MP_ARG_KW_ONLY | MP_ARG_INT, {.u_int = DISPLAY_FORMAT_RGB565} },
    };
    mp_arg_val_t args[MP_ARRAY_SIZE(allowed_args)];
    mp_arg_parse_all_kw_array(n_args, n_kw, all_args, MP_ARRAY_SIZE(allowed_args), allowed_args, args);

    psoc_edge_display_obj_t *self = &psoc_edge_display_obj;
    if (self->active) {
        mp_raise_OSError(MP_EBUSY);
    }
    if (args[ARG_format].u_int != DISPLAY_FORMAT_RGB565) {
        mp_raise_ValueError(MP_ERROR_TEXT("unsupported format"));
    }

    mp_uint_t width = display_arg_range(args[ARG_width].u_obj, 1, DISPLAY_MAX_DIMENSION, MP_QSTR_width);
    mp_uint_t height = display_arg_range(args[ARG_height].u_obj, 1, DISPLAY_MAX_DIMENSION, MP_QSTR_height);
    mp_uint_t stride;
    if (args[ARG_stride].u_obj == mp_const_none) {
        stride = (width + DISPLAY_STRIDE_ALIGN - 1) / DISPLAY_STRIDE_ALIGN * DISPLAY_STRIDE_ALIGN;
    } else {
        stride = display_arg_range(args[ARG_stride].u_obj, width, DISPLAY_MAX_DIMENSION, MP_QSTR_stride);
        if (stride % DISPLAY_STRIDE_ALIGN != 0) {
            mp_raise_ValueError(MP_ERROR_TEXT("stride must be a multiple of 64"));
        }
    }
    if (stride * height * DISPLAY_BYTES_PER_PIXEL > MICROPY_HW_DISPLAY_FB_BYTES) {
        mp_raise_ValueError(MP_ERROR_TEXT("frame too large"));
    }

    memset(&self->timing, 0, sizeof(self->timing));
    self->timing.hdisplay = stride;
    self->timing.vdisplay = height;
    self->timing.hfp = display_arg_range(args[ARG_hsync_front_porch].u_obj, 0, UINT16_MAX, MP_QSTR_hsync_front_porch);
    self->timing.hbp = display_arg_range(args[ARG_hsync_back_porch].u_obj, 0, UINT16_MAX, MP_QSTR_hsync_back_porch);
    self->timing.hsync_width = display_arg_range(args[ARG_hsync_pulse_width].u_obj, 1, UINT16_MAX, MP_QSTR_hsync_pulse_width);
    self->timing.vfp = display_arg_range(args[ARG_vsync_front_porch].u_obj, 0, UINT16_MAX, MP_QSTR_vsync_front_porch);
    self->timing.vbp = display_arg_range(args[ARG_vsync_back_porch].u_obj, 0, UINT16_MAX, MP_QSTR_vsync_back_porch);
    self->timing.vsync_width = display_arg_range(args[ARG_vsync_pulse_width].u_obj, 1, UINT16_MAX, MP_QSTR_vsync_pulse_width);
    // The PDL takes the pixel clock in kHz and the lane rate in Mbit/s.
    self->timing.pixel_clock = display_arg_range(args[ARG_pixel_clock].u_obj, 1000, UINT32_MAX, MP_QSTR_pixel_clock) / 1000;

    memset(&self->dsi, 0, sizeof(self->dsi));
    self->dsi.num_of_lanes = display_arg_range(args[ARG_lanes].u_obj, 1, DISPLAY_MAX_LANES, MP_QSTR_lanes);
    self->dsi.per_lane_mbps = display_arg_range(args[ARG_lane_rate].u_obj, 1000000, DISPLAY_MAX_LANE_RATE, MP_QSTR_lane_rate) / 1000000;
    self->dsi.dpi_fmt = CY_MIPIDSI_FMT_RGB888;
    self->dsi.dsi_mode = DSI_VIDEO_MODE;
    // In Hz, as in Infineon's display drivers, although cy_mipidsi.h says MHz.
    self->dsi.max_phy_clk = DISPLAY_MAX_LANE_RATE;
    self->dsi.mode_flags = VID_MODE_TYPE_BURST | ENABLE_LOW_POWER_CMD | ENABLE_LOW_POWER;
    self->dsi.display_params = &self->timing;

    display_power_on();
    memset(display_fb, 0, sizeof(display_fb));
    memset(&self->context, 0, sizeof(self->context));

    // The line on the DSI link is a full stride wide: the display controller
    // has no separate memory pitch, so a panel narrower than the stride shows
    // only its first `width` pixels of each line.
    cy_stc_gfx_layer_config_t layer = {
        .layer_type = GFX_LAYER_GRAPHICS,
        .buffer_address = (gctADDRESS *)display_fb[0],
        .input_format_type = vivRGB565,
        .tiling_type = vivLINEAR,
        .width = stride,
        .height = height,
        .layer_enable = true,
        .visibility = true,
    };
    cy_stc_gfx_dc_config_t dc = {
        .gfx_layer_config = &layer,
        .display_type = GFX_DISP_TYPE_DSI_DPI,
        .display_format = vivD24,
        .display_size = vivDISPLAY_CUSTOMIZED,
        .display_width = stride,
        .display_height = height,
        .interrupt_mask = GFXSS_DC_DISP0_INT_MASK | GFXSS_DC_BUS_ERROR_MASK
            | GFXSS_DC_PANEL_UNDERFLOW_MASK,
    };
    cy_stc_gfx_gpu_cfg_t gpu = { .enable = false };
    cy_stc_gfx_config_t config = {
        .dc_cfg = &dc,
        .gpu_cfg = &gpu,
        .mipi_dsi_cfg = &self->dsi,
        .display_update_type = GFX_SINGLE_BUFFER,
        .clockHz = Cy_SysClk_ClkHfGetFrequency(CY_MMIO_GFXSS_DC_CLK_HF_NR),
    };
    cy_en_gfx_status_t status = Cy_GFXSS_Init(GFXSS, &config, &self->context);
    if (status == CY_GFX_SUCCESS) {
        // Init leaves the DPI configuration pending; this commits it.
        status = Cy_GFXSS_Set_FrameBuffer(GFXSS, (uint32_t *)display_fb[0], &self->context);
    }
    if (status != CY_GFX_SUCCESS) {
        if (dcCore != NULL) {
            Cy_GFXSS_DeInit(GFXSS, &self->context);
        }
        mp_raise_OSError(MP_EIO);
    }

    self->width = width;
    self->height = height;
    self->stride = stride;
    self->active = true;
    return MP_OBJ_FROM_PTR(self);
}

static void psoc_edge_display_print(const mp_print_t *print, mp_obj_t self_in, mp_print_kind_t kind) {
    psoc_edge_display_obj_t *self = MP_OBJ_TO_PTR(self_in);
    if (self->active) {
        mp_printf(print, "Display(%u, %u, stride=%u)", self->width, self->height, self->stride);
    } else {
        mp_printf(print, "Display(deinit)");
    }
}

static mp_obj_t psoc_edge_display_buffer(mp_obj_t self_in, mp_obj_t index_in) {
    psoc_edge_display_obj_t *self = display_get_active(self_in);
    mp_int_t index = mp_obj_get_int(index_in);
    if (index < 0 || index >= DISPLAY_NUM_BUFFERS) {
        mp_raise_ValueError(MP_ERROR_TEXT("buffer index out of range"));
    }
    return mp_obj_new_memoryview('B' | MP_OBJ_ARRAY_TYPECODE_FLAG_RW,
        self->stride * self->height * DISPLAY_BYTES_PER_PIXEL, display_fb[index]);
}
static MP_DEFINE_CONST_FUN_OBJ_2(psoc_edge_display_buffer_obj, psoc_edge_display_buffer);

static mp_obj_t psoc_edge_display_show(size_t n_args, const mp_obj_t *pos_args, mp_map_t *kw_args) {
    enum { ARG_buf, ARG_wait };
    static const mp_arg_t allowed_args[] = {
        { MP_QSTR_buf, MP_ARG_REQUIRED | MP_ARG_OBJ, {.u_obj = MP_OBJ_NULL} },
        { MP_QSTR_wait, MP_ARG_KW_ONLY | MP_ARG_BOOL, {.u_bool = true} },
    };
    psoc_edge_display_obj_t *self = display_get_active(pos_args[0]);
    mp_arg_val_t args[MP_ARRAY_SIZE(allowed_args)];
    mp_arg_parse_all(n_args - 1, pos_args + 1, kw_args, MP_ARRAY_SIZE(allowed_args), allowed_args, args);

    cy_en_gfx_status_t status;
    if (args[ARG_buf].u_obj == mp_const_none) {
        status = Cy_GFXSS_Set_Layer_Enabled(GFXSS, GFX_LAYER_GRAPHICS, false);
    } else {
        mp_buffer_info_t bufinfo;
        mp_get_buffer_raise(args[ARG_buf].u_obj, &bufinfo, MP_BUFFER_READ);
        size_t frame_len = self->stride * self->height * DISPLAY_BYTES_PER_PIXEL;
        uint8_t *fb = NULL;
        for (size_t i = 0; i < DISPLAY_NUM_BUFFERS; ++i) {
            if (bufinfo.buf == display_fb[i] && bufinfo.len >= frame_len) {
                fb = display_fb[i];
            }
        }
        if (fb == NULL) {
            mp_raise_ValueError(MP_ERROR_TEXT("not a display buffer"));
        }
        // Order CPU writes to the framebuffer before the scan-out switch.
        __DSB();
        status = Cy_GFXSS_Set_FrameBuffer(GFXSS, (uint32_t *)fb, &self->context);
        if (status == CY_GFX_SUCCESS) {
            status = Cy_GFXSS_Set_Layer_Enabled(GFXSS, GFX_LAYER_GRAPHICS, true);
        }
    }
    if (status != CY_GFX_SUCCESS) {
        mp_raise_OSError(MP_EIO);
    }
    if (args[ARG_wait].u_bool) {
        display_wait_frame(self);
    }
    return mp_const_none;
}
static MP_DEFINE_CONST_FUN_OBJ_KW(psoc_edge_display_show_obj, 2, psoc_edge_display_show);

static mp_obj_t psoc_edge_display_wait_vsync(mp_obj_t self_in) {
    display_wait_frame(display_get_active(self_in));
    return mp_const_none;
}
static MP_DEFINE_CONST_FUN_OBJ_1(psoc_edge_display_wait_vsync_obj, psoc_edge_display_wait_vsync);

static mp_obj_t psoc_edge_display_deinit_method(mp_obj_t self_in) {
    display_release(MP_OBJ_TO_PTR(self_in));
    return mp_const_none;
}
static MP_DEFINE_CONST_FUN_OBJ_1(psoc_edge_display_deinit_obj, psoc_edge_display_deinit_method);

static void psoc_edge_display_attr(mp_obj_t self_in, qstr attr, mp_obj_t *dest) {
    if (dest[0] != MP_OBJ_NULL) {
        return;
    }
    psoc_edge_display_obj_t *self = MP_OBJ_TO_PTR(self_in);
    if (attr == MP_QSTR_width) {
        dest[0] = MP_OBJ_NEW_SMALL_INT(self->width);
    } else if (attr == MP_QSTR_height) {
        dest[0] = MP_OBJ_NEW_SMALL_INT(self->height);
    } else if (attr == MP_QSTR_stride) {
        dest[0] = MP_OBJ_NEW_SMALL_INT(self->stride);
    } else {
        // Continue lookup in locals_dict.
        dest[1] = MP_OBJ_SENTINEL;
    }
}

static const mp_rom_map_elem_t psoc_edge_display_locals_dict_table[] = {
    { MP_ROM_QSTR(MP_QSTR_buffer), MP_ROM_PTR(&psoc_edge_display_buffer_obj) },
    { MP_ROM_QSTR(MP_QSTR_show), MP_ROM_PTR(&psoc_edge_display_show_obj) },
    { MP_ROM_QSTR(MP_QSTR_wait_vsync), MP_ROM_PTR(&psoc_edge_display_wait_vsync_obj) },
    { MP_ROM_QSTR(MP_QSTR_deinit), MP_ROM_PTR(&psoc_edge_display_deinit_obj) },
    { MP_ROM_QSTR(MP_QSTR_RGB565), MP_ROM_INT(DISPLAY_FORMAT_RGB565) },
};
static MP_DEFINE_CONST_DICT(psoc_edge_display_locals_dict, psoc_edge_display_locals_dict_table);

MP_DEFINE_CONST_OBJ_TYPE(
    psoc_edge_display_type,
    MP_QSTR_Display,
    MP_TYPE_FLAG_NONE,
    make_new, psoc_edge_display_make_new,
    print, psoc_edge_display_print,
    attr, psoc_edge_display_attr,
    locals_dict, &psoc_edge_display_locals_dict
    );

#endif // MICROPY_PY_PSOC_EDGE_DISPLAY
