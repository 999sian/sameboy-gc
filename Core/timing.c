#include "gb.h"
#include "fastpath.h"
#ifdef _WIN32
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0500
#endif
#include <windows.h>
#else
#include <sys/time.h>
#endif

static const unsigned TAC_TRIGGER_BITS[] = {512, 8, 32, 128};

#ifndef GB_DISABLE_TIMEKEEPING
static int64_t get_nanoseconds(void)
{
#ifndef _WIN32
    struct timeval now;
    gettimeofday(&now, NULL);
    return (now.tv_usec) * 1000 + now.tv_sec * 1000000000L;
#else
    FILETIME time;
    GetSystemTimeAsFileTime(&time);
    return (((int64_t)time.dwHighDateTime << 32) | time.dwLowDateTime) * 100L;
#endif
}

static void nsleep(uint64_t nanoseconds)
{
#ifndef _WIN32
    struct timespec sleep = {0, nanoseconds};
    nanosleep(&sleep, NULL);
#else
    HANDLE timer;
    LARGE_INTEGER time;
    timer = CreateWaitableTimer(NULL, true, NULL);
    time.QuadPart = -(nanoseconds / 100L);
    SetWaitableTimer(timer, &time, 0, NULL, NULL, false);
    WaitForSingleObject(timer, INFINITE);
    CloseHandle(timer);
#endif
}

bool GB_timing_sync_turbo(GB_gameboy_t *gb)
{
#ifndef GB_DISABLE_DEBUGGER
    if (unlikely(gb->backstep_instructions)) return false;
#endif
    if (!gb->turbo_dont_skip) {
        int64_t nanoseconds = get_nanoseconds();
        if (nanoseconds <= gb->last_render + 1000000000 / 60) {
            return true;
        }
        gb->last_render = nanoseconds;
    }
    return false;
}

void GB_timing_sync(GB_gameboy_t *gb)
{
#ifndef GB_DISABLE_DEBUGGER
    if (unlikely(gb->backstep_instructions)) return;
#endif
    GB_ff_sync_run_cycles(gb);
    /* Prevent syncing if not enough time has passed.*/
    if (gb->cycles_since_last_sync < LCDC_PERIOD / 3) return;

    unsigned target_clock_rate;
    if (gb->turbo) {
        if (gb->turbo_cap_multiplier) {
            target_clock_rate = GB_get_clock_rate(gb) * gb->turbo_cap_multiplier;
        }
        else {
            gb->cycles_since_last_sync = 0;
            if (gb->update_input_hint_callback) {
                gb->update_input_hint_callback(gb);
            }
            return;
        }
    }
    else {
        target_clock_rate = GB_get_clock_rate(gb);
    }
    
    uint64_t target_nanoseconds = gb->cycles_since_last_sync * 1000000000LL / 2 / target_clock_rate; /* / 2 because we use 8MHz units */
    int64_t nanoseconds = get_nanoseconds();
    int64_t time_to_sleep = target_nanoseconds + gb->last_sync - nanoseconds;
    if (time_to_sleep > 0 && time_to_sleep < LCDC_PERIOD * 1200000000LL / target_clock_rate) { // +20% to be more forgiving
        nsleep(time_to_sleep);
        gb->last_sync += target_nanoseconds;
    }
    else {
        if (time_to_sleep < 0 && -time_to_sleep < LCDC_PERIOD * 1200000000LL / target_clock_rate) {
            // We're running a bit too slow, but the difference is small enough,
            // just skip this sync and let it even out
            return;
        }
        gb->last_sync = nanoseconds;
    }

    gb->cycles_since_last_sync = 0;
    if (gb->update_input_hint_callback) {
        gb->update_input_hint_callback(gb);
    }
}
#else

bool GB_timing_sync_turbo(GB_gameboy_t *gb)
{
    return false;
}

void GB_timing_sync(GB_gameboy_t *gb)
{
#ifndef GB_DISABLE_DEBUGGER
    if (unlikely(gb->backstep_instructions)) return;
#endif
    GB_ff_sync_run_cycles(gb);
    if (gb->cycles_since_last_sync < LCDC_PERIOD / 3) return;
    gb->cycles_since_last_sync = 0;

    gb->cycles_since_last_sync = 0;
    if (gb->update_input_hint_callback) {
        gb->update_input_hint_callback(gb);
    }
    return;
}

#endif

#define IR_DECAY 23000
#define IR_NOISE 2048
#define IR_WARMUP 32000
#define IR_DECAY_MAX (IR_DECAY + IR_NOISE + IR_DECAY)
#define IR_WARMUP_MAX (IR_WARMUP + IR_NOISE)

static uint16_t ir_noise(GB_gameboy_t *gb)
{
    uint16_t noise = (((9 + gb->div_counter) * 127) ^ ((gb->display_cycles) * 137));
    noise >>= 3;
    noise %= IR_NOISE;
    return noise;
}

