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

// PWM output using TCPWM0 counters. The id (0-31) is the same TCPWM0 counter
// id as for Timer and Counter, and the output pin is a TCPWM LINE pin of it.

#include "py/runtime.h"
#include "py/mphal.h"
#include "modmachine.h"
#include "cy_gpio.h"
#include "cy_tcpwm_pwm.h"
#include "mphalport.h"
#include "machine_pin.h"
#include "tcpwm.h"

typedef enum {
    DUTY_NOT_SET = 0,
    DUTY_U16,
    DUTY_NS
} duty_type_t;

typedef struct _machine_pwm_obj_t {
    mp_obj_base_t base;
    uint8_t id;                             /**< 0..31, same TCPWM0 counter ids as Timer and Counter */
    bool active;                            /**< Output running and routed to the pin */
    bool invert;                            /**< If true, inverts the PWM output signal polarity */
    duty_type_t duty_type;                  /**< DUTY_U16, DUTY_NS, or DUTY_NOT_SET */
    mp_int_t duty;                          /**< 0-65535 if DUTY_U16, nanoseconds if DUTY_NS */
    uint32_t frequency;                     /**< PWM output frequency in Hz, 0 if not set */
    tcpwm_obj_t *tcpwm;                     /**< Claimed TCPWM0 counter, NULL after deinit() */
    mp_hal_pin_obj_t pin;                   /**< Output pin, NULL until resolved by init() */
    const machine_pin_af_obj_t *pin_af;     /**< TCPWM LINE alternate function of the pin for this counter */
    cy_stc_tcpwm_pwm_config_t pwm_cfg;      /**< PDL PWM configuration struct */
} machine_pwm_obj_t;

// Sentinel value meaning "no trigger"; masked with 0x3U when assigned to 2-bit inputMode fields.
#define PWM_INPUT_DISABLED      (0x7U)
#define PWM_TCPWM_CLK_HZ        (1000000UL)

/* Unit conversion macros */
#define pwm_duty_cycle_ns_to_u16(duty_ns, freq)        ((int)(((float)(duty_ns * freq) / (float)1000000000) * (float)65536) - 1)
#define pwm_duty_cycle_u16_to_ns(duty_u16, freq)       ((int)(((float)(duty_u16 + 1) / (float)65536) * ((float)1000000000 / (float)freq)))
#define pwm_duty_cycle_u16_to_percent(duty_u16)        ((float)(duty_u16 + 1) * 100 / (float)65536)
#define pwm_duty_cycle_ns_to_percent(duty_ns, freq)    ((float)((duty_ns) * 100) / (float)(1000000000 / freq))
#define pwm_duty_cycle_u16_to_compare(duty_u16, period) ((int)(((float)(duty_u16 + 1) / (float)65536) * (float)period))

// One PWM object per id, kept alive by the GC as a root pointer.
MP_REGISTER_ROOT_POINTER(struct _machine_pwm_obj_t *machine_pwm_obj[MICROPY_PY_MACHINE_TCPWM0_NUM_COUNTERS]);

// Returns the live PWM object driving pin, or NULL if there is none.
static machine_pwm_obj_t *machine_pwm_find_by_pin(mp_hal_pin_obj_t pin) {
    for (uint8_t i = 0; i < TCPWM_NUM_ENTRIES; i++) {
        machine_pwm_obj_t *self = MP_STATE_PORT(machine_pwm_obj[i]);
        if (self != NULL && self->pin == pin) {
            return self;
        }
    }
    return NULL;
}

// Resolves the id for an output pin: the id of the live PWM on the pin, or
// the first free TCPWM counter with a LINE output on the pin.
static uint8_t machine_pwm_id_from_pin(mp_hal_pin_obj_t pin) {
    machine_pwm_obj_t *live = machine_pwm_find_by_pin(pin);
    if (live != NULL) {
        return live->id;
    }

    bool has_pwm_af = false;
    for (uint8_t i = 0; i < pin->af_num; i++) {
        const machine_pin_af_obj_t *af = &pin->af[i];
        if (af->signal != MACHINE_PIN_AF_SIGNAL_TCPWM_LINE) {
            continue;
        }
        int id = tcpwm_id_from_counter(af->unit);
        if (id < 0) {
            continue;
        }
        has_pwm_af = true;
        if (tcpwm_is_free(id)) {
            return (uint8_t)id;
        }
    }

    if (has_pwm_af) {
        mp_raise_msg_varg(&mp_type_ValueError,
            MP_ERROR_TEXT("No free TCPWM counter is available for Pin %q"), pin->name);
    }
    mp_raise_msg_varg(&mp_type_ValueError, MP_ERROR_TEXT("Pin %q does not support PWM output"), pin->name);
}

