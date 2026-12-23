#pragma once
/* Internal fast-path predicates shared between units (speed patches, see speedup-notes.md).
   Each predicate is side-effect free and mirrors an early-out that already exists in the
   corresponding unit, so the common "nothing to do" case can be decided cheaply. */
#ifdef GB_INTERNAL
#include "gb.h"

/* Mirrors the early-out at the top of GB_apu_run's full body. */
static inline __attribute__((always_inline)) bool GB_apu_may_need_run(GB_gameboy_t *gb)
{
    return (gb->apu.apu_cycles + gb->apu_output.cycles_since_render >= gb->apu_output.max_cycles_per_sample) ||
           (gb->apu_output.sample_cycles >= gb->clock_rate) ||
           (gb->apu.square_sweep_calculate_countdown | gb->apu.channel_1_restart_hold | gb->apu.square_sweep_calculate_countdown_reload_timer) ||
           (gb->model <= GB_MODEL_CGB_E && (gb->apu.wave_channel.bugged_read_countdown || (gb->apu.wave_channel.enable && gb->apu.wave_channel.pulsed &&
                                         (!gb->apu.is_active[GB_WAVE] || gb->apu.noise_channel.dmg_delayed_start))));
}

/* The parts of GB_apu_may_need_run that do not depend on the cycle counters. */
static inline __attribute__((always_inline)) bool GB_apu_flags_need_run(GB_gameboy_t *gb)
{
    return (gb->apu.square_sweep_calculate_countdown | gb->apu.channel_1_restart_hold | gb->apu.square_sweep_calculate_countdown_reload_timer) ||
           (gb->model <= GB_MODEL_CGB_E && (gb->apu.wave_channel.bugged_read_countdown || (gb->apu.wave_channel.enable && gb->apu.wave_channel.pulsed &&
                                         (!gb->apu.is_active[GB_WAVE] || gb->apu.noise_channel.dmg_delayed_start))));
}

/* Calls within the running fast-forward budget (see GB_advance_cycles) only update what the next
   call or the PPU's wake check needs (DIV, display_cycles, ...) and count calls, DIV ticks and
   cycles. GB_ff_sync applies those to the counters that follow from them: TIMA, serial_master_clock,
   apu_cycles, sample_cycles, pcm_mask, double_speed_alignment, cycles_since_last_sync,
   cycles_since_run, the rumble counters, rtc_cycles and the PPU's frame_parity_ticks,
   wy_check_modulo and frame_repeat_countdown. It runs before anything else reads or changes them or
   what they depend on: memory accesses that may (GB_ff_read_needs_sync; writes invalidate), full
   GB_advance_cycles calls, budget computations, non-trivial APU runs, VBlank, STOP, state
   save/load/reset. GB_timing_sync and the PPU only need their own part (GB_ff_sync_run_cycles,
   GB_ff_sync_display). */
internal void GB_ff_flush(GB_gameboy_t *gb);
#define GB_ff_sync(gb) do { if (unlikely((gb)->ff_calls)) GB_ff_flush(gb); } while (0)

static inline __attribute__((always_inline)) void GB_ff_sync_run_cycles(GB_gameboy_t *gb)
{
    uint32_t elapsed = gb->ff_elapsed - gb->ff_run_mark;
    gb->ff_run_mark = gb->ff_elapsed;
    gb->cycles_since_last_sync += elapsed;
    gb->cycles_since_run += elapsed;
}

/* The deferred part of GB_display_run_trivial (see GB_display_run_trivial_eager) */
static inline __attribute__((always_inline)) void GB_ff_apply_display(GB_gameboy_t *gb, uint32_t cycles)
{
    gb->frame_parity_ticks += cycles;
    gb->wy_check_modulo += cycles;
    gb->frame_repeat_countdown = cycles < gb->frame_repeat_countdown? gb->frame_repeat_countdown - cycles : 0;
}

static inline __attribute__((always_inline)) void GB_ff_sync_display(GB_gameboy_t *gb)
{
    uint32_t elapsed = gb->ff_elapsed - gb->ff_display_mark;
    if (elapsed) {
        gb->ff_display_mark = gb->ff_elapsed;
        GB_ff_apply_display(gb, elapsed);
    }
}

/* The running fast-forward budget must be recomputed */
#define GB_ff_invalidate(gb) do { GB_ff_sync(gb); (gb)->ff_budget = 0; (gb)->ff_stale = true; (gb)->ff_invalidations++; } while (0)

/* Memory reads that may observe a counter GB_ff_sync applies: TIMA, the APU registers (including
   wave RAM) and PCM12/PCM34 */
static inline __attribute__((always_inline)) bool GB_ff_read_needs_sync(uint16_t addr)
{
    if (addr < 0xFF00 || addr >= 0xFF80) return false;
    uint8_t reg = addr;
    return reg == GB_IO_TIMA || (reg >= GB_IO_NR10 && reg <= GB_IO_WAV_END) || reg == GB_IO_PCM12 || reg == GB_IO_PCM34;
}