static void ir_run(GB_gameboy_t *gb, uint32_t cycles)
{
    /* TODO: the way this thing works makes the CGB IR port behave inaccurately when used together with HUC1/3 IR ports*/
    if ((gb->model > GB_MODEL_CGB_E || !gb->cgb_mode) && gb->cartridge_type->mbc_type != GB_HUC1 && gb->cartridge_type->mbc_type != GB_HUC3) return;
    bool is_sensing = (gb->io_registers[GB_IO_RP] & 0xC0) == 0xC0 ||
                       (gb->cartridge_type->mbc_type == GB_HUC1 && gb->huc1.ir_mode) ||
                       (gb->cartridge_type->mbc_type == GB_HUC3 && gb->huc3.mode == 0xE);

    /* Fast path: not sensing and fully decayed is a fixed point of the logic below */
    if (likely(!is_sensing && gb->ir_warmup == 0 && gb->ir_decay == 0)) {
        gb->effective_ir_input = false;
        return;
    }

    bool input = (gb->infrared_input || gb->cart_ir || (gb->io_registers[GB_IO_RP] & 1));
    if (is_sensing) {
        gb->ir_warmup += cycles;
        if (gb->ir_warmup > IR_WARMUP_MAX) {
            gb->ir_warmup = IR_WARMUP_MAX;
        }
    }
    else {
        gb->ir_warmup -= cycles;
        if (gb->ir_warmup < 0) {
            gb->ir_warmup = 0;
        }
        input = false;
    }
    
    if (gb->ir_warmup < IR_WARMUP) {
        input = false; // Not ready to sense yet
    }
    else if (gb->ir_warmup != IR_WARMUP_MAX) {
        input &= ir_noise(gb) < gb->ir_warmup - IR_WARMUP;
    }
    
    if (input) {
        gb->ir_decay += cycles;
        if (gb->ir_decay > IR_DECAY_MAX) {
            gb->ir_decay = IR_DECAY_MAX;
        }
    }
    else {
        gb->ir_decay -= cycles;
        if (gb->ir_decay < 0) {
            gb->ir_decay = 0;
        }
    }
    
    if (gb->ir_decay >= IR_DECAY && gb->ir_decay < IR_DECAY + IR_NOISE) {
        input &= ir_noise(gb) > gb->ir_decay - IR_DECAY;
    }
    else if (gb->ir_decay >= IR_DECAY + IR_NOISE) {
        input = false;
    }
    
    gb->effective_ir_input = input;
}

static void advance_tima_state_machine(GB_gameboy_t *gb)
{
    if (gb->tima_reload_state == GB_TIMA_RELOADED) {
        gb->tima_reload_state = GB_TIMA_RUNNING;
    }
    else if (gb->tima_reload_state == GB_TIMA_RELOADING) {
        gb->io_registers[GB_IO_IF] |= 4;
        gb->tima_reload_state = GB_TIMA_RELOADED;
    }
}

static void increase_tima(GB_gameboy_t *gb)
{
    gb->io_registers[GB_IO_TIMA]++;
    if (gb->io_registers[GB_IO_TIMA] == 0) {
        gb->io_registers[GB_IO_TIMA] = gb->io_registers[GB_IO_TMA];
        gb->tima_reload_state = GB_TIMA_RELOADING;
    }
}

static void printer_run(GB_gameboy_t *gb, uint8_t cycles)
{
    if (gb->printer_callback || gb->printer_done_callback || gb->accessory == GB_ACCESSORY_PRINTER) {
        gb->printer.cycle_counter += cycles;
        unsigned ticks = gb->printer.cycle_counter / 512;
        gb->printer.cycle_counter %= 512;
        if (unlikely((gb->printer.command_state || gb->printer.bits_received))) {
            gb->printer.idle_time += ticks;
        }
        if (unlikely(gb->printer.time_remaining)) {
            if (gb->printer.time_remaining <= ticks) {
                gb->printer.time_remaining = 0;
                if (gb->printer_done_callback) {
                    gb->printer_done_callback(gb);
                }
            }
            else {
                gb->printer.time_remaining -= ticks;
            }
        }
    }
}

void GB_serial_master_edge(GB_gameboy_t *gb)
{
    
    gb->serial_master_clock ^= true;
    
    if (!gb->serial_master_clock && (gb->io_registers[GB_IO_SC] & 0x81) == 0x81) {
        gb->serial_count++;
        if (gb->serial_count == 8) {
            gb->serial_count = 0;
            gb->io_registers[GB_IO_SC] &= ~0x80;
            gb->io_registers[GB_IO_IF] |= 8;
        }
        
        gb->io_registers[GB_IO_SB] <<= 1;
        
        if (gb->serial_transfer_bit_end_callback) {
            gb->io_registers[GB_IO_SB] |= gb->serial_transfer_bit_end_callback(gb);
        }
        else {
            gb->io_registers[GB_IO_SB] |= 1;
        }
        
        if (gb->serial_count) {
            /* Still more bits to send */
            if (gb->serial_transfer_bit_start_callback) {
                gb->serial_transfer_bit_start_callback(gb, gb->io_registers[GB_IO_SB] & 0x80);
            }
        }
        
    }
}


static inline __attribute__((always_inline)) void set_internal_div_counter(GB_gameboy_t *gb, uint16_t value);

void GB_set_internal_div_counter(GB_gameboy_t *gb, uint16_t value)
{
    set_internal_div_counter(gb, value);
}

static inline __attribute__((always_inline)) void set_internal_div_counter(GB_gameboy_t *gb, uint16_t value)
{
    /* TIMA increases when a specific high-bit becomes a low-bit. */
    uint16_t triggers = gb->div_counter & ~value;
    if ((gb->io_registers[GB_IO_TAC] & 4) && unlikely(triggers & TAC_TRIGGER_BITS[gb->io_registers[GB_IO_TAC] & 3])) {
        increase_tima(gb);
    }
    
    if (unlikely(triggers & gb->serial_mask)) {
        GB_serial_master_edge(gb);
    }
    
    /* TODO: Can switching to double speed mode trigger an event? */
    uint16_t apu_bit = gb->cgb_double_speed? 0x2000 : 0x1000;
    if (unlikely(triggers & apu_bit)) {
        GB_apu_div_event(gb);
    }
    else {
        uint16_t secondary_triggers = ~gb->div_counter & value;
        if (unlikely(secondary_triggers & apu_bit)) {
            GB_apu_div_secondary_event(gb);
        }
    }
    gb->div_counter = value;
}