// Raise ValueError if duty_ns exceeds the period length for the given frequency.
static void pwm_duty_ns_assert(mp_int_t duty_ns, uint32_t freq) {
    if (duty_ns > (int)(1000000000 / freq)) {
        mp_raise_msg_varg(&mp_type_ValueError, MP_ERROR_TEXT("PWM duty in ns is larger than the period %d ns"), (int)(1000000000 / freq));
    }
}

// Restore the GPIO pin to plain GPIO mode (Hi-Z, no peripheral routing)
static void pwm_pin_restore(mp_hal_pin_obj_t pin) {
    GPIO_PRT_Type *port = Cy_GPIO_PortToAddr(pin->port);
    Cy_GPIO_SetHSIOM(port, pin->pin, HSIOM_SEL_GPIO);
    Cy_GPIO_SetDrivemode(port, pin->pin, CY_GPIO_DM_HIGHZ);
}

// Default PDL PWM configuration. Period, compare and polarity are set by pwm_apply_config().
static void pwm_config_defaults(cy_stc_tcpwm_pwm_config_t *cfg) {
    *cfg = (cy_stc_tcpwm_pwm_config_t) {
        .pwmMode = CY_TCPWM_PWM_MODE_PWM,
        .clockPrescaler = CY_TCPWM_PWM_PRESCALER_DIVBY_1,
        .pwmAlignment = CY_TCPWM_PWM_LEFT_ALIGN,
        .deadTimeClocks = 0U,
        .runMode = CY_TCPWM_PWM_CONTINUOUS,
        .enablePeriodSwap = false,
        .enableCompareSwap = false,
        .interruptSources = 0U,
        .invertPWMOutN = CY_TCPWM_PWM_INVERT_ENABLE,
        .killMode = CY_TCPWM_PWM_ASYNC_KILL,
        .swapInputMode = PWM_INPUT_DISABLED & 0x3U,
        .swapInput = CY_TCPWM_INPUT_0,
        .reloadInputMode = PWM_INPUT_DISABLED & 0x3U,
        .reloadInput = CY_TCPWM_INPUT_0,
        .startInputMode = PWM_INPUT_DISABLED & 0x3U,
        .startInput = CY_TCPWM_INPUT_0,
        .killInputMode = PWM_INPUT_DISABLED & 0x3U,
        .killInput = CY_TCPWM_INPUT_0,
        .countInputMode = PWM_INPUT_DISABLED & 0x3U,
        .countInput = CY_TCPWM_INPUT_1,
        .swapOverflowUnderflow = false,
        .immediateKill = false,
        .tapsEnabled = CY_TCPWM_INPUT_0,
        .compare2 = CY_TCPWM_GRP_CNT_CC0_DEFAULT,
        .compare3 = CY_TCPWM_GRP_CNT_CC0_BUFF_DEFAULT,
        .enableCompare1Swap = false,
        .compare0MatchUp = true,
        .compare0MatchDown = false,
        .compare1MatchUp = true,
        .compare1MatchDown = false,
        .kill1InputMode = PWM_INPUT_DISABLED & 0x3U,
        .kill1Input = CY_TCPWM_INPUT_0,
        .pwmOnDisable = CY_TCPWM_PWM_OUTPUT_HIGHZ,
        .trigger0Event = CY_TCPWM_CNT_TRIGGER_ON_DISABLED,
        .trigger1Event = CY_TCPWM_CNT_TRIGGER_ON_DISABLED,
        .reloadLineSelect = false,
        .line_out_sel = CY_TCPWM_OUTPUT_PWM_SIGNAL,
        .linecompl_out_sel = CY_TCPWM_OUTPUT_INVERTED_PWM_SIGNAL,
        .line_out_sel_buff = CY_TCPWM_OUTPUT_PWM_SIGNAL,
        .linecompl_out_sel_buff = CY_TCPWM_OUTPUT_INVERTED_PWM_SIGNAL,
        .deadTimeClocks_linecompl_out = 0U,
    };
}