#define GB_FASTPATH_LINE_LENGTH 456 /* == LINE_LENGTH in display.c */

/* After display_cycles reaches `after`, the (non-forced) PPU state machine either keeps sleeping,
   or it is waiting at the mode 3 batch point and the batch is not complete yet. */
static inline __attribute__((always_inline)) bool GB_display_stays_asleep(GB_gameboy_t *gb, int32_t after)
{
    /* Mirrors GB_BATCHPOINT(gb, display, 3, mode3_batching_length) and GB_BATCHPOINT(gb, display, 5, 80):
       re-entering those states only re-tests the batch condition and returns. */
    return after <= 0 ||
           (gb->display_state == 3 && after < gb->mode3_batching_length * 2) ||
           (gb->display_state == 5 && after < 80 * 2);
}

/* Low enough for any display_cycles, but not so low that subtracting from it overflows */
#define GB_DISPLAY_WAKE_NOW (INT32_MIN / 2)

/* While the running budget is valid (so the PPU is not stopped), GB_display_run_is_trivial(gb, c)
   holds for display_cycles + c < GB_display_wake_limit(gb). (Writes that set wy_check_scheduled
   invalidate the budget, which recomputes the cached limit.) */
static inline __attribute__((always_inline)) int32_t GB_display_wake_limit(GB_gameboy_t *gb)
{
    /* The other conditions of GB_display_run_is_trivial (stopped is excluded by the budget) */
    if (!(gb->wy_triggered || !gb->wy_check_scheduled) || gb->delayed_glitch_hblank_interrupt) return GB_DISPLAY_WAKE_NOW;
    int32_t limit;
    if (gb->display_state == 3) limit = gb->mode3_batching_length * 2; // Never 0 in state 3
    else if (gb->display_state == 5) limit = 80 * 2;
    else limit = 1;
    if (gb->io_registers[GB_IO_LCDC] & GB_LCDC_ENABLE) {
        int32_t line_limit = GB_FASTPATH_LINE_LENGTH * 2 - gb->cycles_for_line * 2 + 1;
        if (line_limit < limit) limit = line_limit;
    }
    return limit;
}

/* True if GB_display_run(gb, cycles, false) would do nothing but advance counters
   (the PPU state machine keeps sleeping and none of the special cases apply). */
static inline __attribute__((always_inline)) bool GB_display_run_is_trivial(GB_gameboy_t *gb, unsigned cycles)
{
    return (gb->wy_triggered || !gb->wy_check_scheduled) &&
           !((gb->io_registers[GB_IO_LCDC] & GB_LCDC_ENABLE) && (signed)(gb->cycles_for_line * 2 + cycles + gb->display_cycles) > GB_FASTPATH_LINE_LENGTH * 2) &&
           !gb->delayed_glitch_hblank_interrupt &&
           !gb->stopped &&
           GB_display_stays_asleep(gb, gb->display_cycles + (int32_t)cycles);
}

/* The part of GB_display_run_trivial the running fast-forward applies per call */
static inline __attribute__((always_inline)) void GB_display_run_trivial_eager(GB_gameboy_t *gb, unsigned cycles)
{
    gb->wy_check_scheduled = false;
    gb->cycles_since_vblank_callback += cycles / 2;
    gb->display_cycles += cycles;
}

/* The side effects of GB_display_run(gb, cycles, false) when GB_display_run_is_trivial. */
static inline __attribute__((always_inline)) void GB_display_run_trivial(GB_gameboy_t *gb, unsigned cycles)
{
    gb->wy_check_scheduled = false;
    gb->cycles_since_vblank_callback += cycles / 2;
    gb->frame_parity_ticks += cycles;
    gb->wy_check_modulo += cycles;
    if (cycles < gb->frame_repeat_countdown) {
        gb->frame_repeat_countdown -= cycles;
    }
    else {
        gb->frame_repeat_countdown = 0;
    }
    gb->display_cycles += cycles;
}


/* Track A: inline fast path of GB_read_memory for the side-effect-free regions
   (ROM0/ROMX, WRAM, echo RAM below FE00, HRAM). Returns false when the generic path
   must run instead (DMA active, observers installed, boot ROM mapped, any other region).
   Mirrors GB_read_memory + read_rom/read_mbc_rom/read_ram/read_banked_ram/read_high_memory
   exactly, including the open-bus data_bus update. */