static void timers_run(GB_gameboy_t *gb, uint8_t cycles)
{
    if (gb->stopped) {
        if (GB_is_cgb(gb)) {
            gb->apu.apu_cycles += 1 << !gb->cgb_double_speed;
        }
        gb->apu_output.sample_cycles += (gb->apu_output.sample_rate << !gb->cgb_double_speed) << 1;
        return;
    }
    
    GB_STATE_MACHINE(gb, div, cycles, 1) {
        GB_STATE(gb, div, 1);
        GB_STATE(gb, div, 2);
    }
    
    GB_SLEEP(gb, div, 1, 3);
    while (true) {
        advance_tima_state_machine(gb);
        set_internal_div_counter(gb, gb->div_counter + 4);
        gb->apu.apu_cycles += 1 << !gb->cgb_double_speed;
        gb->apu_output.sample_cycles += (gb->apu_output.sample_rate << !gb->cgb_double_speed) << 1;
        GB_SLEEP(gb, div, 2, 4);
        if (unlikely(gb->apu.pending_envelope_tick)) {
            GB_apu_delayed_envelope_tick(gb);
        }
    }
}

void GB_set_rtc_mode(GB_gameboy_t *gb, GB_rtc_mode_t mode)
{
    GB_ff_invalidate(gb);
    if (gb->rtc_mode != mode) {
        gb->rtc_mode = mode;
        gb->rtc_cycles = 0;
        gb->last_rtc_second = time(NULL);
    }
}


void GB_set_rtc_multiplier(GB_gameboy_t *gb, double multiplier)
{
    GB_ff_invalidate(gb);
    if (multiplier == 1) {
        gb->rtc_second_length = 0;
        return;
    }
    
    gb->rtc_second_length = GB_get_unmultiplied_clock_rate(gb) * 2 * multiplier;
}

void GB_rtc_set_time(GB_gameboy_t *gb, uint64_t current_time)
{
    if (gb->cartridge_type->mbc_type == GB_HUC3) {
        while (gb->last_rtc_second / 60 < current_time / 60) {
            gb->last_rtc_second += 60;
            gb->huc3.minutes++;
            if (gb->huc3.minutes == 60 * 24) {
                gb->huc3.days++;
                gb->huc3.minutes = 0;
            }
        }
        return;
    }
    
    bool running = false;
    if (gb->cartridge_type->mbc_type == GB_TPP1) {
        running = gb->tpp1_mr4 & 0x4;
    }
    else {
        running = (gb->rtc_real.high & 0x40) == 0;
    }
    
    if (!running) return;
    
    while (gb->last_rtc_second + 60 * 60 * 24 < current_time) {
        gb->last_rtc_second += 60 * 60 * 24;
        if (gb->cartridge_type->mbc_type == GB_TPP1) {
            if (++gb->rtc_real.tpp1.weekday == 7) {
                gb->rtc_real.tpp1.weekday = 0;
                if (++gb->rtc_real.tpp1.weeks == 0) {
                    gb->tpp1_mr4 |= 8; /* Overflow bit */
                }
            }
        }
        else if (++gb->rtc_real.days == 0) {
            if (gb->rtc_real.high & 1) { /* Bit 8 of days*/
                gb->rtc_real.high |= 0x80; /* Overflow bit */
            }
            
            gb->rtc_real.high ^= 1;
        }
    }
    
    while (gb->last_rtc_second < current_time) {
        gb->last_rtc_second++;
        if (++gb->rtc_real.seconds != 60) continue;
        gb->rtc_real.seconds = 0;
        
        if (++gb->rtc_real.minutes != 60) continue;
        gb->rtc_real.minutes = 0;
        
        if (gb->cartridge_type->mbc_type == GB_TPP1) {
            if (++gb->rtc_real.tpp1.hours != 24) continue;
            gb->rtc_real.tpp1.hours = 0;
            if (++gb->rtc_real.tpp1.weekday != 7) continue;
            gb->rtc_real.tpp1.weekday = 0;
            if (++gb->rtc_real.tpp1.weeks == 0) {
                gb->tpp1_mr4 |= 8; /* Overflow bit */
            }
        }
        else {
            if (++gb->rtc_real.hours != 24) continue;
            gb->rtc_real.hours = 0;
            
            if (++gb->rtc_real.days != 0) continue;
            
            if (gb->rtc_real.high & 1) { /* Bit 8 of days*/
                gb->rtc_real.high |= 0x80; /* Overflow bit */
            }
            
            gb->rtc_real.high ^= 1;
        }
    }
}

static void rtc_run(GB_gameboy_t *gb, uint8_t cycles)
{
    if (likely(gb->cartridge_type->mbc_type != GB_HUC3 && !gb->cartridge_type->has_rtc)) return;
    gb->rtc_cycles += cycles;
    time_t current_time = 0;
    uint32_t rtc_second_length = unlikely(gb->rtc_second_length)? gb->rtc_second_length : GB_get_unmultiplied_clock_rate(gb) * 2;
    
    switch (gb->rtc_mode) {
        case GB_RTC_MODE_SYNC_TO_HOST:
            // Sync in a 1/32s resolution
            if (gb->rtc_cycles < GB_get_unmultiplied_clock_rate(gb) / 16) return;
            gb->rtc_cycles -= GB_get_unmultiplied_clock_rate(gb) / 16;
            current_time = time(NULL);
            break;
        case GB_RTC_MODE_ACCURATE:
            if (gb->cartridge_type->mbc_type != GB_HUC3 && (gb->rtc_real.high & 0x40)) {
                gb->rtc_cycles -= cycles;
                return;
            }
            if (gb->rtc_cycles < rtc_second_length) return;
            gb->rtc_cycles -= rtc_second_length;
            current_time = gb->last_rtc_second + 1;
            break;
    }

    GB_rtc_set_time(gb, current_time);
}