// Compute period and compare register values from the stored frequency/duty and write to the PDL config struct.
static void pwm_apply_config(machine_pwm_obj_t *self) {
    // The counter counts 0 to the period register (inclusive), so the register is period - 1.
    // A compare value of period never matches, which gives a constant output at 100 % duty.
    uint32_t period = PWM_TCPWM_CLK_HZ / self->frequency;
    self->pwm_cfg.period0 = period - 1U;
    self->pwm_cfg.period1 = period - 1U;

    int duty_u16 = (self->duty_type == DUTY_U16)
        ? (int)self->duty
        : pwm_duty_cycle_ns_to_u16(self->duty, self->frequency);
    self->pwm_cfg.compare0 = pwm_duty_cycle_u16_to_compare(duty_u16, period);
    self->pwm_cfg.compare1 = pwm_duty_cycle_u16_to_compare(duty_u16, period);

    self->pwm_cfg.invertPWMOut = self->invert;
}

// Claims the TCPWM0 counter and the id slot for this object. Safe to call
// repeatedly, and raises if another object owns the counter.
static void machine_pwm_claim(machine_pwm_obj_t *self) {
    if (self->tcpwm == NULL) {
        self->tcpwm = tcpwm_obj_alloc(self->id, MP_OBJ_FROM_PTR(self), NULL);
    }
    MP_STATE_PORT(machine_pwm_obj[self->id]) = self;
}

// Stops the output and restores the pin to GPIO.
static void machine_pwm_stop(machine_pwm_obj_t *self) {
    if (self->active) {
        Cy_TCPWM_PWM_Disable(self->tcpwm->tcpwm, self->tcpwm->cnt);
        pwm_pin_restore(self->pin);
        self->active = false;
    }
}

// (Re)starts the output with the stored configuration.
static void machine_pwm_start(machine_pwm_obj_t *self) {
    TCPWM_Type *base = self->tcpwm->tcpwm;
    uint32_t cnt = self->tcpwm->cnt;
    tcpwm_clock_init(self->tcpwm, PWM_TCPWM_CLK_HZ);

    pwm_apply_config(self);
    Cy_TCPWM_PWM_Disable(base, cnt);
    cy_en_tcpwm_status_t rslt = Cy_TCPWM_PWM_Init(base, cnt, &self->pwm_cfg);
    if (rslt != CY_TCPWM_SUCCESS) {
        mp_raise_msg_varg(&mp_type_ValueError,
            MP_ERROR_TEXT("PWM(%u) init failed (PDL error 0x%lx)"),
            (unsigned)self->id, (unsigned long)rslt);
    }
    Cy_TCPWM_PWM_Enable(base, cnt);
    Cy_TCPWM_TriggerReloadOrIndex_Single(base, cnt);

    if (!self->active) {
        // Route the pin last, so that it never drives without a running counter.
        mp_hal_pin_af_config_t pin_cfg = {
            .pin = self->pin,
            .signal = MACHINE_PIN_AF_SIGNAL_TCPWM_LINE,
            .cy_drive_mode = CY_GPIO_DM_STRONG_IN_OFF,
            .init_value = 0,
            .af = self->pin_af,
        };
        mp_hal_periph_pins_af_init(&pin_cfg, 1);
        self->active = true;
    }
}