static inline __attribute__((always_inline)) bool GB_read_memory_fast(GB_gameboy_t *gb, uint16_t addr, uint8_t *out)
{
#ifndef GB_DISABLE_DEBUGGER
    if (unlikely(gb->n_watchpoints)) return false;
#endif
#ifndef GB_DISABLE_CHEATS
    if (unlikely(gb->cheat_enabled && gb->cheat_count)) return false;
#endif
    if (unlikely(gb->dma_current_dest != 0xA1 || gb->read_memory_callback)) return false;
    uint8_t data;
    if (likely(addr < 0x8000)) {
        if (addr < 0x4000) {
            if (unlikely(!gb->boot_rom_finished) &&
                (addr < 0x100 || (addr >= 0x200 && addr < 0x900 && gb->model >= GB_MODEL_CGB_0))) {
                data = gb->boot_rom[addr];
            }
            else {
                if (unlikely(!gb->rom_size)) return false;
                unsigned effective_address = (addr & 0x3FFF) + gb->mbc_rom0_bank * 0x4000;
                data = gb->rom[effective_address & (gb->rom_size - 1)];
            }
        }
        else {
            unsigned effective_address = (addr & 0x3FFF) + gb->mbc_rom_bank * 0x4000;
            data = gb->rom[effective_address & (gb->rom_size - 1)];
        }
    }
    else if (addr >= 0xC000) {
        if (addr >= 0xFE00) {
            if (addr < 0xFF80 || addr == 0xFFFF) return false;
            *out = gb->hram[addr - 0xFF80]; /* addr >= 0xFF00: no open-bus update */
            return true;
        }
        if (addr & 0x1000) {
            data = gb->ram[(addr & 0x0FFF) + gb->cgb_ram_bank * 0x1000]; /* DXXX, F000-FDFF */
        }
        else {
            data = gb->ram[addr & 0x0FFF]; /* CXXX, EXXX */
        }
        if (gb->model >= GB_MODEL_CGB_0) { /* GB_BUS_RAM: no open-bus update */
            *out = data;
            return true;
        }
    }
    else {
        return false;
    }
    /* GB_BUS_MAIN, addr < 0xFF00 */
    if (unlikely(gb->returned_open_bus)) {
        gb->returned_open_bus = false;
    }
    else {
        gb->data_bus = data;
        gb->data_bus_decay_countdown = gb->data_bus_decay;
    }
    *out = data;
    return true;
}

/* Track A: inline fast path of GB_write_memory for WRAM C000-DFFF and HRAM FF80-FFFE.
   Returns false when the generic path must run instead. */
static inline __attribute__((always_inline)) bool GB_write_memory_fast(GB_gameboy_t *gb, uint16_t addr, uint8_t value)
{
#ifndef GB_DISABLE_DEBUGGER
    if (unlikely(gb->n_watchpoints)) return false;
#endif
    if (unlikely(gb->dma_current_dest != 0xA1 || gb->write_memory_callback)) return false;
    if (addr >= 0xC000 && addr < 0xE000) {
        if (gb->model < GB_MODEL_CGB_0) { /* GB_BUS_MAIN */
            gb->data_bus = value;
            gb->data_bus_decay_countdown = gb->data_bus_decay;
        }
        if (addr & 0x1000) {
            gb->ram[(addr & 0x0FFF) + gb->cgb_ram_bank * 0x1000] = value;
        }
        else {
            gb->ram[addr & 0x0FFF] = value;
        }
        return true;
    }
    if (addr >= 0xFF80 && addr != 0xFFFF) {
        gb->hram[addr - 0xFF80] = value;
        return true;
    }
    return false;
}

internal unsigned GB_halt_fast_forward(GB_gameboy_t *gb);

/* False if GB_halt_fast_forward is sure to return 0 because the PPU wakes or the budget ends too soon, which
   is the case for most halted iterations. A CPU iteration takes 4 cycles, which are 4 8MHz cycles in double
   speed mode and 8 otherwise. With a stale budget, neither limit is known yet; during a speed switch halt,
   the budget is another one. */
static inline __attribute__((always_inline)) bool GB_halt_fast_forward_may_run(GB_gameboy_t *gb)
{
    return gb->ff_stale ||
           (gb->ff_display_limit > gb->display_cycles + (8 >> gb->cgb_double_speed) &&
            (gb->ff_budget >= 4 || gb->speed_switch_halt_countdown));
}
/* Track A: if an IF/LY/STAT read deferred a forced PPU sync and the PPU is still in that same batch window,
   do the sync now. Called before anything that can make the PPU's batch-vs-dot-path state observable
   (a key starting to bounce, the IR port starting to sense, a save state). The forced run catches the PPU up
   to exactly the state the per-dot path would have reached (the slow path is chunk-invariant). */
static inline void GB_resolve_deferred_ppu_sync(GB_gameboy_t *gb)
{
    if (unlikely(gb->ppu_sync_deferred)) {
        gb->ppu_sync_deferred = false;
        if (gb->display_state == gb->ppu_deferred_state && gb->current_line == gb->ppu_deferred_line) {
            GB_display_run(gb, 0, true);
        }
    }
}
#endif