static void camera_run(GB_gameboy_t *gb, uint8_t cycles)
{
    /* Do we have a camera? */
    if (likely(gb->cartridge_type->mbc_type != GB_CAMERA)) return;

    /* The camera mapper uses the PHI pin to clock itself */

    /* PHI does not run in halt nor stop mode */
    if (unlikely(gb->halted || gb->stopped)) return;

    /* Only every other PHI is used (as the camera wants a 512KiHz clock) */
    gb->camera_alignment += cycles;

    /* Is the camera processing an image? */
    if (likely(gb->camera_countdown == 0)) return;

    gb->camera_countdown -= cycles;
    if (gb->camera_countdown <= 0) {
        gb->camera_countdown = 0;
        GB_camera_updated(gb);
    }
}


/* Running fast-forward.
   A call to GB_advance_cycles usually changes nothing but counters: no unit reaches an event. The
   budget is a conservative count of cycles (GB_advance_cycles units) for which that is provably
   true given the current state; calls within the budget apply the counter updates directly
   (advance_cycles_fast) and skip the units, except the PPU. The budget is recomputed after every full call, and
   GB_ff_invalidate resets it wherever state it depends on can change (memory writes outside
   WRAM/HRAM, every non-trivial APU/DMA run, VBlank (user callbacks), HALT fast-forward, STOP,
   reset, state load, configuration setters). A budget that is too small is always safe: the full call runs.
   Most calls past the budget only pass its APU limits (a sample is due). ff_apu_slack is how many cycles
   later the first other limit comes; within it, advance_cycles_apu runs instead of the full call, and
   usually only recomputes the APU limits. */

/* The APU's part of the budget: given how many cycles the other limits allow, sets ff_apu_slack and
   returns the budget. */
static inline __attribute__((always_inline)) uint32_t ff_limit_to_apu(GB_gameboy_t *gb, uint32_t event_budget)
{
    gb->ff_apu_slack = 0;
    if (GB_apu_flags_need_run(gb)) return 0;
    /* GB_apu_run(gb, false) must stay an early-out */
    if (gb->apu_output.cycles_since_render > gb->apu_output.max_cycles_per_sample) return 0;
    const uint32_t max_cycles = gb->apu_output.max_cycles_per_sample - gb->apu_output.cycles_since_render;
    const uint16_t apu_cycles0 = gb->apu.apu_cycles;
    const unsigned sample_cycles0 = gb->apu_output.sample_cycles;
    const unsigned clock_rate = gb->clock_rate;
    if (apu_cycles0 >= max_cycles || sample_cycles0 >= clock_rate) return 0;
    
    uint32_t max_ticks = (max_cycles - 1 - apu_cycles0) >> !gb->cgb_double_speed;
    if (max_ticks > 0x3FFF) max_ticks = 0x3FFF; // The most the other limits allow
    const uint32_t left = clock_rate - 1 - sample_cycles0;
    if ((uint64_t)max_ticks * gb->ff_sample_increment > left) { // Usually false, and cheaper than the division
        max_ticks = left / gb->ff_sample_increment;
    }
    /* Ticks after c cycles = ceil((div_cycles + c) / 4) when positive */
    const uint32_t budget = max_ticks * 4 - gb->div_cycles;
    if (budget >= event_budget) return event_budget;
    gb->ff_apu_slack = event_budget - budget;
    return budget;
}