// Validates the given settings (None if not given) before changing the object,
// so a failed call leaves a running output untouched. Settings not given keep
// their current value. The output starts once both freq and a duty are set.
static void machine_pwm_configure(machine_pwm_obj_t *self, mp_obj_t pin_in, mp_obj_t freq_in,
    mp_obj_t duty_u16_in, mp_obj_t duty_ns_in, mp_obj_t invert_in) {

    /* -- Output pin: a given pin, or the counter's pin if none is set yet -- */
    mp_hal_pin_obj_t pin = self->pin;
    const machine_pin_af_obj_t *pin_af = self->pin_af;
    if (pin_in != mp_const_none || pin == NULL) {
        uint16_t cnt = tcpwm_get_counter(self->id);
        if (pin_in == mp_const_none && machine_pin_get_af_pin(cnt, MACHINE_PIN_AF_SIGNAL_TCPWM_LINE) == NULL) {
            mp_raise_msg_varg(&mp_type_ValueError, MP_ERROR_TEXT("PWM(%u) has no output pin"), (unsigned)self->id);
        }
        mp_hal_pin_af_config_t pin_cfg = MP_HAL_PIN_AF_CONF_INIT_GPIO_SIGNAL(CY_GPIO_DM_STRONG_IN_OFF, 0, MACHINE_PIN_AF_SIGNAL_TCPWM_LINE);
        mp_hal_periph_pins_af_resolve(&pin_cfg, 1, MACHINE_PIN_AF_FN_TCPWM, cnt, &pin_in);
        pin = pin_cfg.pin;
        pin_af = pin_cfg.af;
        machine_pwm_obj_t *other = machine_pwm_find_by_pin(pin);
        if (other != NULL && other != self) {
            mp_raise_msg_varg(&mp_type_ValueError,
                MP_ERROR_TEXT("Pin %q is already used by PWM(%u)"), pin->name, (unsigned)other->id);
        }
    }

    /* -- Frequency -- */
    uint32_t freq = self->frequency;
    if (freq_in != mp_const_none) {
        mp_int_t f = mp_obj_get_int(freq_in);
        if (f <= 0) {
            mp_raise_ValueError(MP_ERROR_TEXT("PWM frequency must be greater than 0"));
        }
        if ((uint32_t)f > PWM_TCPWM_CLK_HZ / 2) {
            mp_raise_msg_varg(&mp_type_ValueError,
                MP_ERROR_TEXT("PWM frequency must not exceed %lu Hz"), (unsigned long)(PWM_TCPWM_CLK_HZ / 2));
        }
        freq = (uint32_t)f;
    }

    /* -- Duty -- */
    if (duty_u16_in != mp_const_none && duty_ns_in != mp_const_none) {
        mp_raise_ValueError(MP_ERROR_TEXT("PWM duty should be specified only in one format"));
    }
    duty_type_t duty_type = self->duty_type;
    mp_int_t duty = self->duty;
    if (duty_u16_in != mp_const_none) {
        duty = mp_obj_get_int(duty_u16_in);
        if (duty > 65535) {
            duty = 65535;
        }
        duty_type = DUTY_U16;
    } else if (duty_ns_in != mp_const_none) {
        duty = mp_obj_get_int(duty_ns_in);
        duty_type = DUTY_NS;
    }

    /* -- Invert -- */
    bool invert = (invert_in != mp_const_none) ? mp_obj_is_true(invert_in) : self->invert;

    /* -- Period limit of the counter width, and duty_ns within the period -- */
    if (freq != 0) {
        uint32_t period = PWM_TCPWM_CLK_HZ / freq;
        uint32_t period_max = tcpwm_get_max_period(self->id);
        if (period > period_max) {
            mp_raise_msg_varg(&mp_type_ValueError,
                MP_ERROR_TEXT("PWM frequency too low for 16-bit counter %u; period %lu exceeds %lu ticks"),
                (unsigned)tcpwm_get_counter(self->id), (unsigned long)period, (unsigned long)period_max);
        }
        if (duty_type == DUTY_NS) {
            pwm_duty_ns_assert(duty, freq);
        }
    }

    // Claim again, in case init() is called after deinit().
    machine_pwm_claim(self);

    nlr_buf_t nlr;
    if (nlr_push(&nlr) == 0) {
        if (pin != self->pin) {
            // Release the previous pin before routing the new one.
            machine_pwm_stop(self);
        }
        self->pin = pin;
        self->pin_af = pin_af;
        self->frequency = freq;
        self->duty_type = duty_type;
        self->duty = duty;
        self->invert = invert;
        if (freq != 0 && duty_type != DUTY_NOT_SET) {
            machine_pwm_start(self);
        }
        nlr_pop();
    } else {
        // Keep the counter claimed, so that init() can be retried.
        machine_pwm_stop(self);
        nlr_jump(nlr.ret_val);
    }
}