static uint32_t ff_compute_budget(GB_gameboy_t *gb)
{
    GB_ff_sync(gb);
    gb->ff_halt_budget = 0;
    gb->ff_apu_slack = 0;
    if (gb->speed_switch_countdown | gb->speed_switch_freeze | gb->stopped) return 0;
    if (gb->speed_switch_halt_countdown < 0) return 0;
    if (!gb->joypad_is_stable | gb->inputs_changed) return 0; // GB_joypad_run must stay an early-out; setters invalidate
    if (gb->printer_callback || gb->printer_done_callback || gb->accessory == GB_ACCESSORY_PRINTER) return 0;
    if (gb->apu_output.output_file && gb->apu_output.output_format == GB_AUDIO_FORMAT_VGM) return 0;
    if (gb->cartridge_type->mbc_type == GB_CAMERA) return 0;
    if (gb->dma_current_dest != 0xA1) return 0; // GB_dma_run must stay an early-out
    if (gb->tima_reload_state != GB_TIMA_RUNNING || gb->div_state != 2 || gb->apu.pending_envelope_tick) return 0;
    
    const bool double_speed = gb->cgb_double_speed;
    uint32_t budget = UINT32_MAX;
    
    /* ir_run must stay at its fixed point */
    bool ir_active = !((gb->model > GB_MODEL_CGB_E || !gb->cgb_mode) &&
                       gb->cartridge_type->mbc_type != GB_HUC1 && gb->cartridge_type->mbc_type != GB_HUC3);
    if (ir_active) {
        bool is_sensing = (gb->io_registers[GB_IO_RP] & 0xC0) == 0xC0 ||
                          (gb->cartridge_type->mbc_type == GB_HUC1 && gb->huc1.ir_mode) ||
                          (gb->cartridge_type->mbc_type == GB_HUC3 && gb->huc3.mode == 0xE);
        if (is_sensing || gb->ir_warmup || gb->ir_decay) return 0;
        if (gb->effective_ir_input) return 0; // Calls within the budget do not clear it
    }
    
    /* rtc_run must not reach a second (or a host sync point) */
    bool rtc_running = false;
    if (gb->cartridge_type->mbc_type == GB_HUC3 || gb->cartridge_type->has_rtc) {
        uint32_t limit;
        if (gb->rtc_mode == GB_RTC_MODE_SYNC_TO_HOST) {
            limit = GB_get_unmultiplied_clock_rate(gb) / 16;
            rtc_running = true;
        }
        else if (gb->rtc_mode == GB_RTC_MODE_ACCURATE) {
            limit = unlikely(gb->rtc_second_length)? gb->rtc_second_length : GB_get_unmultiplied_clock_rate(gb) * 2;
            rtc_running = !(gb->cartridge_type->mbc_type != GB_HUC3 && (gb->rtc_real.high & 0x40));
        }
        else {
            return 0;
        }
        if (rtc_running) {
            if (gb->rtc_cycles >= limit) return 0;
            uint32_t b = (limit - 1 - gb->rtc_cycles) >> !double_speed;
            if (b < budget) budget = b;
        }
    }
    
    /* timers_run: DIV ticks (4-cycle steps of its state machine) must not raise an event.
       Ticks are 1-based; an event on tick s allows s - 1 ticks. */
    const int32_t div_cycles0 = gb->div_cycles;
    if (div_cycles0 > 0) return 0;
    const uint32_t div0 = gb->div_counter;
    const uint16_t apu_bit = double_speed? 0x2000 : 0x1000;
    const uint16_t tima_bit = (gb->io_registers[GB_IO_TAC] & 4)? TAC_TRIGGER_BITS[gb->io_registers[GB_IO_TAC] & 3] : 0;
    const uint16_t serial_mask = gb->serial_mask;
    uint32_t max_ticks = 0x3FFF; // Keeps the ticks GB_ff_sync applies at once below 0x4000
#define FIRST_CROSSING(m) (((m) - (div0 & ((m) - 1)) + 3) >> 2) // First tick whose DIV value crosses a multiple of m (a power of 2)
    { // APU DIV events (either edge of apu_bit)
        uint32_t t = FIRST_CROSSING(apu_bit);
        if (t - 1 < max_ticks) max_ticks = t - 1;
    }
    if (tima_bit) { // TIMA overflow starts the reload sequence
        uint32_t t = FIRST_CROSSING(tima_bit * 2) + (0xFF - gb->io_registers[GB_IO_TIMA]) * (tima_bit >> 1);
        if (t - 1 < max_ticks) max_ticks = t - 1;
    }
    if (serial_mask && (gb->io_registers[GB_IO_SC] & 0x81) == 0x81) { // Any serial edge during a transfer
        uint32_t t = FIRST_CROSSING(serial_mask * 2);
        if (t - 1 < max_ticks) max_ticks = t - 1;
    }
#undef FIRST_CROSSING
    {
        /* Ticks after c cycles = ceil((div_cycles0 + c) / 4) when positive */
        uint32_t b = max_ticks * 4 - div_cycles0;
        if (b < budget) budget = b;
    }
    
    /* Values advance_cycles_fast needs; they cannot change without an invalidation */
    gb->ff_tima_shift = tima_bit? __builtin_ctz(tima_bit) + 1 : 31;
    gb->ff_serial_shift = serial_mask? __builtin_ctz(serial_mask) + 1 : 31;
    gb->ff_sample_increment = (gb->apu_output.sample_rate << !double_speed) << 1;
    gb->ff_ir_active = ir_active;
    gb->ff_rtc_running = rtc_running;
    gb->ff_display_limit = GB_display_wake_limit(gb);
    budget = ff_limit_to_apu(gb, budget);
    if (unlikely(gb->speed_switch_halt_countdown)) {
        /* The halt after a speed switch: only GB_halt_fast_forward (see ff_apply_calls) advances
           the countdown; it must not reach 0 within the budget */
        uint32_t b = gb->speed_switch_halt_countdown - 1;
        gb->ff_halt_budget = budget < b? budget : b;
        gb->ff_apu_slack = 0;
        return 0;
    }
    return budget;
}

/* Applies what calls within the budget deferred (see GB_ff_sync). The DIV ticks all end at the
   current DIV value; the budget keeps them below 0x4000 and keeps TIMA and the APU counters from
   overflowing, and nothing the cached shifts, the sample increment, LCDC, the rumble strength or
   the RTC state depend on changes within it. */
void GB_ff_flush(GB_gameboy_t *gb)
{
    const uint32_t calls = gb->ff_calls, ticks = gb->ff_ticks, elapsed = gb->ff_elapsed;
    if (ticks) {
        uint32_t div0 = (uint16_t)(gb->div_counter - (ticks << 2));
        uint32_t div1 = div0 + (ticks << 2); // Not wrapped
        gb->io_registers[GB_IO_TIMA] += (div1 >> gb->ff_tima_shift) - (div0 >> gb->ff_tima_shift);
        gb->serial_master_clock ^= ((div1 >> gb->ff_serial_shift) - (div0 >> gb->ff_serial_shift)) & 1;
        gb->apu.apu_cycles += ticks << !gb->cgb_double_speed;
        gb->apu_output.sample_cycles += ticks * gb->ff_sample_increment;
    }
    gb->apu.pcm_mask[0] = gb->apu.pcm_mask[1] = 0xFF;
    if (likely(gb->io_registers[GB_IO_LCDC] & GB_LCDC_ENABLE)) {
        gb->double_speed_alignment += elapsed;
    }
    GB_ff_sync_run_cycles(gb);
    gb->rumble_on_cycles += calls * (gb->rumble_strength & 3);
    gb->rumble_off_cycles += calls * ((gb->rumble_strength & 3) ^ 3);
    GB_ff_sync_display(gb);
    if (unlikely(gb->ff_rtc_running)) {
        gb->rtc_cycles += elapsed;
    }
    gb->ff_calls = gb->ff_ticks = gb->ff_elapsed = gb->ff_run_mark = gb->ff_display_mark = 0;
}

/* The effects of a GB_advance_cycles call within the budget on everything but the APU and the PPU.
   Returns the cycles in 8MHz units. */
static inline __attribute__((always_inline)) unsigned advance_counters(GB_gameboy_t *gb, uint8_t cycles)
{
    gb->ff_budget -= cycles;
    gb->dma_cycles = cycles;
    
    /* timers_run; the counters that follow from the ticks are updated by GB_ff_sync */
    int32_t div_cycles = gb->div_cycles + cycles;
    if (div_cycles > 0) {
        uint32_t ticks = (div_cycles + 3) >> 2;
        div_cycles -= ticks << 2;
        gb->div_counter += ticks << 2;
        gb->ff_ticks += ticks;
    }
    gb->div_cycles = div_cycles;
    
#ifndef GB_DISABLE_DEBUGGER
    gb->debugger_ticks += cycles;
#endif
    unsigned shifted = (unsigned)cycles << !gb->cgb_double_speed;
#ifndef GB_DISABLE_DEBUGGER
    gb->absolute_debugger_ticks += shifted;
    *((gb->halted || gb->stopped)? &gb->current_frame_idle_cycles : &gb->current_frame_busy_cycles) += shifted;
    *((gb->halted || gb->stopped)? &gb->current_second_idle_cycles : &gb->current_second_busy_cycles) += shifted;
#endif
    /* pcm_mask, double_speed_alignment, the sync and rumble counters and rtc_cycles follow from
       these (GB_ff_sync); ir_run would only clear effective_ir_input, which the budget requires
       to be clear already */
    gb->ff_calls++;
    gb->ff_elapsed += shifted;
    if (unlikely(gb->data_bus_decay_countdown)) {
        if (gb->data_bus_decay_countdown <= shifted) {
            gb->data_bus_decay_countdown = 0;
            gb->data_bus = 0xFF;
        }
        else {
            gb->data_bus_decay_countdown -= shifted;
        }
    }
    return shifted;
}

/* Exactly the effects of a GB_advance_cycles call within the budget. The PPU is not part of the
   budget: GB_display_run runs as usual (it has its own sleeping fast path). Nothing the budget
   depends on is changed by the PPU, except through user callbacks, which invalidate. */
static inline __attribute__((always_inline)) void advance_cycles_fast(GB_gameboy_t *gb, uint8_t cycles)
{
    const unsigned shifted = advance_counters(gb, cycles);
    /* GB_display_run(gb, shifted, false); the budget guarantees the conditions of
       GB_display_run_is_trivial other than the wake limit */
#ifdef GB_FF_CHECK
    if ((gb->display_cycles + (int32_t)shifted < gb->ff_display_limit) && !GB_display_run_is_trivial(gb, shifted)) {
        fprintf(stderr, "FF_CHECK: PPU wake limit too large\n"); __builtin_trap();
    }
#endif
    if (likely(gb->display_cycles + (int32_t)shifted < gb->ff_display_limit)) {
        GB_display_run_trivial_eager(gb, shifted); // The rest follows from ff_elapsed (GB_ff_sync_display)
    }
    else {
        gb->ff_display_mark += shifted; // GB_display_run accounts for this call's cycles itself
        GB_display_run_wake(gb, shifted); // GB_display_run(gb, shifted, false) past the cached limit
        gb->ff_display_limit = GB_display_wake_limit(gb);
    }
}

/* Exactly the effects of a GB_advance_cycles call that only passes the budget's APU limits: as
   advance_cycles_full, without the units that the other limits keep idle. Also sets the next budget. */
static noinline void advance_cycles_apu(GB_gameboy_t *gb, uint8_t cycles)
{
    const uint32_t event_budget = gb->ff_budget + gb->ff_apu_slack - cycles;
    const unsigned shifted = advance_counters(gb, cycles);
    gb->ff_display_mark += shifted; // The PPU accounts for this call's cycles itself
    GB_ff_sync(gb);
    
    /* apu_run_full invalidates the budget once, when it starts. Any more, and a user callback changed
       something. */
    uint32_t invalidations = gb->ff_invalidations;
    GB_apu_run(gb, false);
    if (likely(gb->ff_invalidations - invalidations <= 1)) {
        invalidations = gb->ff_invalidations;
        /* The cached PPU wake limit still holds */
        if (gb->display_cycles + (int32_t)shifted < gb->ff_display_limit) {
            GB_display_run_trivial(gb, shifted);
        }
        else {
            GB_display_run_wake(gb, shifted);
            gb->ff_display_limit = GB_display_wake_limit(gb);
        }
        if (likely(gb->ff_invalidations == invalidations)) {
            /* The other limits did not change, they only came closer */
            gb->ff_budget = ff_limit_to_apu(gb, event_budget);
            gb->ff_stale = false;
#ifdef GB_FF_CHECK
            const uint32_t budget = gb->ff_budget, slack = gb->ff_apu_slack;
            const int32_t display_limit = gb->ff_display_limit;
            const uint32_t full_budget = ff_compute_budget(gb);
            if (budget > full_budget || budget + slack > full_budget + gb->ff_apu_slack || display_limit != gb->ff_display_limit) {
                fprintf(stderr, "FF_CHECK: budget after an APU run too large\n"); __builtin_trap();
            }
            gb->ff_apu_slack = slack;
#endif
            return;
        }
    }
    else {
        GB_display_run(gb, shifted, false);
    }
    GB_dma_run(gb);
    gb->ff_stale = false;
    gb->ff_budget = ff_compute_budget(gb);
}