// Parses the init() arguments. dest_pin is the pin given as the constructor's dest, or None.
static void machine_pwm_init_args(machine_pwm_obj_t *self, mp_obj_t dest_pin,
    size_t n_args, const mp_obj_t *pos_args, mp_map_t *kw_args) {

    enum { ARG_pin, ARG_freq, ARG_duty_u16, ARG_duty_ns, ARG_invert };
    static const mp_arg_t allowed_args[] = {
        { MP_QSTR_pin,      MP_ARG_KW_ONLY | MP_ARG_OBJ, {.u_rom_obj = MP_ROM_NONE} },
        { MP_QSTR_freq,     MP_ARG_KW_ONLY | MP_ARG_OBJ, {.u_rom_obj = MP_ROM_NONE} },
        { MP_QSTR_duty_u16, MP_ARG_KW_ONLY | MP_ARG_OBJ, {.u_rom_obj = MP_ROM_NONE} },
        { MP_QSTR_duty_ns,  MP_ARG_KW_ONLY | MP_ARG_OBJ, {.u_rom_obj = MP_ROM_NONE} },
        { MP_QSTR_invert,   MP_ARG_KW_ONLY | MP_ARG_OBJ, {.u_rom_obj = MP_ROM_NONE} },
    };

    mp_arg_val_t args[MP_ARRAY_SIZE(allowed_args)];
    mp_arg_parse_all(n_args, pos_args, kw_args, MP_ARRAY_SIZE(allowed_args), allowed_args, args);

    mp_obj_t pin = args[ARG_pin].u_obj;
    if (dest_pin != mp_const_none) {
        if (pin != mp_const_none) {
            mp_raise_TypeError(MP_ERROR_TEXT("PWM pin given twice"));
        }
        pin = dest_pin;
    }

    machine_pwm_configure(self, pin, args[ARG_freq].u_obj, args[ARG_duty_u16].u_obj,
        args[ARG_duty_ns].u_obj, args[ARG_invert].u_obj);
}

// PWM.init(*, pin, freq, duty_u16, duty_ns, invert)
static void mp_machine_pwm_init_helper(machine_pwm_obj_t *self, size_t n_args, const mp_obj_t *pos_args, mp_map_t *kw_args) {
    machine_pwm_init_args(self, mp_const_none, n_args, pos_args, kw_args);
}

// Print the id, pin, and when running, the frequency and duty cycle percentage.
static void mp_machine_pwm_print(const mp_print_t *print, mp_obj_t self_in, mp_print_kind_t kind) {
    machine_pwm_obj_t *self = MP_OBJ_TO_PTR(self_in);
    if (self->pin == NULL) {
        mp_printf(print, "PWM(id=%u)", (unsigned)self->id);
    } else if (!self->active) {
        mp_printf(print, "PWM(id=%u, pin=%q)", (unsigned)self->id, self->pin->name);
    } else {
        mp_printf(print, "PWM(id=%u, pin=%q, freq=%u, duty=%.2f%%)",
            (unsigned)self->id,
            self->pin->name,
            (unsigned)self->frequency,
            self->duty_type == DUTY_U16 ? pwm_duty_cycle_u16_to_percent(self->duty) : pwm_duty_cycle_ns_to_percent(self->duty, self->frequency));
    }
}

// PWM.deinit(): stops the output and releases the counter. The pin is kept for a later init().
static void mp_machine_pwm_deinit(machine_pwm_obj_t *self) {
    machine_pwm_stop(self);
    if (self->tcpwm != NULL) {
        tcpwm_obj_free(self->tcpwm);
        self->tcpwm = NULL;
    }
    self->frequency = 0;
    self->duty_type = DUTY_NOT_SET;
    self->duty = 0;
    self->invert = false;
    // A stale object must not release a newer PWM created for the same id.
    if (MP_STATE_PORT(machine_pwm_obj[self->id]) == self) {
        MP_STATE_PORT(machine_pwm_obj[self->id]) = NULL;
    }
}