static void advance_cycles_full(GB_gameboy_t *gb, uint8_t cycles);

void GB_advance_cycles(GB_gameboy_t *gb, uint8_t cycles)
{
    if (likely(cycles <= gb->ff_budget)) {
        advance_cycles_fast(gb, cycles);
        return;
    }
    if (gb->ff_stale) {
        gb->ff_stale = false;
        gb->ff_budget = ff_compute_budget(gb);
        if (cycles <= gb->ff_budget) {
            advance_cycles_fast(gb, cycles);
            return;
        }
    }
    if (likely(cycles <= gb->ff_budget + gb->ff_apu_slack)) {
        advance_cycles_apu(gb, cycles);
        return;
    }
    advance_cycles_full(gb, cycles);
    gb->ff_stale = false;
    gb->ff_budget = ff_compute_budget(gb);
}

static noinline void advance_cycles_full(GB_gameboy_t *gb, uint8_t cycles)
{
    GB_ff_sync(gb);
    if (unlikely(gb->speed_switch_countdown)) {
        if (gb->speed_switch_countdown == cycles) {
            gb->cgb_double_speed ^= true;
            gb->speed_switch_countdown = 0;
        }
        else if (gb->speed_switch_countdown > cycles) {
            gb->speed_switch_countdown -= cycles;
        }
        else {
            uint8_t old_cycles = gb->speed_switch_countdown;
            cycles -= old_cycles;
            gb->speed_switch_countdown = 0;
            GB_advance_cycles(gb, old_cycles);
            GB_ff_sync(gb);
            gb->cgb_double_speed ^= true;
        }
    }
    gb->apu.pcm_mask[0] = gb->apu.pcm_mask[1] = 0xFF; // Sort of hacky, but too many cross-component interactions to do it right
    // Affected by speed boost
    gb->dma_cycles = cycles;

    timers_run(gb, cycles);
    camera_run(gb, cycles);

    if (unlikely(gb->speed_switch_halt_countdown)) {
        gb->speed_switch_halt_countdown -= cycles;
        if (gb->speed_switch_halt_countdown <= 0) {
            gb->speed_switch_halt_countdown = 0;
            gb->halted = false;
        }
    }
        
#ifndef GB_DISABLE_DEBUGGER
    gb->debugger_ticks += cycles;
#endif
    
    if (gb->speed_switch_freeze) {
        if (gb->speed_switch_freeze >= cycles) {
            gb->speed_switch_freeze -= cycles;
            return;
        }
        cycles -= gb->speed_switch_freeze;
        gb->speed_switch_freeze = 0;
    }

    if (unlikely(!gb->cgb_double_speed)) {
        cycles <<= 1;
    }

    if (unlikely(gb->printer_callback || gb->printer_done_callback || gb->accessory == GB_ACCESSORY_PRINTER)) {
        printer_run(gb, cycles);
    }
    
#ifndef GB_DISABLE_DEBUGGER
    gb->absolute_debugger_ticks += cycles;
    *((gb->halted || gb->stopped)? &gb->current_frame_idle_cycles : &gb->current_frame_busy_cycles) += cycles;
    *((gb->halted || gb->stopped)? &gb->current_second_idle_cycles : &gb->current_second_busy_cycles) += cycles;
#endif
    
    // Not affected by speed boost
    if (likely(gb->io_registers[GB_IO_LCDC] & GB_LCDC_ENABLE)) {
        gb->double_speed_alignment += cycles;
    }
    gb->cycles_since_last_sync += cycles;
    gb->cycles_since_run += cycles;
    GB_apu_vgm_advance(gb, cycles);
    
    gb->rumble_on_cycles += gb->rumble_strength & 3;
    gb->rumble_off_cycles += (gb->rumble_strength & 3) ^ 3;
    
    if (unlikely(gb->data_bus_decay_countdown)) {
        if (gb->data_bus_decay_countdown <= cycles) {
            gb->data_bus_decay_countdown = 0;
            gb->data_bus = 0xFF;
        }
        else {
            gb->data_bus_decay_countdown -= cycles;
        }
    }
    
    GB_joypad_run(gb, cycles);
    GB_apu_run(gb, false);
    GB_display_run(gb, cycles, false);
    if (unlikely(!gb->stopped)) { // TODO: Verify what happens in STOP mode
        GB_dma_run(gb);
    }
    ir_run(gb, cycles);
    rtc_run(gb, cycles);
}

/* The effects of n GB_advance_cycles calls of `cycles` cycles each, all within the budget and none
   of them waking the PPU */