// PWM(dest, *, pin, freq, duty_u16, duty_ns, invert)
// dest is either the id (0-31) or the output pin. The constructor sets the
// identity, everything else is delegated to init. Constructing an id or pin
// already in use returns that same object.
static mp_obj_t mp_machine_pwm_make_new(const mp_obj_type_t *type, size_t n_args, size_t n_kw, const mp_obj_t *args) {
    mp_arg_check_num(n_args, n_kw, 1, MP_OBJ_FUN_ARGS_MAX, true);

    mp_obj_t dest_pin = mp_const_none;
    mp_int_t id;
    if (mp_obj_is_int(args[0])) {
        id = mp_obj_get_int(args[0]);
        if (id < 0 || id >= TCPWM_NUM_ENTRIES) {
            mp_raise_msg_varg(&mp_type_ValueError,
                MP_ERROR_TEXT("PWM id must be in range 0-%d"), TCPWM_NUM_ENTRIES - 1);
        }
    } else {
        dest_pin = args[0];
        id = machine_pwm_id_from_pin(mp_hal_get_pin_obj(dest_pin));
    }

    machine_pwm_obj_t *self = MP_STATE_PORT(machine_pwm_obj[id]);
    bool is_new_obj = (self == NULL);
    if (is_new_obj) {
        self = mp_obj_malloc(machine_pwm_obj_t, &machine_pwm_type);
        self->id = (uint8_t)id;
        self->active = false;
        self->invert = false;
        self->duty_type = DUTY_NOT_SET;
        self->duty = 0;
        self->frequency = 0;
        self->tcpwm = NULL;
        self->pin = NULL;
        self->pin_af = NULL;
        pwm_config_defaults(&self->pwm_cfg);
    }

    nlr_buf_t nlr;
    if (nlr_push(&nlr) == 0) {
        machine_pwm_claim(self);
        // A new object always resolves its pin, a live one is only changed by extra arguments.
        if (is_new_obj || n_args > 1 || n_kw > 0) {
            mp_map_t kw_args;
            mp_map_init_fixed_table(&kw_args, n_kw, args + n_args);
            machine_pwm_init_args(self, dest_pin, n_args - 1, args + 1, &kw_args);
        }
        nlr_pop();
    } else {
        // Only release an object created here. A live object is kept, as on a failed init().
        if (is_new_obj) {
            mp_machine_pwm_deinit(self);
        }
        nlr_jump(nlr.ret_val);
    }

    return MP_OBJ_FROM_PTR(self);
}

// Return the current PWM output frequency in Hz, 0 if not set.
static mp_obj_t mp_machine_pwm_freq_get(machine_pwm_obj_t *self) {
    return MP_OBJ_NEW_SMALL_INT(self->frequency);
}

static void mp_machine_pwm_freq_set(machine_pwm_obj_t *self, mp_int_t freq) {
    machine_pwm_configure(self, mp_const_none, mp_obj_new_int(freq), mp_const_none, mp_const_none, mp_const_none);
}

// Return the current duty cycle as a 16-bit value (0-65535), 0 if not set.
static mp_obj_t mp_machine_pwm_duty_get_u16(machine_pwm_obj_t *self) {
    if (self->duty_type == DUTY_U16) {
        return MP_OBJ_NEW_SMALL_INT(self->duty);
    }
    if (self->duty_type == DUTY_NS && self->frequency != 0) {
        return MP_OBJ_NEW_SMALL_INT(pwm_duty_cycle_ns_to_u16(self->duty, self->frequency));
    }
    return MP_OBJ_NEW_SMALL_INT(0);
}

static void mp_machine_pwm_duty_set_u16(machine_pwm_obj_t *self, mp_int_t duty_u16) {
    machine_pwm_configure(self, mp_const_none, mp_const_none, mp_obj_new_int(duty_u16), mp_const_none, mp_const_none);
}

// Return the current on-time duty cycle in nanoseconds, 0 if not set.
static mp_obj_t mp_machine_pwm_duty_get_ns(machine_pwm_obj_t *self) {
    if (self->duty_type == DUTY_NS) {
        return MP_OBJ_NEW_SMALL_INT(self->duty);
    }
    if (self->duty_type == DUTY_U16 && self->frequency != 0) {
        return MP_OBJ_NEW_SMALL_INT(pwm_duty_cycle_u16_to_ns(self->duty, self->frequency));
    }
    return MP_OBJ_NEW_SMALL_INT(0);
}

static void mp_machine_pwm_duty_set_ns(machine_pwm_obj_t *self, mp_int_t duty_ns) {
    machine_pwm_configure(self, mp_const_none, mp_const_none, mp_const_none, mp_obj_new_int(duty_ns), mp_const_none);
}

// Module-level lifecycle called from machine_deinit()
void machine_pwm_deinit_all(void) {
    for (uint8_t i = 0; i < TCPWM_NUM_ENTRIES; i++) {
        machine_pwm_obj_t *self = MP_STATE_PORT(machine_pwm_obj[i]);
        if (self != NULL) {
            mp_machine_pwm_deinit(self);
        }
    }
}