static void ff_apply_calls(GB_gameboy_t *gb, uint8_t cycles, uint32_t n)
{
    uint32_t total = cycles * n;
    if (unlikely(gb->speed_switch_halt_countdown)) {
        gb->ff_halt_budget -= total;
        gb->speed_switch_halt_countdown -= total; // Stays positive (see ff_compute_budget)
    }
    else {
        gb->ff_budget -= total;
    }
    gb->dma_cycles = cycles;
    
    /* timers_run */
    int32_t div_cycles = gb->div_cycles + total;
    if (div_cycles > 0) {
        uint32_t ticks = (div_cycles + 3) >> 2;
        div_cycles -= ticks << 2;
        gb->div_counter += ticks << 2;
        gb->ff_ticks += ticks;
    }
    gb->div_cycles = div_cycles;
    
    const unsigned shifted = (unsigned)cycles << !gb->cgb_double_speed; // Per call
    const uint32_t total_shifted = shifted * n;
#ifndef GB_DISABLE_DEBUGGER
    gb->debugger_ticks += total;
    gb->absolute_debugger_ticks += total_shifted;
    *((gb->halted || gb->stopped)? &gb->current_frame_idle_cycles : &gb->current_frame_busy_cycles) += total_shifted;
    *((gb->halted || gb->stopped)? &gb->current_second_idle_cycles : &gb->current_second_busy_cycles) += total_shifted;
#endif
    gb->ff_calls += n;
    gb->ff_elapsed += total_shifted;
    if (unlikely(gb->data_bus_decay_countdown)) {
        if (gb->data_bus_decay_countdown <= total_shifted) {
            gb->data_bus_decay_countdown = 0;
            gb->data_bus = 0xFF;
        }
        else {
            gb->data_bus_decay_countdown -= total_shifted;
        }
    }
    /* GB_display_run_trivial_eager, n times (the rest follows from ff_elapsed) */
    gb->wy_check_scheduled = false;
    gb->cycles_since_vblank_callback += n * (shifted / 2);
    gb->display_cycles += total_shifted;
}

/* HALT fast-forward.
   While the CPU is halted, each GB_cpu_run iteration calls GB_advance_cycles once (CGB, 4 cycles)
   or twice (DMG, 2 cycles each, sampling interrupts in between). As long as all of those calls stay
   within the running fast-forward budget (see GB_advance_cycles) and do not wake the PPU, no unit
   reaches an event and no interrupt can be raised, so whole iterations are applied at once.
   Returns the number of CPU iterations performed. */
unsigned GB_halt_fast_forward(GB_gameboy_t *gb)
{
    /* Conditions on the CPU side of a halted iteration */
    if (!gb->halted || gb->just_halted || gb->stopped || gb->ime_toggle || gb->pending_cycles) return 0;
    if (gb->interrupt_enable & gb->io_registers[GB_IO_IF] & 0x1F) return 0; // Would wake up
    if (gb->interrupt_enable & 0x10) return 0; // GB_cpu_run calls GB_timing_sync every iteration
    
    const bool cgb = GB_is_cgb(gb);
    const unsigned cycles_shift = cgb? 2 : 1;      // GB_advance_cycles is called with 1 << cycles_shift cycles
    const unsigned calls_shift = !cgb;             // 1 << calls_shift GB_advance_cycles calls per CPU iteration
    const unsigned shifted_shift = cycles_shift + !gb->cgb_double_speed;
    
    /* PPU: every call must satisfy display_cycles + shifted < ff_display_limit. Checked first, as
       it is the bound that most often allows nothing at all. */
    if (unlikely(gb->ff_stale)) {
        gb->ff_stale = false;
        gb->ff_budget = ff_compute_budget(gb);
    }
    int32_t room = gb->ff_display_limit - 1 - gb->display_cycles;
    if (room < (1 << (shifted_shift + calls_shift))) return 0;
    uint32_t n = (uint32_t)room >> shifted_shift;
    uint32_t budget_calls = (unlikely(gb->speed_switch_halt_countdown)? gb->ff_halt_budget : gb->ff_budget) >> cycles_shift;
    if (budget_calls < n) n = budget_calls;
    unsigned iterations = n >> calls_shift;
    if (!iterations) return 0;
#ifdef GB_FF_CHECK
    if (!GB_display_run_is_trivial(gb, (iterations << calls_shift) << shifted_shift)) {
        fprintf(stderr, "FF_CHECK: HALT fast-forward PPU wake limit too large\n"); __builtin_trap();
    }
#endif
    ff_apply_calls(gb, 1 << cycles_shift, iterations << calls_shift);
    return iterations;
}

/* 
   This glitch is based on the expected results of mooneye-gb rapid_toggle test.
   This glitch happens because how TIMA is increased, see GB_set_internal_div_counter.
   According to GiiBiiAdvance, GBC's behavior is different, but this was not tested or implemented.
*/
void GB_emulate_timer_glitch(GB_gameboy_t *gb, uint8_t old_tac, uint8_t new_tac)
{
    /* Glitch only happens when old_tac is enabled. */
    if (!(old_tac & 4)) return;

    unsigned old_clocks = TAC_TRIGGER_BITS[old_tac & 3];
    unsigned new_clocks = TAC_TRIGGER_BITS[new_tac & 3];

    /* The bit used for overflow testing must have been 1 */
    if (gb->div_counter & old_clocks) {
        /* And now either the timer must be disabled, or the new bit used for overflow testing be 0. */
        if (!(new_tac & 4) || !(gb->div_counter & new_clocks)) {
            increase_tima(gb);
        }
    }
}
