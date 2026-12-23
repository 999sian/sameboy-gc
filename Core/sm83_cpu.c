#include <stdio.h>
#include <stdbool.h>
#include <assert.h>
#include "gb.h"
#include "fastpath.h"


typedef void opcode_t(GB_gameboy_t *gb, uint8_t opcode);

typedef enum {
    /* Default behavior. If the CPU writes while another component reads, it reads the old value */
    GB_CONFLICT_READ_OLD,
    /* If the CPU writes while another component reads, it reads the new value */
    GB_CONFLICT_READ_NEW,
    /* If the CPU and another component write at the same time, the CPU's value "wins" */
    GB_CONFLICT_WRITE_CPU,
    /* Register specific values */
    GB_CONFLICT_STAT_CGB,
    GB_CONFLICT_STAT_DMG,
    GB_CONFLICT_PALETTE_DMG,
    GB_CONFLICT_PALETTE_CGB,
    GB_CONFLICT_DMG_LCDC,
    GB_CONFLICT_SGB_LCDC,
    GB_CONFLICT_WX_DMG,
    GB_CONFLICT_LCDC_CGB,
    GB_CONFLICT_LCDC_CGB_DOUBLE,
    GB_CONFLICT_STAT_CGB_DOUBLE,
    GB_CONFLICT_NR10_CGB_DOUBLE,
    GB_CONFLICT_SCX_DMG_AND_CGB_DOUBLE,
} conflict_t;

static const conflict_t cgb_conflict_map[0x80] = {
    [GB_IO_LCDC] = GB_CONFLICT_LCDC_CGB,
    [GB_IO_IF] = GB_CONFLICT_WRITE_CPU,
    [GB_IO_LYC] = GB_CONFLICT_WRITE_CPU,
    [GB_IO_WY] = GB_CONFLICT_READ_OLD,
    [GB_IO_STAT] = GB_CONFLICT_STAT_CGB,
    [GB_IO_BGP] = GB_CONFLICT_PALETTE_CGB,
    [GB_IO_OBP0] = GB_CONFLICT_PALETTE_CGB,
    [GB_IO_OBP1] = GB_CONFLICT_PALETTE_CGB,
    [GB_IO_SCX] = GB_CONFLICT_READ_OLD,
    [GB_IO_WX] = GB_CONFLICT_WRITE_CPU,
};

static const conflict_t cgb_double_conflict_map[0x80] = {
    [GB_IO_LCDC] = GB_CONFLICT_LCDC_CGB_DOUBLE,
    [GB_IO_IF] = GB_CONFLICT_WRITE_CPU,
    [GB_IO_LYC] = GB_CONFLICT_READ_OLD,
    [GB_IO_WY] = GB_CONFLICT_READ_OLD,
    [GB_IO_STAT] = GB_CONFLICT_STAT_CGB_DOUBLE,
    [GB_IO_NR10] = GB_CONFLICT_NR10_CGB_DOUBLE,
    [GB_IO_SCX] = GB_CONFLICT_SCX_DMG_AND_CGB_DOUBLE,
    [GB_IO_WX] = GB_CONFLICT_READ_OLD,
};

/* Todo: verify on an MGB */
static const conflict_t dmg_conflict_map[0x80] = {
    [GB_IO_IF] = GB_CONFLICT_WRITE_CPU,
    [GB_IO_LYC] = GB_CONFLICT_READ_OLD,
    [GB_IO_LCDC] = GB_CONFLICT_DMG_LCDC,
    [GB_IO_SCY] = GB_CONFLICT_READ_NEW,
    [GB_IO_STAT] = GB_CONFLICT_STAT_DMG,
    [GB_IO_BGP] = GB_CONFLICT_PALETTE_DMG,
    [GB_IO_OBP0] = GB_CONFLICT_PALETTE_DMG,
    [GB_IO_OBP1] = GB_CONFLICT_PALETTE_DMG,
    [GB_IO_WY] = GB_CONFLICT_READ_OLD,
    [GB_IO_WX] = GB_CONFLICT_WX_DMG,
    [GB_IO_SCX] = GB_CONFLICT_SCX_DMG_AND_CGB_DOUBLE,
};

/* Todo: Verify on an SGB1 */
static const conflict_t sgb_conflict_map[0x80] = {
    [GB_IO_IF] = GB_CONFLICT_WRITE_CPU,
    [GB_IO_LYC] = GB_CONFLICT_READ_OLD,
    [GB_IO_LCDC] = GB_CONFLICT_SGB_LCDC,
    [GB_IO_SCY] = GB_CONFLICT_READ_NEW,
    [GB_IO_STAT] = GB_CONFLICT_STAT_DMG,
    [GB_IO_BGP] = GB_CONFLICT_READ_NEW,
    [GB_IO_OBP0] = GB_CONFLICT_READ_NEW,
    [GB_IO_OBP1] = GB_CONFLICT_READ_NEW,
    [GB_IO_WY] = GB_CONFLICT_READ_OLD,
    [GB_IO_WX] = GB_CONFLICT_WX_DMG,
    [GB_IO_SCX] = GB_CONFLICT_SCX_DMG_AND_CGB_DOUBLE,
};

static inline __attribute__((always_inline)) uint8_t cycle_read(GB_gameboy_t *gb, uint16_t addr)
{
    if (gb->pending_cycles) {
        GB_advance_cycles(gb, gb->pending_cycles);
    }
    gb->address_bus = addr;
    uint8_t ret;
    if (!GB_read_memory_fast(gb, addr, &ret)) {
        ret = GB_read_memory(gb, addr);
    }
    gb->pending_cycles = 4;
    return ret;
}

/* A special case for IF during ISR, returns the old value of IF. */
/* TODO: Verify the timing, it might be wrong in cases where, in the same M cycle, IF
   is both read be the CPU, modified by the ISR, and modified by an actual interrupt.
   If this timing proves incorrect, the ISR emulation must be updated so IF reads are
   timed correctly. */
/* TODO: Does this affect the address bus? Verify. */
static uint8_t cycle_write_if(GB_gameboy_t *gb, uint8_t value)
{
    assert(gb->pending_cycles);
    GB_advance_cycles(gb, gb->pending_cycles);
    gb->address_bus = 0xFF00 + GB_IO_IF;
    uint8_t old = (gb->io_registers[GB_IO_IF]) & 0x1F;
    GB_write_memory(gb, 0xFF00 + GB_IO_IF, value);
    gb->pending_cycles = 4;
    return old;
}

static void cycle_write(GB_gameboy_t *gb, uint16_t addr, uint8_t value)
{
    assert(gb->pending_cycles);
    conflict_t conflict = GB_CONFLICT_READ_OLD;
    if ((addr & 0xFF80) == 0xFF00) {
        const conflict_t *map = NULL;
        if (GB_is_cgb(gb)) {
            map = gb->cgb_double_speed? cgb_double_conflict_map : cgb_conflict_map;
        }
        else if (GB_is_sgb(gb)) {
            map = sgb_conflict_map;
        }
        else {
            map = dmg_conflict_map;
        }
        conflict = map[addr & 0x7F];
    }
    switch (conflict) {
        case GB_CONFLICT_READ_OLD:
            GB_advance_cycles(gb, gb->pending_cycles);
            if (!GB_write_memory_fast(gb, addr, value)) {
                GB_write_memory(gb, addr, value);
            }
            gb->pending_cycles = 4;
            break;
            
        case GB_CONFLICT_READ_NEW:
            GB_advance_cycles(gb, gb->pending_cycles - 1);
            GB_write_memory(gb, addr, value);
            gb->pending_cycles = 5;
            break;
            
        case GB_CONFLICT_WRITE_CPU:
            GB_advance_cycles(gb, gb->pending_cycles + 1);
            GB_write_memory(gb, addr, value);
            gb->pending_cycles = 3;
            break;
        
        /* The DMG STAT-write bug is basically the STAT register being read as FF for a single T-cycle */
        case GB_CONFLICT_STAT_DMG:
            GB_advance_cycles(gb, gb->pending_cycles);
            GB_display_sync(gb);
            /* State 7 is the edge between HBlank and OAM mode, and it behaves a bit weird.
             The OAM interrupt seems to be blocked by HBlank interrupts in that case, despite
             the timing not making much sense for that.
             This is a hack to simulate this effect */
            if (gb->display_state == 7 && (gb->io_registers[GB_IO_STAT] & 0x28) == 0x08) {
                GB_write_memory(gb, addr, ~0x20);
            }
            else {
                GB_write_memory(gb, addr, 0xFF);
            }
            GB_advance_cycles(gb, 1);
            GB_write_memory(gb, addr, value);
            gb->pending_cycles = 3;
            break;
        
        case GB_CONFLICT_STAT_CGB: {
            /* Todo: Verify this with SCX adjustments */
            /* The LYC bit behaves differently */
            uint8_t old_value = gb->io_registers[GB_IO_STAT];
            GB_advance_cycles(gb, gb->pending_cycles);
            GB_write_memory(gb, addr, (old_value & 0x40) | (value & ~0x40));
            GB_advance_cycles(gb, 1);
            GB_write_memory(gb, addr, value);
            gb->pending_cycles = 3;
            break;
        }
            
        case GB_CONFLICT_STAT_CGB_DOUBLE: {
            uint8_t old_value = gb->io_registers[GB_IO_STAT];
            GB_advance_cycles(gb, gb->pending_cycles);
            GB_write_memory(gb, addr, (value & ~8) | (old_value & 8));
            GB_advance_cycles(gb, 1);
            GB_write_memory(gb, addr, value);
            gb->pending_cycles = 3;
            break;
        }
        
        /* There is some "time travel" going on with these two values, as it appears
           that there's some off-by-1-T-cycle timing issue in the PPU implementation.
         
           This is should be accurate for every measureable scenario, though. */
            
        case GB_CONFLICT_PALETTE_DMG: {
            GB_advance_cycles(gb, gb->pending_cycles - 2);
            uint8_t old_value = GB_read_memory(gb, addr);
            GB_write_memory(gb, addr, value | old_value);
            GB_advance_cycles(gb, 1);
            GB_write_memory(gb, addr, value);
            gb->pending_cycles = 5;
            break;
        }
            
        case GB_CONFLICT_PALETTE_CGB: {
            if (gb->model >= GB_MODEL_CGB_D) {
                GB_advance_cycles(gb, gb->pending_cycles - 2);
                GB_write_memory(gb, addr, value);
                gb->pending_cycles = 6;
            }
            else {
                GB_advance_cycles(gb, gb->pending_cycles - 1);
                GB_write_memory(gb, addr, value);
                gb->pending_cycles = 5;
            }
            break;
        }
            
        case GB_CONFLICT_DMG_LCDC: {
            /* Similar to the palette registers, these interact directly with the LCD, so they appear to be affected by
               it. Both my DMG (B, blob) and Game Boy Light behave this way though.
             
               Additionally, LCDC.1 is very nasty because it is read both by the FIFO when popping pixels, and the
               object-fetching state machine, and both behave differently when it comes to access conflicts. Hacks ahead.
             */
            
            uint8_t old_value = GB_read_memory(gb, addr);
            GB_advance_cycles(gb, gb->pending_cycles - 2);
            GB_display_sync(gb);
            if (gb->model != GB_MODEL_MGB && gb->position_in_line == 0 && !(value & GB_LCDC_OBJ_EN)) {
                old_value &= ~GB_LCDC_OBJ_EN;
            }
            else if (gb->during_object_fetch && !(value & GB_LCDC_OBJ_EN)) {
                old_value &= ~GB_LCDC_OBJ_EN;
            }
            
            GB_write_memory(gb, addr, old_value | (value & GB_LCDC_BG_EN));
            GB_advance_cycles(gb, 1);
            GB_write_memory(gb, addr, value);
            
            if ((old_value & GB_LCDC_WIN_ENABLE) && !(value & GB_LCDC_WIN_ENABLE) && gb->window_is_being_fetched) {
                gb->disable_window_pixel_insertion_glitch = true;
            }
            gb->pending_cycles = 5;
            break;
        }
            
        case GB_CONFLICT_SGB_LCDC: {
            /* Simplified version of the above */
            
            uint8_t old_value = GB_read_memory(gb, addr);
            GB_advance_cycles(gb, gb->pending_cycles - 2);
            /* Hack to force aborting object fetch */
            GB_write_memory(gb, addr, value);
            GB_write_memory(gb, addr, old_value);
            GB_advance_cycles(gb, 1);
            GB_write_memory(gb, addr, value);
            gb->pending_cycles = 5;
            break;
        }
            
        case GB_CONFLICT_WX_DMG:
            GB_advance_cycles(gb, gb->pending_cycles);
            GB_write_memory(gb, addr, value);
            gb->wx_just_changed = true;
            GB_advance_cycles(gb, 1);
            gb->wx_just_changed = false;
            gb->pending_cycles = 3;
            break;
            
        case GB_CONFLICT_LCDC_CGB: {
            uint8_t old = gb->io_registers[GB_IO_LCDC];
            if ((~value & old) & GB_LCDC_TILE_SEL) {
                GB_advance_cycles(gb, gb->pending_cycles);
                GB_write_memory(gb, addr, value);
                gb->tile_sel_glitch = true;
                GB_advance_cycles(gb, 1);
                gb->tile_sel_glitch = false;
                gb->pending_cycles = 3;
            }
            else {
                GB_advance_cycles(gb, gb->pending_cycles);
                GB_write_memory(gb, addr, value);
                gb->pending_cycles = 4;
            }
            break;
        }
        case GB_CONFLICT_LCDC_CGB_DOUBLE: {
            uint8_t old = gb->io_registers[GB_IO_LCDC];
            // TODO: Verify for CGB ≤ C for BG_EN and OBJ_EN.
            GB_advance_cycles(gb, gb->pending_cycles - 2);
            GB_write_memory(gb, addr, (value & ~(GB_LCDC_BG_EN | GB_LCDC_ENABLE)) | (old & (GB_LCDC_BG_EN | GB_LCDC_ENABLE)));
            // TODO: This condition is different from single speed mode. Why? What about odd modes?
            gb->tile_sel_glitch = ((value ^ old) & GB_LCDC_TILE_SEL);
            GB_advance_cycles(gb, 2);
            gb->tile_sel_glitch = false;
            GB_write_memory(gb, addr, value);
            gb->pending_cycles = 4;
            break;
        }
            
        case GB_CONFLICT_SCX_DMG_AND_CGB_DOUBLE:
            GB_advance_cycles(gb, gb->pending_cycles - 2);
            GB_write_memory(gb, addr, value);
            gb->pending_cycles = 6;
            break;
        
        case GB_CONFLICT_NR10_CGB_DOUBLE: {
            GB_advance_cycles(gb, gb->pending_cycles - 1);
            gb->apu_output.square_sweep_disable_stepping = gb->model <= GB_MODEL_CGB_C && (value & 7) == 0;
            GB_advance_cycles(gb, 1);
            gb->apu_output.square_sweep_disable_stepping = false;
            GB_write_memory(gb, addr, value);
            gb->pending_cycles = 4;
            break;
        }
    }
    gb->address_bus = addr;
}

static void cycle_no_access(GB_gameboy_t *gb)
{
    gb->pending_cycles += 4;
}

static inline __attribute__((always_inline)) void cycle_oam_bug(GB_gameboy_t *gb, uint8_t register_id)
{
    if (gb->pending_cycles) {
        GB_advance_cycles(gb, gb->pending_cycles);
    }
    gb->address_bus = gb->registers[register_id];
    /* GB_trigger_oam_bug only acts on non-CGB models for FE00-FEFF; skip the call otherwise */
    if (unlikely(gb->model < GB_MODEL_CGB_0 && (gb->registers[register_id] & 0xFF00) == 0xFE00)) {
        GB_trigger_oam_bug(gb, gb->registers[register_id]); /* Todo: test T-cycle timing */
    }
    gb->pending_cycles = 4;
}

static void flush_pending_cycles(GB_gameboy_t *gb)
{
    if (gb->pending_cycles) {
        GB_advance_cycles(gb, gb->pending_cycles);
    }
    gb->pending_cycles = 0;
}

/* Todo: test if multi-byte opcodes trigger the OAM bug correctly */

static void ill(GB_gameboy_t *gb, uint8_t opcode)
{
    GB_attributed_log(gb, GB_LOG_ERROR, "Illegal Opcode. Halting.\n");
    gb->interrupt_enable = 0;
    gb->halted = true;
}

static inline __attribute__((always_inline)) void nop(GB_gameboy_t *gb, uint8_t opcode)
{
}

static void enter_stop_mode(GB_gameboy_t *gb)
{
    GB_ff_invalidate(gb);
    GB_write_memory(gb, 0xFF00 + GB_IO_DIV, 0);
    if (!gb->ime) { // TODO: I don't trust this if,
        gb->div_cycles = -4; // Emulate the CPU-side DIV-reset signal being held
    }
    gb->stopped = true;
    gb->allow_hdma_on_wake = (gb->io_registers[GB_IO_STAT] & 3);
    gb->oam_ppu_blocked = !gb->oam_read_blocked;
    gb->vram_ppu_blocked = !gb->vram_read_blocked;
    gb->cgb_palettes_ppu_blocked = !gb->cgb_palettes_blocked;
}

static void leave_stop_mode(GB_gameboy_t *gb)
{
    GB_ff_invalidate(gb);
    gb->stopped = false;
    if (gb->hdma_on_hblank && (gb->io_registers[GB_IO_STAT] & 3) == 0 && gb->allow_hdma_on_wake) {
        gb->hdma_on = true;
    }
    // TODO: verify this
    gb->dma_cycles = 4;
    GB_dma_run(gb);
    gb->oam_ppu_blocked = false;
    gb->vram_ppu_blocked = false;
    gb->cgb_palettes_ppu_blocked = false;
}

/* TODO: Speed switch timing needs far more tests. Double to single is wrong to avoid odd mode. */
static void stop(GB_gameboy_t *gb, uint8_t opcode)
{
    GB_ff_sync(gb); // Reads double_speed_alignment (see GB_ff_sync)
    flush_pending_cycles(gb);
    GB_resolve_deferred_ppu_sync(gb); // STOP and speed switches change what the slow mode 3 path reads
    GB_read_memory(gb, gb->pc); // Timing is completely unverified, and only affects STOP triggering the OAM bug
    if ((gb->io_registers[GB_IO_JOYP] & 0x30) != 0x30) {
        gb->joyp_accessed = true;
    }
    bool exit_by_joyp = ((gb->io_registers[GB_IO_JOYP] & 0xF) != 0xF);
    bool speed_switch = (gb->io_registers[GB_IO_KEY1] & 0x1) && !exit_by_joyp;
    bool immediate_exit = speed_switch || exit_by_joyp;
    bool interrupt_pending = (gb->interrupt_enable & gb->io_registers[GB_IO_IF] & 0x1F);
    // When entering with IF&IE, the 2nd byte of STOP is actually executed
    if (!exit_by_joyp) {
        if (!immediate_exit) {
            GB_dma_run(gb);
        }
        enter_stop_mode(gb);
    }
    
    if (!interrupt_pending) {
        cycle_read(gb, gb->pc++);
    }
    
    /* Todo: speed switching takes 2 extra T-cycles (so 2 PPU ticks in single->double and 1 PPU tick in double->single) */
    if (speed_switch) {
        flush_pending_cycles(gb);
        
        if (gb->io_registers[GB_IO_LCDC] & GB_LCDC_ENABLE && gb->cgb_double_speed) {
            GB_attributed_log(gb, GB_LOG_WARNING, "ROM triggered a PPU odd mode, which is currently not supported. Reverting to even-mode.\n");
            if (gb->double_speed_alignment & 7) {
                gb->speed_switch_freeze = 2;
            }
        }
        if (gb->apu.global_enable && gb->cgb_double_speed) {
            GB_log(gb, "ROM triggered an APU odd mode, which is currently not tested.\n");
        }
        if (gb->cartridge_type->mbc_type == GB_CAMERA && (gb->camera_registers[GB_CAMERA_SHOOT_AND_1D_FLAGS] & 1) && !gb->cgb_double_speed) {
            GB_attributed_log(gb, GB_LOG_WARNING, "ROM entered double speed mode with a camera cartridge, this could damage a real cartridge's camera.\n");
        }
        
        if (gb->cgb_double_speed) {
            gb->cgb_double_speed = false;
        }
        else {
            gb->speed_switch_countdown = 6;
            gb->speed_switch_freeze = 1;
        }
        
        if (!interrupt_pending) {
            gb->speed_switch_halt_countdown = 0x20008;
            gb->speed_switch_freeze = 5;
        }
        
        gb->io_registers[GB_IO_KEY1] = 0;
    }
    
    if (immediate_exit) {
        leave_stop_mode(gb);
        if (!interrupt_pending) {
            GB_dma_run(gb);
            gb->halted = true;
            gb->just_halted = true;
            gb->allow_hdma_on_wake = (gb->io_registers[GB_IO_STAT] & 3);
        }
        else {
            gb->speed_switch_halt_countdown = 0;
        }
    }
    GB_ff_invalidate(gb);
}

/* Operand naming conventions for functions:
   r = 8-bit register
   lr = low 8-bit register
   hr = high 8-bit register
   rr = 16-bit register
   d8 = 8-bit imm
   d16 = 16-bit imm
   d.. = [..]
   cc = condition code (z, nz, c, nc)
   */

static inline __attribute__((always_inline)) void ld_rr_d16(GB_gameboy_t *gb, uint8_t opcode)
{
    uint8_t register_id;
    uint16_t value;
    register_id = (opcode >> 4) + 1;
    value = cycle_read(gb, gb->pc++);
    value |= cycle_read(gb, gb->pc++) << 8;
    gb->registers[register_id] = value;
}

static inline __attribute__((always_inline)) void ld_drr_a(GB_gameboy_t *gb, uint8_t opcode)
{
    uint8_t register_id;
    register_id = (opcode >> 4) + 1;
    cycle_write(gb, gb->registers[register_id], gb->af >> 8);
}

static inline __attribute__((always_inline)) void inc_rr(GB_gameboy_t *gb, uint8_t opcode)
{
    uint8_t register_id = (opcode >> 4) + 1;
    cycle_oam_bug(gb, register_id);
    gb->registers[register_id]++;
}

static inline __attribute__((always_inline)) void inc_hr(GB_gameboy_t *gb, uint8_t opcode)
{
    uint8_t register_id;
    register_id = ((opcode >> 4) + 1) & 0x03;
    gb->registers[register_id] += 0x100;
    gb->af &= ~(GB_SUBTRACT_FLAG | GB_ZERO_FLAG | GB_HALF_CARRY_FLAG);

    if ((gb->registers[register_id] & 0x0F00) == 0) {
        gb->af |= GB_HALF_CARRY_FLAG;
    }

    if ((gb->registers[register_id] & 0xFF00) == 0) {
        gb->af |= GB_ZERO_FLAG;
    }
}
static inline __attribute__((always_inline)) void dec_hr(GB_gameboy_t *gb, uint8_t opcode)
{
    uint8_t register_id;
    register_id = ((opcode >> 4) + 1) & 0x03;
    gb->registers[register_id] -= 0x100;
    gb->af &= ~(GB_ZERO_FLAG | GB_HALF_CARRY_FLAG);
    gb->af |= GB_SUBTRACT_FLAG;

    if ((gb->registers[register_id] & 0x0F00) == 0xF00) {
        gb->af |= GB_HALF_CARRY_FLAG;
    }

    if ((gb->registers[register_id] & 0xFF00) == 0) {
        gb->af |= GB_ZERO_FLAG;
    }
}

static inline __attribute__((always_inline)) void ld_hr_d8(GB_gameboy_t *gb, uint8_t opcode)
{
    uint8_t register_id;
    register_id = ((opcode >> 4) + 1) & 0x03;
    gb->registers[register_id] &= 0xFF;
    gb->registers[register_id] |= cycle_read(gb, gb->pc++) << 8;
}

static inline __attribute__((always_inline)) void rlca(GB_gameboy_t *gb, uint8_t opcode)
{
    bool carry = (gb->af & 0x8000) != 0;

    gb->af = (gb->af & 0xFF00) << 1;
    if (carry) {
        gb->af |= GB_CARRY_FLAG | 0x0100;
    }
}

static inline __attribute__((always_inline)) void rla(GB_gameboy_t *gb, uint8_t opcode)
{
    bool bit7 = (gb->af & 0x8000) != 0;
    bool carry = (gb->af & GB_CARRY_FLAG) != 0;

    gb->af = (gb->af & 0xFF00) << 1;
    if (carry) {
        gb->af |= 0x0100;
    }
    if (bit7) {
        gb->af |= GB_CARRY_FLAG;
    }
}

static inline __attribute__((always_inline)) void ld_da16_sp(GB_gameboy_t *gb, uint8_t opcode)
{
    /* Todo: Verify order is correct */
    uint16_t addr;
    addr = cycle_read(gb, gb->pc++);
    addr |= cycle_read(gb, gb->pc++) << 8;
    cycle_write(gb, addr, gb->sp & 0xFF);
    cycle_write(gb, addr + 1, gb->sp >> 8);
}

static inline __attribute__((always_inline)) void add_hl_rr(GB_gameboy_t *gb, uint8_t opcode)
{
    uint16_t hl = gb->hl;
    uint16_t rr;
    uint8_t register_id;
    cycle_no_access(gb);
    register_id = (opcode >> 4) + 1;
    rr = gb->registers[register_id];
    gb->hl = hl + rr;
    gb->af &= ~(GB_SUBTRACT_FLAG | GB_CARRY_FLAG | GB_HALF_CARRY_FLAG);

    /* The meaning of the Half Carry flag is really hard to track -_- */
    if (((hl & 0xFFF) + (rr & 0xFFF)) & 0x1000) {
        gb->af |= GB_HALF_CARRY_FLAG;
    }

    if ( ((unsigned) hl + (unsigned) rr) & 0x10000) {
        gb->af |= GB_CARRY_FLAG;
    }
}

static inline __attribute__((always_inline)) void ld_a_drr(GB_gameboy_t *gb, uint8_t opcode)
{
    uint8_t register_id;
    register_id = (opcode >> 4) + 1;
    gb->af &= 0xFF;
    gb->af |= cycle_read(gb, gb->registers[register_id]) << 8;
}

static inline __attribute__((always_inline)) void dec_rr(GB_gameboy_t *gb, uint8_t opcode)
{
    uint8_t register_id = (opcode >> 4) + 1;
    cycle_oam_bug(gb, register_id);
    gb->registers[register_id]--;
}

static inline __attribute__((always_inline)) void inc_lr(GB_gameboy_t *gb, uint8_t opcode)
{
    uint8_t register_id;
    uint8_t value;
    register_id = (opcode >> 4) + 1;

    value = (gb->registers[register_id] & 0xFF) + 1;
    gb->registers[register_id] = (gb->registers[register_id] & 0xFF00) | value;

    gb->af &= ~(GB_SUBTRACT_FLAG | GB_ZERO_FLAG | GB_HALF_CARRY_FLAG);

    if ((gb->registers[register_id] & 0x0F) == 0) {
        gb->af |= GB_HALF_CARRY_FLAG;
    }

    if ((gb->registers[register_id] & 0xFF) == 0) {
        gb->af |= GB_ZERO_FLAG;
    }
}
static inline __attribute__((always_inline)) void dec_lr(GB_gameboy_t *gb, uint8_t opcode)
{
    uint8_t register_id;
    uint8_t value;
    register_id = (opcode >> 4) + 1;

    value = (gb->registers[register_id] & 0xFF) - 1;
    gb->registers[register_id] = (gb->registers[register_id] & 0xFF00) | value;

    gb->af &= ~(GB_ZERO_FLAG | GB_HALF_CARRY_FLAG);
    gb->af |= GB_SUBTRACT_FLAG;

    if ((gb->registers[register_id] & 0x0F) == 0xF) {
        gb->af |= GB_HALF_CARRY_FLAG;
    }

    if ((gb->registers[register_id] & 0xFF) == 0) {
        gb->af |= GB_ZERO_FLAG;
    }
}

static inline __attribute__((always_inline)) void ld_lr_d8(GB_gameboy_t *gb, uint8_t opcode)
{
    uint8_t register_id;
    register_id = (opcode >> 4) + 1;
    gb->registers[register_id] &= 0xFF00;
    gb->registers[register_id] |= cycle_read(gb, gb->pc++);
}

static inline __attribute__((always_inline)) void rrca(GB_gameboy_t *gb, uint8_t opcode)
{
    bool carry = (gb->af & 0x100) != 0;

    gb->af = (gb->af >> 1) & 0xFF00;
    if (carry) {
        gb->af |= GB_CARRY_FLAG | 0x8000;
    }
}

static inline __attribute__((always_inline)) void rra(GB_gameboy_t *gb, uint8_t opcode)
{
    bool bit1 = (gb->af & 0x0100) != 0;
    bool carry = (gb->af & GB_CARRY_FLAG) != 0;

    gb->af = (gb->af >> 1) & 0xFF00;
    if (carry) {
        gb->af |= 0x8000;
    }
    if (bit1) {
        gb->af |= GB_CARRY_FLAG;
    }
}

static inline __attribute__((always_inline)) void jr_r8(GB_gameboy_t *gb, uint8_t opcode)
{
    int8_t offset = (int8_t)cycle_read(gb, gb->pc++);
    cycle_oam_bug(gb, GB_REGISTER_PC);
    gb->pc += offset;
}

static bool condition_code(GB_gameboy_t *gb, uint8_t opcode)
{
    switch ((opcode >> 3) & 0x3) {
        case 0:
            return !(gb->af & GB_ZERO_FLAG);
        case 1:
            return (gb->af & GB_ZERO_FLAG);
        case 2:
            return !(gb->af & GB_CARRY_FLAG);
        case 3:
            return (gb->af & GB_CARRY_FLAG);
        nodefault;
    }

    return false;
}

static inline __attribute__((always_inline)) void jr_cc_r8(GB_gameboy_t *gb, uint8_t opcode)
{
    int8_t offset = cycle_read(gb, gb->pc++);
    if (condition_code(gb, opcode)) {
        gb->pc += offset;
        cycle_oam_bug(gb, GB_REGISTER_PC);
    }
}

static inline __attribute__((always_inline)) void daa(GB_gameboy_t *gb, uint8_t opcode)
{
    int16_t result = gb->af >> 8;

    gb->af &= ~(0xFF00 | GB_ZERO_FLAG);

    if (gb->af & GB_SUBTRACT_FLAG) {
        if (gb->af & GB_HALF_CARRY_FLAG) {
            result = (result - 0x06) & 0xFF;
        }

        if (gb->af & GB_CARRY_FLAG) {
            result -= 0x60;
        }
    }
    else {
        if ((gb->af & GB_HALF_CARRY_FLAG) || (result & 0x0F) > 0x09) {
            result += 0x06;
        }

        if ((gb->af & GB_CARRY_FLAG) || result > 0x9F) {
            result += 0x60;
        }
    }

    if ((result & 0xFF) == 0) {
        gb->af |= GB_ZERO_FLAG;
    }

    if ((result & 0x100) == 0x100) {
        gb->af |= GB_CARRY_FLAG;
    }

    gb->af &= ~GB_HALF_CARRY_FLAG;
    gb->af |= result << 8;
}

static inline __attribute__((always_inline)) void cpl(GB_gameboy_t *gb, uint8_t opcode)
{
    gb->af ^= 0xFF00;
    gb->af |= GB_HALF_CARRY_FLAG | GB_SUBTRACT_FLAG;
}

static inline __attribute__((always_inline)) void scf(GB_gameboy_t *gb, uint8_t opcode)
{
    gb->af |= GB_CARRY_FLAG;
    gb->af &= ~(GB_HALF_CARRY_FLAG | GB_SUBTRACT_FLAG);
}

static inline __attribute__((always_inline)) void ccf(GB_gameboy_t *gb, uint8_t opcode)
{
    gb->af ^= GB_CARRY_FLAG;
    gb->af &= ~(GB_HALF_CARRY_FLAG | GB_SUBTRACT_FLAG);
}

static inline __attribute__((always_inline)) void ld_dhli_a(GB_gameboy_t *gb, uint8_t opcode)
{
    cycle_write(gb, gb->hl++, gb->af >> 8);
}

static inline __attribute__((always_inline)) void ld_dhld_a(GB_gameboy_t *gb, uint8_t opcode)
{
    cycle_write(gb, gb->hl--, gb->af >> 8);
}

static inline __attribute__((always_inline)) void ld_a_dhli(GB_gameboy_t *gb, uint8_t opcode)
{
    gb->af &= 0xFF;
    gb->af |= cycle_read(gb, gb->hl++) << 8;
}

static inline __attribute__((always_inline)) void ld_a_dhld(GB_gameboy_t *gb, uint8_t opcode)
{
    gb->af &= 0xFF;
    gb->af |= cycle_read(gb, gb->hl--) << 8;
}

static inline __attribute__((always_inline)) void inc_dhl(GB_gameboy_t *gb, uint8_t opcode)
{
    uint8_t value;
    value = cycle_read(gb, gb->hl) + 1;
    cycle_write(gb, gb->hl, value);

    gb->af &= ~(GB_SUBTRACT_FLAG | GB_ZERO_FLAG | GB_HALF_CARRY_FLAG);
    if ((value & 0x0F) == 0) {
        gb->af |= GB_HALF_CARRY_FLAG;
    }

    if ((value & 0xFF) == 0) {
        gb->af |= GB_ZERO_FLAG;
    }
}

static inline __attribute__((always_inline)) void dec_dhl(GB_gameboy_t *gb, uint8_t opcode)
{
    uint8_t value;
    value = cycle_read(gb, gb->hl) - 1;
    cycle_write(gb, gb->hl, value);

    gb->af &= ~( GB_ZERO_FLAG | GB_HALF_CARRY_FLAG);
    gb->af |= GB_SUBTRACT_FLAG;
    if ((value & 0x0F) == 0x0F) {
        gb->af |= GB_HALF_CARRY_FLAG;
    }

    if ((value & 0xFF) == 0) {
        gb->af |= GB_ZERO_FLAG;
    }
}

static inline __attribute__((always_inline)) void ld_dhl_d8(GB_gameboy_t *gb, uint8_t opcode)
{
    uint8_t data = cycle_read(gb, gb->pc++);
    cycle_write(gb, gb->hl, data);
}

static inline __attribute__((always_inline)) uint8_t get_src_value(GB_gameboy_t *gb, uint8_t opcode)
{
    uint8_t src_register_id;
    uint8_t src_low;
    src_register_id = ((opcode >> 1) + 1) & 3;
    src_low = opcode & 1;
    if (src_register_id == GB_REGISTER_AF) {
        if (src_low) {
            return gb->af >> 8;
        }
        return cycle_read(gb, gb->hl);
    }
    if (src_low) {
        return gb->registers[src_register_id] & 0xFF;
    }
    return gb->registers[src_register_id] >> 8;
}

static inline __attribute__((always_inline)) void set_src_value(GB_gameboy_t *gb, uint8_t opcode, uint8_t value)
{
    uint8_t src_register_id;
    uint8_t src_low;
    src_register_id = ((opcode >> 1) + 1) & 3;
    src_low = opcode & 1;

    if (src_register_id == GB_REGISTER_AF) {
        if (src_low) {
            gb->af &= 0xFF;
            gb->af |= value << 8;
        }
        else {
            cycle_write(gb, gb->hl, value);
        }
    }
    else {
        if (src_low) {
            gb->registers[src_register_id] &= 0xFF00;
            gb->registers[src_register_id] |= value;
        }
        else {
            gb->registers[src_register_id] &= 0xFF;
            gb->registers[src_register_id] |= value << 8;
        }
    }
}

/* The LD r,r instruction is extremely common and extremely simple. Decoding this opcode at runtime is a significent
   performance hit, so we generate functions for every ld x,y couple (including [hl]) at compile time using macros. */

/* Todo: It's probably wise to do the same to all opcodes. */

#define LD_X_Y(x, y) \
static inline __attribute__((always_inline)) void ld_##x##_##y(GB_gameboy_t *gb, uint8_t opcode) \
{ \
    gb->x = gb->y;\
}

#define LD_X_DHL(x) \
static inline __attribute__((always_inline)) void ld_##x##_##dhl(GB_gameboy_t *gb, uint8_t opcode) \
{ \
gb->x = cycle_read(gb, gb->hl); \
}

#define LD_DHL_Y(y) \
static inline __attribute__((always_inline)) void ld_##dhl##_##y(GB_gameboy_t *gb, uint8_t opcode) \
{ \
cycle_write(gb, gb->hl, gb->y); \
}

            LD_X_Y(b,c) LD_X_Y(b,d) LD_X_Y(b,e) LD_X_Y(b,h) LD_X_Y(b,l) LD_X_DHL(b) LD_X_Y(b,a)
LD_X_Y(c,b)             LD_X_Y(c,d) LD_X_Y(c,e) LD_X_Y(c,h) LD_X_Y(c,l) LD_X_DHL(c) LD_X_Y(c,a)
LD_X_Y(d,b) LD_X_Y(d,c)             LD_X_Y(d,e) LD_X_Y(d,h) LD_X_Y(d,l) LD_X_DHL(d) LD_X_Y(d,a)
LD_X_Y(e,b) LD_X_Y(e,c) LD_X_Y(e,d)             LD_X_Y(e,h) LD_X_Y(e,l) LD_X_DHL(e) LD_X_Y(e,a)
LD_X_Y(h,b) LD_X_Y(h,c) LD_X_Y(h,d) LD_X_Y(h,e)             LD_X_Y(h,l) LD_X_DHL(h) LD_X_Y(h,a)
LD_X_Y(l,b) LD_X_Y(l,c) LD_X_Y(l,d) LD_X_Y(l,e) LD_X_Y(l,h)             LD_X_DHL(l) LD_X_Y(l,a)
LD_DHL_Y(b) LD_DHL_Y(c) LD_DHL_Y(d) LD_DHL_Y(e) LD_DHL_Y(h) LD_DHL_Y(l)             LD_DHL_Y(a)
LD_X_Y(a,b) LD_X_Y(a,c) LD_X_Y(a,d) LD_X_Y(a,e) LD_X_Y(a,h) LD_X_Y(a,l) LD_X_DHL(a)

// fire the debugger if software breakpoints are enabled
static inline __attribute__((always_inline)) void ld_b_b(GB_gameboy_t *gb, uint8_t opcode)
{
#ifndef GB_DISABLE_DEBUGGER
    if (gb->has_software_breakpoints) {
        GB_debugger_break(gb);
    }
#endif
}

static inline __attribute__((always_inline)) void add_a_r(GB_gameboy_t *gb, uint8_t opcode)
{
    uint8_t value, a;
    value = get_src_value(gb, opcode);
    a = gb->af >> 8;
    gb->af = (a + value) << 8;
    if ((uint8_t)(a + value) == 0) {
        gb->af |= GB_ZERO_FLAG;
    }
    if ((a & 0xF) + (value & 0xF) > 0x0F) {
        gb->af |= GB_HALF_CARRY_FLAG;
    }
    if (((unsigned) a) + ((unsigned) value) > 0xFF) {
        gb->af |= GB_CARRY_FLAG;
    }
}

static inline __attribute__((always_inline)) void adc_a_r(GB_gameboy_t *gb, uint8_t opcode)
{
    uint8_t value, a, carry;
    value = get_src_value(gb, opcode);
    a = gb->af >> 8;
    carry = (gb->af & GB_CARRY_FLAG) != 0;
    gb->af = (a + value + carry) << 8;

    if ((uint8_t)(a + value + carry) == 0) {
        gb->af |= GB_ZERO_FLAG;
    }
    if ((a & 0xF) + (value & 0xF) + carry > 0x0F) {
        gb->af |= GB_HALF_CARRY_FLAG;
    }
    if (((unsigned) a) + ((unsigned) value) + carry > 0xFF) {
        gb->af |= GB_CARRY_FLAG;
    }
}

static inline __attribute__((always_inline)) void sub_a_r(GB_gameboy_t *gb, uint8_t opcode)
{
    uint8_t value, a;
    value = get_src_value(gb, opcode);
    a = gb->af >> 8;
    gb->af = ((a - value) << 8) | GB_SUBTRACT_FLAG;
    if (a == value) {
        gb->af |= GB_ZERO_FLAG;
    }
    if ((a & 0xF) < (value & 0xF)) {
        gb->af |= GB_HALF_CARRY_FLAG;
    }
    if (a < value) {
        gb->af |= GB_CARRY_FLAG;
    }
}

static inline __attribute__((always_inline)) void sbc_a_r(GB_gameboy_t *gb, uint8_t opcode)
{
    uint8_t value, a, carry;
    value = get_src_value(gb, opcode);
    a = gb->af >> 8;
    carry = (gb->af & GB_CARRY_FLAG) != 0;
    gb->af = (((uint8_t)(a - value - carry)) << 8) | GB_SUBTRACT_FLAG;

    if ((uint8_t) (a - value - carry) == 0) {
        gb->af |= GB_ZERO_FLAG;
    }
    if ((a & 0xF) < (value & 0xF) + carry) {
        gb->af |= GB_HALF_CARRY_FLAG;
    }
    if (((unsigned) a) - ((unsigned) value) - carry > 0xFF) {
        gb->af |= GB_CARRY_FLAG;
    }
}

static inline __attribute__((always_inline)) void and_a_r(GB_gameboy_t *gb, uint8_t opcode)
{
    uint8_t value, a;
    value = get_src_value(gb, opcode);
    a = gb->af >> 8;
    gb->af = ((a & value) << 8) | GB_HALF_CARRY_FLAG;
    if ((a & value) == 0) {
        gb->af |= GB_ZERO_FLAG;
    }
}

static inline __attribute__((always_inline)) void xor_a_r(GB_gameboy_t *gb, uint8_t opcode)
{
    uint8_t value, a;
    value = get_src_value(gb, opcode);
    a = gb->af >> 8;
    gb->af = (a ^ value) << 8;
    if ((a ^ value) == 0) {
        gb->af |= GB_ZERO_FLAG;
    }
}

static inline __attribute__((always_inline)) void or_a_r(GB_gameboy_t *gb, uint8_t opcode)
{
    uint8_t value, a;
    value = get_src_value(gb, opcode);
    a = gb->af >> 8;
    gb->af = (a | value) << 8;
    if ((a | value) == 0) {
        gb->af |= GB_ZERO_FLAG;
    }
}

static inline __attribute__((always_inline)) void cp_a_r(GB_gameboy_t *gb, uint8_t opcode)
{
    uint8_t value, a;
    value = get_src_value(gb, opcode);
    a = gb->af >> 8;
    gb->af &= 0xFF00;
    gb->af |= GB_SUBTRACT_FLAG;
    if (a == value) {
        gb->af |= GB_ZERO_FLAG;
    }
    if ((a & 0xF) < (value & 0xF)) {
        gb->af |= GB_HALF_CARRY_FLAG;
    }
    if (a < value) {
        gb->af |= GB_CARRY_FLAG;
    }
}

static inline __attribute__((always_inline)) void halt(GB_gameboy_t *gb, uint8_t opcode)
{
    cycle_read(gb, gb->pc);
    assert(gb->pending_cycles == 4);
    gb->pending_cycles = 0;
    
    /* Despite what some online documentations say, the HALT bug also happens on a CGB, in both CGB and DMG modes. */
    if (((gb->interrupt_enable & gb->io_registers[GB_IO_IF] & 0x1F) != 0)) {
        if (gb->ime) {
            gb->halted = false;
            gb->pc--;
        }
        else {
            gb->halted = false;
            gb->halt_bug = true;
        }
    }
    else {
        gb->halted = true;
        gb->allow_hdma_on_wake = (gb->io_registers[GB_IO_STAT] & 3);
    }
    gb->just_halted = true;
}

static inline __attribute__((always_inline)) void pop_rr(GB_gameboy_t *gb, uint8_t opcode)
{
    uint8_t register_id;
    register_id = ((opcode >> 4) + 1) & 3;
    gb->registers[register_id] = cycle_read(gb, gb->sp++);
    gb->registers[register_id] |= cycle_read(gb, gb->sp++) << 8;
    gb->af &= 0xFFF0; // Make sure we don't set impossible flags on F! See Blargg's PUSH AF test.
}

static inline __attribute__((always_inline)) void jp_cc_a16(GB_gameboy_t *gb, uint8_t opcode)
{
    uint16_t addr = cycle_read(gb, gb->pc++);
    addr |= (cycle_read(gb, gb->pc++) << 8);
    if (condition_code(gb, opcode)) {
        cycle_no_access(gb);
        gb->pc = addr;
    }
}

static inline __attribute__((always_inline)) void jp_a16(GB_gameboy_t *gb, uint8_t opcode)
{
    uint16_t addr = cycle_read(gb, gb->pc);
    addr |= (cycle_read(gb, gb->pc + 1) << 8);
    cycle_no_access(gb);
    gb->pc = addr;
    
}

static inline __attribute__((always_inline)) void call_cc_a16(GB_gameboy_t *gb, uint8_t opcode)
{
    uint16_t call_addr = gb->pc - 1;
    uint16_t addr = cycle_read(gb, gb->pc++);
    addr |= (cycle_read(gb, gb->pc++) << 8);
    if (condition_code(gb, opcode)) {
        cycle_oam_bug(gb, GB_REGISTER_SP);
        cycle_write(gb, --gb->sp, (gb->pc) >> 8);
        cycle_write(gb, --gb->sp, (gb->pc) & 0xFF);
        gb->pc = addr;

        GB_debugger_call_hook(gb, call_addr);
    }
}

static inline __attribute__((always_inline)) void push_rr(GB_gameboy_t *gb, uint8_t opcode)
{
    uint8_t register_id;
    cycle_oam_bug(gb, GB_REGISTER_SP);
    register_id = ((opcode >> 4) + 1) & 3;
    cycle_write(gb, --gb->sp, (gb->registers[register_id]) >> 8);
    cycle_write(gb, --gb->sp, (gb->registers[register_id]) & 0xFF);
}

static inline __attribute__((always_inline)) void add_a_d8(GB_gameboy_t *gb, uint8_t opcode)
{
    uint8_t value, a;
    value = cycle_read(gb, gb->pc++);
    a = gb->af >> 8;
    gb->af = (a + value) << 8;
    if ((uint8_t) (a + value) == 0) {
        gb->af |= GB_ZERO_FLAG;
    }
    if ((a & 0xF) + (value & 0xF) > 0x0F) {
        gb->af |= GB_HALF_CARRY_FLAG;
    }
    if (((unsigned) a) + ((unsigned) value) > 0xFF) {
        gb->af |= GB_CARRY_FLAG;
    }
}

static inline __attribute__((always_inline)) void adc_a_d8(GB_gameboy_t *gb, uint8_t opcode)
{
    uint8_t value, a, carry;
    value = cycle_read(gb, gb->pc++);
    a = gb->af >> 8;
    carry = (gb->af & GB_CARRY_FLAG) != 0;
    gb->af = (a + value + carry) << 8;

    if (gb->af == 0) {
        gb->af |= GB_ZERO_FLAG;
    }
    if ((a & 0xF) + (value & 0xF) + carry > 0x0F) {
        gb->af |= GB_HALF_CARRY_FLAG;
    }
    if (((unsigned) a) + ((unsigned) value) + carry > 0xFF) {
        gb->af |= GB_CARRY_FLAG;
    }
}

static inline __attribute__((always_inline)) void sub_a_d8(GB_gameboy_t *gb, uint8_t opcode)
{
    uint8_t value, a;
    value = cycle_read(gb, gb->pc++);
    a = gb->af >> 8;
    gb->af = ((a - value) << 8) | GB_SUBTRACT_FLAG;
    if (a == value) {
        gb->af |= GB_ZERO_FLAG;
    }
    if ((a & 0xF) < (value & 0xF)) {
        gb->af |= GB_HALF_CARRY_FLAG;
    }
    if (a < value) {
        gb->af |= GB_CARRY_FLAG;
    }
}

static inline __attribute__((always_inline)) void sbc_a_d8(GB_gameboy_t *gb, uint8_t opcode)
{
    uint8_t value, a, carry;
    value = cycle_read(gb, gb->pc++);
    a = gb->af >> 8;
    carry = (gb->af & GB_CARRY_FLAG) != 0;
    gb->af = ((a - value - carry) << 8) | GB_SUBTRACT_FLAG;

    if ((uint8_t) (a - value - carry) == 0) {
        gb->af |= GB_ZERO_FLAG;
    }
    if ((a & 0xF) < (value & 0xF) + carry) {
        gb->af |= GB_HALF_CARRY_FLAG;
    }
    if (((unsigned) a) - ((unsigned) value) - carry > 0xFF) {
        gb->af |= GB_CARRY_FLAG;
    }
}

static inline __attribute__((always_inline)) void and_a_d8(GB_gameboy_t *gb, uint8_t opcode)
{
    uint8_t value, a;
    value = cycle_read(gb, gb->pc++);
    a = gb->af >> 8;
    gb->af = ((a & value) << 8) | GB_HALF_CARRY_FLAG;
    if ((a & value) == 0) {
        gb->af |= GB_ZERO_FLAG;
    }
}

static inline __attribute__((always_inline)) void xor_a_d8(GB_gameboy_t *gb, uint8_t opcode)
{
    uint8_t value, a;
    value = cycle_read(gb, gb->pc++);
    a = gb->af >> 8;
    gb->af = (a ^ value) << 8;
    if ((a ^ value) == 0) {
        gb->af |= GB_ZERO_FLAG;
    }
}

static inline __attribute__((always_inline)) void or_a_d8(GB_gameboy_t *gb, uint8_t opcode)
{
    uint8_t value, a;
    value = cycle_read(gb, gb->pc++);
    a = gb->af >> 8;
    gb->af = (a | value) << 8;
    if ((a | value) == 0) {
        gb->af |= GB_ZERO_FLAG;
    }
}

static inline __attribute__((always_inline)) void cp_a_d8(GB_gameboy_t *gb, uint8_t opcode)
{
    uint8_t value, a;
    value = cycle_read(gb, gb->pc++);
    a = gb->af >> 8;
    gb->af &= 0xFF00;
    gb->af |= GB_SUBTRACT_FLAG;
    if (a == value) {
        gb->af |= GB_ZERO_FLAG;
    }
    if ((a & 0xF) < (value & 0xF)) {
        gb->af |= GB_HALF_CARRY_FLAG;
    }
    if (a < value) {
        gb->af |= GB_CARRY_FLAG;
    }
}

static inline __attribute__((always_inline)) void rst(GB_gameboy_t *gb, uint8_t opcode)
{
    uint16_t call_addr = gb->pc - 1;
    cycle_oam_bug(gb, GB_REGISTER_SP);
    cycle_write(gb, --gb->sp, (gb->pc) >> 8);
    cycle_write(gb, --gb->sp, (gb->pc) & 0xFF);
    gb->pc = opcode ^ 0xC7;
    GB_debugger_call_hook(gb, call_addr);
}

static inline __attribute__((always_inline)) void ret(GB_gameboy_t *gb, uint8_t opcode)
{
    GB_debugger_ret_hook(gb);
    gb->pc = cycle_read(gb, gb->sp++);
    gb->pc |= cycle_read(gb, gb->sp++) << 8;
    cycle_no_access(gb);
}

static inline __attribute__((always_inline)) void reti(GB_gameboy_t *gb, uint8_t opcode)
{
    ret(gb, opcode);
    gb->ime = true;
}

static inline __attribute__((always_inline)) void ret_cc(GB_gameboy_t *gb, uint8_t opcode)
{
    if (condition_code(gb, opcode)) {
        cycle_no_access(gb);
        ret(gb, opcode);
    }
    else {
        cycle_no_access(gb);
    }
}

static inline __attribute__((always_inline)) void call_a16(GB_gameboy_t *gb, uint8_t opcode)
{
    uint16_t call_addr = gb->pc - 1;
    uint16_t addr = cycle_read(gb, gb->pc++);
    addr |= (cycle_read(gb, gb->pc++) << 8);
    cycle_oam_bug(gb, GB_REGISTER_SP);
    cycle_write(gb, --gb->sp, (gb->pc) >> 8);
    cycle_write(gb, --gb->sp, (gb->pc) & 0xFF);
    gb->pc = addr;
    GB_debugger_call_hook(gb, call_addr);
}

static inline __attribute__((always_inline)) void ld_da8_a(GB_gameboy_t *gb, uint8_t opcode)
{
    uint8_t temp = cycle_read(gb, gb->pc++);
    cycle_write(gb, 0xFF00 + temp, gb->af >> 8);
}

static inline __attribute__((always_inline)) void ld_a_da8(GB_gameboy_t *gb, uint8_t opcode)
{
    gb->af &= 0xFF;
    uint8_t temp = cycle_read(gb, gb->pc++);
    gb->af |= cycle_read(gb, 0xFF00 + temp) << 8;
}

static inline __attribute__((always_inline)) void ld_dc_a(GB_gameboy_t *gb, uint8_t opcode)
{
    cycle_write(gb, 0xFF00 + (gb->bc & 0xFF), gb->af >> 8);
}

static inline __attribute__((always_inline)) void ld_a_dc(GB_gameboy_t *gb, uint8_t opcode)
{
    gb->af &= 0xFF;
    gb->af |= cycle_read(gb, 0xFF00 + (gb->bc & 0xFF)) << 8;
}

static inline __attribute__((always_inline)) void add_sp_r8(GB_gameboy_t *gb, uint8_t opcode)
{
    int16_t offset;
    uint16_t sp = gb->sp;
    offset = (int8_t) cycle_read(gb, gb->pc++);
    cycle_no_access(gb);
    cycle_no_access(gb);
    gb->sp += offset;

    gb->af &= 0xFF00;

    /* A new instruction, a new meaning for Half Carry! */
    if ((sp & 0xF) + (offset & 0xF) > 0xF) {
        gb->af |= GB_HALF_CARRY_FLAG;
    }

    if ((sp & 0xFF) + (offset & 0xFF) > 0xFF)  {
        gb->af |= GB_CARRY_FLAG;
    }
}

static inline __attribute__((always_inline)) void jp_hl(GB_gameboy_t *gb, uint8_t opcode)
{
    gb->pc = gb->hl;
}

static inline __attribute__((always_inline)) void ld_da16_a(GB_gameboy_t *gb, uint8_t opcode)
{
    uint16_t addr;
    addr = cycle_read(gb, gb->pc++);
    addr |= cycle_read(gb, gb->pc++) << 8;
    cycle_write(gb, addr, gb->af >> 8);
}

static inline __attribute__((always_inline)) void ld_a_da16(GB_gameboy_t *gb, uint8_t opcode)
{
    uint16_t addr;
    gb->af &= 0xFF;
    addr = cycle_read(gb, gb->pc++);
    addr |= cycle_read(gb, gb->pc++) << 8;
    gb->af |= cycle_read(gb, addr) << 8;
}

static inline __attribute__((always_inline)) void di(GB_gameboy_t *gb, uint8_t opcode)
{
    /* DI is NOT delayed, not even on a CGB. Mooneye's di_timing-GS test fails on a CGB
       for different reasons. */
    gb->ime = false;
}

static inline __attribute__((always_inline)) void ei(GB_gameboy_t *gb, uint8_t opcode)
{
    /* ei is actually "disable interrupts for one instruction, then enable them". */
    if (!gb->ime && !gb->ime_toggle) {
        gb->ime_toggle = true;
    }
}

static inline __attribute__((always_inline)) void ld_hl_sp_r8(GB_gameboy_t *gb, uint8_t opcode)
{
    int16_t offset;
    gb->af &= 0xFF00;
    offset = (int8_t) cycle_read(gb, gb->pc++);
    cycle_no_access(gb);
    gb->hl = gb->sp + offset;

    if ((gb->sp & 0xF) + (offset & 0xF) > 0xF) {
        gb->af |= GB_HALF_CARRY_FLAG;
    }

    if ((gb->sp & 0xFF)  + (offset & 0xFF) > 0xFF) {
        gb->af |= GB_CARRY_FLAG;
    }
}

static inline __attribute__((always_inline)) void ld_sp_hl(GB_gameboy_t *gb, uint8_t opcode)
{
    gb->sp = gb->hl;
    cycle_oam_bug(gb, GB_REGISTER_HL);
}

static inline __attribute__((always_inline)) void rlc_r(GB_gameboy_t *gb, uint8_t opcode)
{
    bool carry;
    uint8_t value;
    value = get_src_value(gb, opcode);
    carry = (value & 0x80) != 0;
    gb->af &= 0xFF00;
    set_src_value(gb, opcode, (value << 1) | carry);
    if (carry) {
        gb->af |= GB_CARRY_FLAG;
    }
    if (value == 0) {
        gb->af |= GB_ZERO_FLAG;
    }
}

static inline __attribute__((always_inline)) void rrc_r(GB_gameboy_t *gb, uint8_t opcode)
{
    bool carry;
    uint8_t value;
    value = get_src_value(gb, opcode);
    carry = (value & 0x01) != 0;
    gb->af &= 0xFF00;
    value = (value >> 1) | (carry << 7);
    set_src_value(gb, opcode, value);
    if (carry) {
        gb->af |= GB_CARRY_FLAG;
    }
    if (value == 0) {
        gb->af |= GB_ZERO_FLAG;
    }
}

static inline __attribute__((always_inline)) void rl_r(GB_gameboy_t *gb, uint8_t opcode)
{
    bool carry;
    uint8_t value;
    bool bit7;
    value = get_src_value(gb, opcode);
    carry = (gb->af & GB_CARRY_FLAG) != 0;
    bit7 = (value & 0x80) != 0;

    gb->af &= 0xFF00;
    value = (value << 1) | carry;
    set_src_value(gb, opcode, value);
    if (bit7) {
        gb->af |= GB_CARRY_FLAG;
    }
    if (value == 0) {
        gb->af |= GB_ZERO_FLAG;
    }
}

static inline __attribute__((always_inline)) void rr_r(GB_gameboy_t *gb, uint8_t opcode)
{
    bool carry;
    uint8_t value;
    bool bit1;

    value = get_src_value(gb, opcode);
    carry = (gb->af & GB_CARRY_FLAG) != 0;
    bit1 = (value & 0x1) != 0;

    gb->af &= 0xFF00;
    value = (value >> 1) | (carry << 7);
    set_src_value(gb, opcode, value);
    if (bit1) {
        gb->af |= GB_CARRY_FLAG;
    }
    if (value == 0) {
        gb->af |= GB_ZERO_FLAG;
    }
}

static inline __attribute__((always_inline)) void sla_r(GB_gameboy_t *gb, uint8_t opcode)
{
    uint8_t value;
    bool carry;
    value = get_src_value(gb, opcode);
    carry = (value & 0x80) != 0;
    gb->af &= 0xFF00;
    set_src_value(gb, opcode, (value << 1));
    if (carry) {
        gb->af |= GB_CARRY_FLAG;
    }
    if ((value & 0x7F) == 0) {
        gb->af |= GB_ZERO_FLAG;
    }
}

static inline __attribute__((always_inline)) void sra_r(GB_gameboy_t *gb, uint8_t opcode)
{
    uint8_t bit7;
    uint8_t value;
    value = get_src_value(gb, opcode);
    bit7 = value & 0x80;
    gb->af &= 0xFF00;
    if (value & 1) {
        gb->af |= GB_CARRY_FLAG;
    }
    value = (value >> 1) | bit7;
    set_src_value(gb, opcode, value);
    if (value == 0) {
        gb->af |= GB_ZERO_FLAG;
    }
}

static inline __attribute__((always_inline)) void srl_r(GB_gameboy_t *gb, uint8_t opcode)
{
    uint8_t value;
    value = get_src_value(gb, opcode);
    gb->af &= 0xFF00;
    set_src_value(gb, opcode, (value >> 1));
    if (value & 1) {
        gb->af |= GB_CARRY_FLAG;
    }
    if (!(value >> 1)) {
        gb->af |= GB_ZERO_FLAG;
    }
}

static inline __attribute__((always_inline)) void swap_r(GB_gameboy_t *gb, uint8_t opcode)
{
    uint8_t value;
    value = get_src_value(gb, opcode);
    gb->af &= 0xFF00;
    set_src_value(gb, opcode, (value >> 4) | (value << 4));
    if (!value) {
        gb->af |= GB_ZERO_FLAG;
    }
}

static inline __attribute__((always_inline)) void bit_r(GB_gameboy_t *gb, uint8_t opcode)
{
    uint8_t value;
    uint8_t bit;
    value = get_src_value(gb, opcode);
    bit = 1 << ((opcode >> 3) & 7);
    if ((opcode & 0xC0) == 0x40) { /* Bit */
        gb->af &= 0xFF00 | GB_CARRY_FLAG;
        gb->af |= GB_HALF_CARRY_FLAG;
        if (!(bit & value)) {
            gb->af |= GB_ZERO_FLAG;
        }
    }
    else if ((opcode & 0xC0) == 0x80) { /* res */
        set_src_value(gb, opcode, value & ~bit);
    }
    else if ((opcode & 0xC0) == 0xC0) { /* set */
        set_src_value(gb, opcode, value | bit);
    }
}

static inline __attribute__((always_inline)) void cb_prefix(GB_gameboy_t *gb, uint8_t opcode)
{
    opcode = cycle_read(gb, gb->pc++);
    /* Track A: switch dispatch with constant opcodes (same handlers as the upstream opcode >> 3 switch) */
    switch (opcode) {
        case 0x00: rlc_r(gb, 0x00); break;
        case 0x01: rlc_r(gb, 0x01); break;
        case 0x02: rlc_r(gb, 0x02); break;
        case 0x03: rlc_r(gb, 0x03); break;
        case 0x04: rlc_r(gb, 0x04); break;
        case 0x05: rlc_r(gb, 0x05); break;
        case 0x06: rlc_r(gb, 0x06); break;
        case 0x07: rlc_r(gb, 0x07); break;
        case 0x08: rrc_r(gb, 0x08); break;
        case 0x09: rrc_r(gb, 0x09); break;
        case 0x0a: rrc_r(gb, 0x0a); break;
        case 0x0b: rrc_r(gb, 0x0b); break;
        case 0x0c: rrc_r(gb, 0x0c); break;
        case 0x0d: rrc_r(gb, 0x0d); break;
        case 0x0e: rrc_r(gb, 0x0e); break;
        case 0x0f: rrc_r(gb, 0x0f); break;
        case 0x10: rl_r(gb, 0x10); break;
        case 0x11: rl_r(gb, 0x11); break;
        case 0x12: rl_r(gb, 0x12); break;
        case 0x13: rl_r(gb, 0x13); break;
        case 0x14: rl_r(gb, 0x14); break;
        case 0x15: rl_r(gb, 0x15); break;
        case 0x16: rl_r(gb, 0x16); break;
        case 0x17: rl_r(gb, 0x17); break;
        case 0x18: rr_r(gb, 0x18); break;
        case 0x19: rr_r(gb, 0x19); break;
        case 0x1a: rr_r(gb, 0x1a); break;
        case 0x1b: rr_r(gb, 0x1b); break;
        case 0x1c: rr_r(gb, 0x1c); break;
        case 0x1d: rr_r(gb, 0x1d); break;
        case 0x1e: rr_r(gb, 0x1e); break;
        case 0x1f: rr_r(gb, 0x1f); break;
        case 0x20: sla_r(gb, 0x20); break;
        case 0x21: sla_r(gb, 0x21); break;
        case 0x22: sla_r(gb, 0x22); break;
        case 0x23: sla_r(gb, 0x23); break;
        case 0x24: sla_r(gb, 0x24); break;
        case 0x25: sla_r(gb, 0x25); break;
        case 0x26: sla_r(gb, 0x26); break;
        case 0x27: sla_r(gb, 0x27); break;
        case 0x28: sra_r(gb, 0x28); break;
        case 0x29: sra_r(gb, 0x29); break;
        case 0x2a: sra_r(gb, 0x2a); break;
        case 0x2b: sra_r(gb, 0x2b); break;
        case 0x2c: sra_r(gb, 0x2c); break;
        case 0x2d: sra_r(gb, 0x2d); break;
        case 0x2e: sra_r(gb, 0x2e); break;
        case 0x2f: sra_r(gb, 0x2f); break;
        case 0x30: swap_r(gb, 0x30); break;
        case 0x31: swap_r(gb, 0x31); break;
        case 0x32: swap_r(gb, 0x32); break;
        case 0x33: swap_r(gb, 0x33); break;
        case 0x34: swap_r(gb, 0x34); break;
        case 0x35: swap_r(gb, 0x35); break;
        case 0x36: swap_r(gb, 0x36); break;
        case 0x37: swap_r(gb, 0x37); break;
        case 0x38: srl_r(gb, 0x38); break;
        case 0x39: srl_r(gb, 0x39); break;
        case 0x3a: srl_r(gb, 0x3a); break;
        case 0x3b: srl_r(gb, 0x3b); break;
        case 0x3c: srl_r(gb, 0x3c); break;
        case 0x3d: srl_r(gb, 0x3d); break;
        case 0x3e: srl_r(gb, 0x3e); break;
        case 0x3f: srl_r(gb, 0x3f); break;
        case 0x40: bit_r(gb, 0x40); break;
        case 0x41: bit_r(gb, 0x41); break;
        case 0x42: bit_r(gb, 0x42); break;
        case 0x43: bit_r(gb, 0x43); break;
        case 0x44: bit_r(gb, 0x44); break;
        case 0x45: bit_r(gb, 0x45); break;
        case 0x46: bit_r(gb, 0x46); break;
        case 0x47: bit_r(gb, 0x47); break;
        case 0x48: bit_r(gb, 0x48); break;
        case 0x49: bit_r(gb, 0x49); break;
        case 0x4a: bit_r(gb, 0x4a); break;
        case 0x4b: bit_r(gb, 0x4b); break;
        case 0x4c: bit_r(gb, 0x4c); break;
        case 0x4d: bit_r(gb, 0x4d); break;
        case 0x4e: bit_r(gb, 0x4e); break;
        case 0x4f: bit_r(gb, 0x4f); break;
        case 0x50: bit_r(gb, 0x50); break;
        case 0x51: bit_r(gb, 0x51); break;
        case 0x52: bit_r(gb, 0x52); break;
        case 0x53: bit_r(gb, 0x53); break;
        case 0x54: bit_r(gb, 0x54); break;
        case 0x55: bit_r(gb, 0x55); break;
        case 0x56: bit_r(gb, 0x56); break;
        case 0x57: bit_r(gb, 0x57); break;
        case 0x58: bit_r(gb, 0x58); break;
        case 0x59: bit_r(gb, 0x59); break;
        case 0x5a: bit_r(gb, 0x5a); break;
        case 0x5b: bit_r(gb, 0x5b); break;
        case 0x5c: bit_r(gb, 0x5c); break;
        case 0x5d: bit_r(gb, 0x5d); break;
        case 0x5e: bit_r(gb, 0x5e); break;
        case 0x5f: bit_r(gb, 0x5f); break;
        case 0x60: bit_r(gb, 0x60); break;
        case 0x61: bit_r(gb, 0x61); break;
        case 0x62: bit_r(gb, 0x62); break;
        case 0x63: bit_r(gb, 0x63); break;
        case 0x64: bit_r(gb, 0x64); break;
        case 0x65: bit_r(gb, 0x65); break;
        case 0x66: bit_r(gb, 0x66); break;
        case 0x67: bit_r(gb, 0x67); break;
        case 0x68: bit_r(gb, 0x68); break;
        case 0x69: bit_r(gb, 0x69); break;
        case 0x6a: bit_r(gb, 0x6a); break;
        case 0x6b: bit_r(gb, 0x6b); break;
        case 0x6c: bit_r(gb, 0x6c); break;
        case 0x6d: bit_r(gb, 0x6d); break;
        case 0x6e: bit_r(gb, 0x6e); break;
        case 0x6f: bit_r(gb, 0x6f); break;
        case 0x70: bit_r(gb, 0x70); break;
        case 0x71: bit_r(gb, 0x71); break;
        case 0x72: bit_r(gb, 0x72); break;
        case 0x73: bit_r(gb, 0x73); break;
        case 0x74: bit_r(gb, 0x74); break;
        case 0x75: bit_r(gb, 0x75); break;
        case 0x76: bit_r(gb, 0x76); break;
        case 0x77: bit_r(gb, 0x77); break;
        case 0x78: bit_r(gb, 0x78); break;
        case 0x79: bit_r(gb, 0x79); break;
        case 0x7a: bit_r(gb, 0x7a); break;
        case 0x7b: bit_r(gb, 0x7b); break;
        case 0x7c: bit_r(gb, 0x7c); break;
        case 0x7d: bit_r(gb, 0x7d); break;
        case 0x7e: bit_r(gb, 0x7e); break;
        case 0x7f: bit_r(gb, 0x7f); break;
        case 0x80: bit_r(gb, 0x80); break;
        case 0x81: bit_r(gb, 0x81); break;
        case 0x82: bit_r(gb, 0x82); break;
        case 0x83: bit_r(gb, 0x83); break;
        case 0x84: bit_r(gb, 0x84); break;
        case 0x85: bit_r(gb, 0x85); break;
        case 0x86: bit_r(gb, 0x86); break;
        case 0x87: bit_r(gb, 0x87); break;
        case 0x88: bit_r(gb, 0x88); break;
        case 0x89: bit_r(gb, 0x89); break;
        case 0x8a: bit_r(gb, 0x8a); break;
        case 0x8b: bit_r(gb, 0x8b); break;
        case 0x8c: bit_r(gb, 0x8c); break;
        case 0x8d: bit_r(gb, 0x8d); break;
        case 0x8e: bit_r(gb, 0x8e); break;
        case 0x8f: bit_r(gb, 0x8f); break;
        case 0x90: bit_r(gb, 0x90); break;
        case 0x91: bit_r(gb, 0x91); break;
        case 0x92: bit_r(gb, 0x92); break;
        case 0x93: bit_r(gb, 0x93); break;
        case 0x94: bit_r(gb, 0x94); break;
        case 0x95: bit_r(gb, 0x95); break;
        case 0x96: bit_r(gb, 0x96); break;
        case 0x97: bit_r(gb, 0x97); break;
        case 0x98: bit_r(gb, 0x98); break;
        case 0x99: bit_r(gb, 0x99); break;
        case 0x9a: bit_r(gb, 0x9a); break;
        case 0x9b: bit_r(gb, 0x9b); break;
        case 0x9c: bit_r(gb, 0x9c); break;
        case 0x9d: bit_r(gb, 0x9d); break;
        case 0x9e: bit_r(gb, 0x9e); break;
        case 0x9f: bit_r(gb, 0x9f); break;
        case 0xa0: bit_r(gb, 0xa0); break;
        case 0xa1: bit_r(gb, 0xa1); break;
        case 0xa2: bit_r(gb, 0xa2); break;
        case 0xa3: bit_r(gb, 0xa3); break;
        case 0xa4: bit_r(gb, 0xa4); break;
        case 0xa5: bit_r(gb, 0xa5); break;
        case 0xa6: bit_r(gb, 0xa6); break;
        case 0xa7: bit_r(gb, 0xa7); break;
        case 0xa8: bit_r(gb, 0xa8); break;
        case 0xa9: bit_r(gb, 0xa9); break;
        case 0xaa: bit_r(gb, 0xaa); break;
        case 0xab: bit_r(gb, 0xab); break;
        case 0xac: bit_r(gb, 0xac); break;
        case 0xad: bit_r(gb, 0xad); break;
        case 0xae: bit_r(gb, 0xae); break;
        case 0xaf: bit_r(gb, 0xaf); break;
        case 0xb0: bit_r(gb, 0xb0); break;
        case 0xb1: bit_r(gb, 0xb1); break;
        case 0xb2: bit_r(gb, 0xb2); break;
        case 0xb3: bit_r(gb, 0xb3); break;
        case 0xb4: bit_r(gb, 0xb4); break;
        case 0xb5: bit_r(gb, 0xb5); break;
        case 0xb6: bit_r(gb, 0xb6); break;
        case 0xb7: bit_r(gb, 0xb7); break;
        case 0xb8: bit_r(gb, 0xb8); break;
        case 0xb9: bit_r(gb, 0xb9); break;
        case 0xba: bit_r(gb, 0xba); break;
        case 0xbb: bit_r(gb, 0xbb); break;
        case 0xbc: bit_r(gb, 0xbc); break;
        case 0xbd: bit_r(gb, 0xbd); break;
        case 0xbe: bit_r(gb, 0xbe); break;
        case 0xbf: bit_r(gb, 0xbf); break;
        case 0xc0: bit_r(gb, 0xc0); break;
        case 0xc1: bit_r(gb, 0xc1); break;
        case 0xc2: bit_r(gb, 0xc2); break;
        case 0xc3: bit_r(gb, 0xc3); break;
        case 0xc4: bit_r(gb, 0xc4); break;
        case 0xc5: bit_r(gb, 0xc5); break;
        case 0xc6: bit_r(gb, 0xc6); break;
        case 0xc7: bit_r(gb, 0xc7); break;
        case 0xc8: bit_r(gb, 0xc8); break;
        case 0xc9: bit_r(gb, 0xc9); break;
        case 0xca: bit_r(gb, 0xca); break;
        case 0xcb: bit_r(gb, 0xcb); break;
        case 0xcc: bit_r(gb, 0xcc); break;
        case 0xcd: bit_r(gb, 0xcd); break;
        case 0xce: bit_r(gb, 0xce); break;
        case 0xcf: bit_r(gb, 0xcf); break;
        case 0xd0: bit_r(gb, 0xd0); break;
        case 0xd1: bit_r(gb, 0xd1); break;
        case 0xd2: bit_r(gb, 0xd2); break;
        case 0xd3: bit_r(gb, 0xd3); break;
        case 0xd4: bit_r(gb, 0xd4); break;
        case 0xd5: bit_r(gb, 0xd5); break;
        case 0xd6: bit_r(gb, 0xd6); break;
        case 0xd7: bit_r(gb, 0xd7); break;
        case 0xd8: bit_r(gb, 0xd8); break;
        case 0xd9: bit_r(gb, 0xd9); break;
        case 0xda: bit_r(gb, 0xda); break;
        case 0xdb: bit_r(gb, 0xdb); break;
        case 0xdc: bit_r(gb, 0xdc); break;
        case 0xdd: bit_r(gb, 0xdd); break;
        case 0xde: bit_r(gb, 0xde); break;
        case 0xdf: bit_r(gb, 0xdf); break;
        case 0xe0: bit_r(gb, 0xe0); break;
        case 0xe1: bit_r(gb, 0xe1); break;
        case 0xe2: bit_r(gb, 0xe2); break;
        case 0xe3: bit_r(gb, 0xe3); break;
        case 0xe4: bit_r(gb, 0xe4); break;
        case 0xe5: bit_r(gb, 0xe5); break;
        case 0xe6: bit_r(gb, 0xe6); break;
        case 0xe7: bit_r(gb, 0xe7); break;
        case 0xe8: bit_r(gb, 0xe8); break;
        case 0xe9: bit_r(gb, 0xe9); break;
        case 0xea: bit_r(gb, 0xea); break;
        case 0xeb: bit_r(gb, 0xeb); break;
        case 0xec: bit_r(gb, 0xec); break;
        case 0xed: bit_r(gb, 0xed); break;
        case 0xee: bit_r(gb, 0xee); break;
        case 0xef: bit_r(gb, 0xef); break;
        case 0xf0: bit_r(gb, 0xf0); break;
        case 0xf1: bit_r(gb, 0xf1); break;
        case 0xf2: bit_r(gb, 0xf2); break;
        case 0xf3: bit_r(gb, 0xf3); break;
        case 0xf4: bit_r(gb, 0xf4); break;
        case 0xf5: bit_r(gb, 0xf5); break;
        case 0xf6: bit_r(gb, 0xf6); break;
        case 0xf7: bit_r(gb, 0xf7); break;
        case 0xf8: bit_r(gb, 0xf8); break;
        case 0xf9: bit_r(gb, 0xf9); break;
        case 0xfa: bit_r(gb, 0xfa); break;
        case 0xfb: bit_r(gb, 0xfb); break;
        case 0xfc: bit_r(gb, 0xfc); break;
        case 0xfd: bit_r(gb, 0xfd); break;
        case 0xfe: bit_r(gb, 0xfe); break;
        case 0xff: bit_r(gb, 0xff); break;
    }
}
/* Track A: switch dispatch. Every handler is inlined with a constant opcode, so operand decoding
   folds away and there is no indirect call or handler prologue. Same handlers, same order of effects. */
static inline __attribute__((always_inline)) void execute_opcode(GB_gameboy_t *gb, uint8_t opcode)
{
    switch (opcode) {
        case 0x00: nop(gb, 0x00); break;
        case 0x01: ld_rr_d16(gb, 0x01); break;
        case 0x02: ld_drr_a(gb, 0x02); break;
        case 0x03: inc_rr(gb, 0x03); break;
        case 0x04: inc_hr(gb, 0x04); break;
        case 0x05: dec_hr(gb, 0x05); break;
        case 0x06: ld_hr_d8(gb, 0x06); break;
        case 0x07: rlca(gb, 0x07); break;
        case 0x08: ld_da16_sp(gb, 0x08); break;
        case 0x09: add_hl_rr(gb, 0x09); break;
        case 0x0a: ld_a_drr(gb, 0x0a); break;
        case 0x0b: dec_rr(gb, 0x0b); break;
        case 0x0c: inc_lr(gb, 0x0c); break;
        case 0x0d: dec_lr(gb, 0x0d); break;
        case 0x0e: ld_lr_d8(gb, 0x0e); break;
        case 0x0f: rrca(gb, 0x0f); break;
        case 0x10: stop(gb, 0x10); break;
        case 0x11: ld_rr_d16(gb, 0x11); break;
        case 0x12: ld_drr_a(gb, 0x12); break;
        case 0x13: inc_rr(gb, 0x13); break;
        case 0x14: inc_hr(gb, 0x14); break;
        case 0x15: dec_hr(gb, 0x15); break;
        case 0x16: ld_hr_d8(gb, 0x16); break;
        case 0x17: rla(gb, 0x17); break;
        case 0x18: jr_r8(gb, 0x18); break;
        case 0x19: add_hl_rr(gb, 0x19); break;
        case 0x1a: ld_a_drr(gb, 0x1a); break;
        case 0x1b: dec_rr(gb, 0x1b); break;
        case 0x1c: inc_lr(gb, 0x1c); break;
        case 0x1d: dec_lr(gb, 0x1d); break;
        case 0x1e: ld_lr_d8(gb, 0x1e); break;
        case 0x1f: rra(gb, 0x1f); break;
        case 0x20: jr_cc_r8(gb, 0x20); break;
        case 0x21: ld_rr_d16(gb, 0x21); break;
        case 0x22: ld_dhli_a(gb, 0x22); break;
        case 0x23: inc_rr(gb, 0x23); break;
        case 0x24: inc_hr(gb, 0x24); break;
        case 0x25: dec_hr(gb, 0x25); break;
        case 0x26: ld_hr_d8(gb, 0x26); break;
        case 0x27: daa(gb, 0x27); break;
        case 0x28: jr_cc_r8(gb, 0x28); break;
        case 0x29: add_hl_rr(gb, 0x29); break;
        case 0x2a: ld_a_dhli(gb, 0x2a); break;
        case 0x2b: dec_rr(gb, 0x2b); break;
        case 0x2c: inc_lr(gb, 0x2c); break;
        case 0x2d: dec_lr(gb, 0x2d); break;
        case 0x2e: ld_lr_d8(gb, 0x2e); break;
        case 0x2f: cpl(gb, 0x2f); break;
        case 0x30: jr_cc_r8(gb, 0x30); break;
        case 0x31: ld_rr_d16(gb, 0x31); break;
        case 0x32: ld_dhld_a(gb, 0x32); break;
        case 0x33: inc_rr(gb, 0x33); break;
        case 0x34: inc_dhl(gb, 0x34); break;
        case 0x35: dec_dhl(gb, 0x35); break;
        case 0x36: ld_dhl_d8(gb, 0x36); break;
        case 0x37: scf(gb, 0x37); break;
        case 0x38: jr_cc_r8(gb, 0x38); break;
        case 0x39: add_hl_rr(gb, 0x39); break;
        case 0x3a: ld_a_dhld(gb, 0x3a); break;
        case 0x3b: dec_rr(gb, 0x3b); break;
        case 0x3c: inc_hr(gb, 0x3c); break;
        case 0x3d: dec_hr(gb, 0x3d); break;
        case 0x3e: ld_hr_d8(gb, 0x3e); break;
        case 0x3f: ccf(gb, 0x3f); break;
        case 0x40: ld_b_b(gb, 0x40); break;
        case 0x41: ld_b_c(gb, 0x41); break;
        case 0x42: ld_b_d(gb, 0x42); break;
        case 0x43: ld_b_e(gb, 0x43); break;
        case 0x44: ld_b_h(gb, 0x44); break;
        case 0x45: ld_b_l(gb, 0x45); break;
        case 0x46: ld_b_dhl(gb, 0x46); break;
        case 0x47: ld_b_a(gb, 0x47); break;
        case 0x48: ld_c_b(gb, 0x48); break;
        case 0x49: nop(gb, 0x49); break;
        case 0x4a: ld_c_d(gb, 0x4a); break;
        case 0x4b: ld_c_e(gb, 0x4b); break;
        case 0x4c: ld_c_h(gb, 0x4c); break;
        case 0x4d: ld_c_l(gb, 0x4d); break;
        case 0x4e: ld_c_dhl(gb, 0x4e); break;
        case 0x4f: ld_c_a(gb, 0x4f); break;
        case 0x50: ld_d_b(gb, 0x50); break;
        case 0x51: ld_d_c(gb, 0x51); break;
        case 0x52: nop(gb, 0x52); break;
        case 0x53: ld_d_e(gb, 0x53); break;
        case 0x54: ld_d_h(gb, 0x54); break;
        case 0x55: ld_d_l(gb, 0x55); break;
        case 0x56: ld_d_dhl(gb, 0x56); break;
        case 0x57: ld_d_a(gb, 0x57); break;
        case 0x58: ld_e_b(gb, 0x58); break;
        case 0x59: ld_e_c(gb, 0x59); break;
        case 0x5a: ld_e_d(gb, 0x5a); break;
        case 0x5b: nop(gb, 0x5b); break;
        case 0x5c: ld_e_h(gb, 0x5c); break;
        case 0x5d: ld_e_l(gb, 0x5d); break;
        case 0x5e: ld_e_dhl(gb, 0x5e); break;
        case 0x5f: ld_e_a(gb, 0x5f); break;
        case 0x60: ld_h_b(gb, 0x60); break;
        case 0x61: ld_h_c(gb, 0x61); break;
        case 0x62: ld_h_d(gb, 0x62); break;
        case 0x63: ld_h_e(gb, 0x63); break;
        case 0x64: nop(gb, 0x64); break;
        case 0x65: ld_h_l(gb, 0x65); break;
        case 0x66: ld_h_dhl(gb, 0x66); break;
        case 0x67: ld_h_a(gb, 0x67); break;
        case 0x68: ld_l_b(gb, 0x68); break;
        case 0x69: ld_l_c(gb, 0x69); break;
        case 0x6a: ld_l_d(gb, 0x6a); break;
        case 0x6b: ld_l_e(gb, 0x6b); break;
        case 0x6c: ld_l_h(gb, 0x6c); break;
        case 0x6d: nop(gb, 0x6d); break;
        case 0x6e: ld_l_dhl(gb, 0x6e); break;
        case 0x6f: ld_l_a(gb, 0x6f); break;
        case 0x70: ld_dhl_b(gb, 0x70); break;
        case 0x71: ld_dhl_c(gb, 0x71); break;
        case 0x72: ld_dhl_d(gb, 0x72); break;
        case 0x73: ld_dhl_e(gb, 0x73); break;
        case 0x74: ld_dhl_h(gb, 0x74); break;
        case 0x75: ld_dhl_l(gb, 0x75); break;
        case 0x76: halt(gb, 0x76); break;
        case 0x77: ld_dhl_a(gb, 0x77); break;
        case 0x78: ld_a_b(gb, 0x78); break;
        case 0x79: ld_a_c(gb, 0x79); break;
        case 0x7a: ld_a_d(gb, 0x7a); break;
        case 0x7b: ld_a_e(gb, 0x7b); break;
        case 0x7c: ld_a_h(gb, 0x7c); break;
        case 0x7d: ld_a_l(gb, 0x7d); break;
        case 0x7e: ld_a_dhl(gb, 0x7e); break;
        case 0x7f: nop(gb, 0x7f); break;
        case 0x80: add_a_r(gb, 0x80); break;
        case 0x81: add_a_r(gb, 0x81); break;
        case 0x82: add_a_r(gb, 0x82); break;
        case 0x83: add_a_r(gb, 0x83); break;
        case 0x84: add_a_r(gb, 0x84); break;
        case 0x85: add_a_r(gb, 0x85); break;
        case 0x86: add_a_r(gb, 0x86); break;
        case 0x87: add_a_r(gb, 0x87); break;
        case 0x88: adc_a_r(gb, 0x88); break;
        case 0x89: adc_a_r(gb, 0x89); break;
        case 0x8a: adc_a_r(gb, 0x8a); break;
        case 0x8b: adc_a_r(gb, 0x8b); break;
        case 0x8c: adc_a_r(gb, 0x8c); break;
        case 0x8d: adc_a_r(gb, 0x8d); break;
        case 0x8e: adc_a_r(gb, 0x8e); break;
        case 0x8f: adc_a_r(gb, 0x8f); break;
        case 0x90: sub_a_r(gb, 0x90); break;
        case 0x91: sub_a_r(gb, 0x91); break;
        case 0x92: sub_a_r(gb, 0x92); break;
        case 0x93: sub_a_r(gb, 0x93); break;
        case 0x94: sub_a_r(gb, 0x94); break;
        case 0x95: sub_a_r(gb, 0x95); break;
        case 0x96: sub_a_r(gb, 0x96); break;
        case 0x97: sub_a_r(gb, 0x97); break;
        case 0x98: sbc_a_r(gb, 0x98); break;
        case 0x99: sbc_a_r(gb, 0x99); break;
        case 0x9a: sbc_a_r(gb, 0x9a); break;
        case 0x9b: sbc_a_r(gb, 0x9b); break;
        case 0x9c: sbc_a_r(gb, 0x9c); break;
        case 0x9d: sbc_a_r(gb, 0x9d); break;
        case 0x9e: sbc_a_r(gb, 0x9e); break;
        case 0x9f: sbc_a_r(gb, 0x9f); break;
        case 0xa0: and_a_r(gb, 0xa0); break;
        case 0xa1: and_a_r(gb, 0xa1); break;
        case 0xa2: and_a_r(gb, 0xa2); break;
        case 0xa3: and_a_r(gb, 0xa3); break;
        case 0xa4: and_a_r(gb, 0xa4); break;
        case 0xa5: and_a_r(gb, 0xa5); break;
        case 0xa6: and_a_r(gb, 0xa6); break;
        case 0xa7: and_a_r(gb, 0xa7); break;
        case 0xa8: xor_a_r(gb, 0xa8); break;
        case 0xa9: xor_a_r(gb, 0xa9); break;
        case 0xaa: xor_a_r(gb, 0xaa); break;
        case 0xab: xor_a_r(gb, 0xab); break;
        case 0xac: xor_a_r(gb, 0xac); break;
        case 0xad: xor_a_r(gb, 0xad); break;
        case 0xae: xor_a_r(gb, 0xae); break;
        case 0xaf: xor_a_r(gb, 0xaf); break;
        case 0xb0: or_a_r(gb, 0xb0); break;
        case 0xb1: or_a_r(gb, 0xb1); break;
        case 0xb2: or_a_r(gb, 0xb2); break;
        case 0xb3: or_a_r(gb, 0xb3); break;
        case 0xb4: or_a_r(gb, 0xb4); break;
        case 0xb5: or_a_r(gb, 0xb5); break;
        case 0xb6: or_a_r(gb, 0xb6); break;
        case 0xb7: or_a_r(gb, 0xb7); break;
        case 0xb8: cp_a_r(gb, 0xb8); break;
        case 0xb9: cp_a_r(gb, 0xb9); break;
        case 0xba: cp_a_r(gb, 0xba); break;
        case 0xbb: cp_a_r(gb, 0xbb); break;
        case 0xbc: cp_a_r(gb, 0xbc); break;
        case 0xbd: cp_a_r(gb, 0xbd); break;
        case 0xbe: cp_a_r(gb, 0xbe); break;
        case 0xbf: cp_a_r(gb, 0xbf); break;
        case 0xc0: ret_cc(gb, 0xc0); break;
        case 0xc1: pop_rr(gb, 0xc1); break;
        case 0xc2: jp_cc_a16(gb, 0xc2); break;
        case 0xc3: jp_a16(gb, 0xc3); break;
        case 0xc4: call_cc_a16(gb, 0xc4); break;
        case 0xc5: push_rr(gb, 0xc5); break;
        case 0xc6: add_a_d8(gb, 0xc6); break;
        case 0xc7: rst(gb, 0xc7); break;
        case 0xc8: ret_cc(gb, 0xc8); break;
        case 0xc9: ret(gb, 0xc9); break;
        case 0xca: jp_cc_a16(gb, 0xca); break;
        case 0xcb: cb_prefix(gb, 0xcb); break;
        case 0xcc: call_cc_a16(gb, 0xcc); break;
        case 0xcd: call_a16(gb, 0xcd); break;
        case 0xce: adc_a_d8(gb, 0xce); break;
        case 0xcf: rst(gb, 0xcf); break;
        case 0xd0: ret_cc(gb, 0xd0); break;
        case 0xd1: pop_rr(gb, 0xd1); break;
        case 0xd2: jp_cc_a16(gb, 0xd2); break;
        case 0xd3: ill(gb, 0xd3); break;
        case 0xd4: call_cc_a16(gb, 0xd4); break;
        case 0xd5: push_rr(gb, 0xd5); break;
        case 0xd6: sub_a_d8(gb, 0xd6); break;
        case 0xd7: rst(gb, 0xd7); break;
        case 0xd8: ret_cc(gb, 0xd8); break;
        case 0xd9: reti(gb, 0xd9); break;
        case 0xda: jp_cc_a16(gb, 0xda); break;
        case 0xdb: ill(gb, 0xdb); break;
        case 0xdc: call_cc_a16(gb, 0xdc); break;
        case 0xdd: ill(gb, 0xdd); break;
        case 0xde: sbc_a_d8(gb, 0xde); break;
        case 0xdf: rst(gb, 0xdf); break;
        case 0xe0: ld_da8_a(gb, 0xe0); break;
        case 0xe1: pop_rr(gb, 0xe1); break;
        case 0xe2: ld_dc_a(gb, 0xe2); break;
        case 0xe3: ill(gb, 0xe3); break;
        case 0xe4: ill(gb, 0xe4); break;
        case 0xe5: push_rr(gb, 0xe5); break;
        case 0xe6: and_a_d8(gb, 0xe6); break;
        case 0xe7: rst(gb, 0xe7); break;
        case 0xe8: add_sp_r8(gb, 0xe8); break;
        case 0xe9: jp_hl(gb, 0xe9); break;
        case 0xea: ld_da16_a(gb, 0xea); break;
        case 0xeb: ill(gb, 0xeb); break;
        case 0xec: ill(gb, 0xec); break;
        case 0xed: ill(gb, 0xed); break;
        case 0xee: xor_a_d8(gb, 0xee); break;
        case 0xef: rst(gb, 0xef); break;
        case 0xf0: ld_a_da8(gb, 0xf0); break;
        case 0xf1: pop_rr(gb, 0xf1); break;
        case 0xf2: ld_a_dc(gb, 0xf2); break;
        case 0xf3: di(gb, 0xf3); break;
        case 0xf4: ill(gb, 0xf4); break;
        case 0xf5: push_rr(gb, 0xf5); break;
        case 0xf6: or_a_d8(gb, 0xf6); break;
        case 0xf7: rst(gb, 0xf7); break;
        case 0xf8: ld_hl_sp_r8(gb, 0xf8); break;
        case 0xf9: ld_sp_hl(gb, 0xf9); break;
        case 0xfa: ld_a_da16(gb, 0xfa); break;
        case 0xfb: ei(gb, 0xfb); break;
        case 0xfc: ill(gb, 0xfc); break;
        case 0xfd: ill(gb, 0xfd); break;
        case 0xfe: cp_a_d8(gb, 0xfe); break;
        case 0xff: rst(gb, 0xff); break;
    }
}

__attribute__((always_inline)) inline void GB_cpu_run(GB_gameboy_t *gb)
{
    /* Fast path (track A): plain run mode. No STOP/HALT, no pending IME toggle, and no interrupt
       dispatch or GB_timing_sync this iteration, so everything before "Run mode" below is a no-op
       apart from clearing just_halted. */
    if (likely(!(gb->stopped | gb->halted | gb->ime_toggle)) &&
        likely(!gb->ime || !(gb->interrupt_enable & ((gb->io_registers[GB_IO_IF] & 0x1F) | 0x10)))) {
        gb->just_halted = false;
        goto run_mode;
    }
    
    if (unlikely(gb->stopped)) {
        GB_timing_sync(gb);
        GB_advance_cycles(gb, 4);
        if ((gb->io_registers[GB_IO_JOYP] & 0x30) != 0x30) {
            gb->joyp_accessed = true;
        }
        if ((gb->io_registers[GB_IO_JOYP] & 0xF) != 0xF) {
            leave_stop_mode(gb);
            GB_advance_cycles(gb, 8);
        }
        return;
    }
    
    if (gb->halted && GB_halt_fast_forward_may_run(gb) && GB_halt_fast_forward(gb)) {
        return;
    }
    
    if ((gb->interrupt_enable & 0x10) && (gb->ime || gb->halted)) {
        GB_timing_sync(gb);
    }
    
    if (gb->halted && !GB_is_cgb(gb) && !gb->just_halted) {
        GB_advance_cycles(gb, 2);
    }
    
    uint8_t interrupt_queue = gb->interrupt_enable & gb->io_registers[GB_IO_IF] & 0x1F;
    
    if (gb->halted) {
        GB_advance_cycles(gb, (GB_is_cgb(gb) || gb->just_halted) ? 4 : 2);
    }
    gb->just_halted = false;

    bool effective_ime = gb->ime;
    if (gb->ime_toggle) {
        gb->ime = !gb->ime;
        gb->ime_toggle = false;
    }

    /* Wake up from HALT mode without calling interrupt code. */
    if (gb->halted && !effective_ime && interrupt_queue) {
        gb->halted = false;
        if (gb->hdma_on_hblank && (gb->io_registers[GB_IO_STAT] & 3) == 0 && gb->allow_hdma_on_wake) {
            gb->hdma_on = true;
        }
        gb->dma_cycles = 4;
        GB_dma_run(gb);
        gb->speed_switch_halt_countdown = 0;
    }
    
    /* Call interrupt */
    else if (unlikely(effective_ime && interrupt_queue)) {
        gb->halted = false;
        if (gb->hdma_on_hblank && (gb->io_registers[GB_IO_STAT] & 3) == 0 && gb->allow_hdma_on_wake) {
            gb->hdma_on = true;
        }
        // TODO: verify the timing!
        gb->dma_cycles = 4;
        GB_dma_run(gb);
        gb->speed_switch_halt_countdown = 0;
        uint16_t call_addr = gb->pc;
        
        cycle_read(gb, gb->pc++);
        cycle_oam_bug(gb, GB_REGISTER_PC);
        gb->pc--;
        GB_trigger_oam_bug(gb, gb->sp); /* Todo: test T-cycle timing */
        cycle_no_access(gb);
        
        cycle_write(gb, --gb->sp, (gb->pc) >> 8);
        interrupt_queue = gb->interrupt_enable;
        
        if (gb->sp == GB_IO_IF + 0xFF00 + 1) {
            gb->sp--;
            interrupt_queue &= cycle_write_if(gb, (gb->pc) & 0xFF);
        }
        else {
            cycle_write(gb, --gb->sp, (gb->pc) & 0xFF);
            interrupt_queue &= (gb->io_registers[GB_IO_IF]) & 0x1F;
        }
        
        if (interrupt_queue) {
            uint8_t interrupt_bit = 0;
            while (!(interrupt_queue & 1)) {
                interrupt_queue >>= 1;
                interrupt_bit++;
            }
            assert(gb->pending_cycles > 2);
            gb->pending_cycles -= 2;
            flush_pending_cycles(gb);
            gb->pending_cycles = 2;
            gb->io_registers[GB_IO_IF] &= ~(1 << interrupt_bit);
            gb->pc = interrupt_bit * 8 + 0x40;
        }
        else {
            gb->pc = 0;
        }
        gb->ime = false;
        GB_debugger_call_hook(gb, call_addr);
    }
    /* Run mode */
    else if (!gb->halted) {
    run_mode:;
        uint8_t opcode = cycle_read(gb, gb->pc++);
        if (unlikely(gb->hdma_on)) {
            GB_hdma_run(gb);
        }
        if (unlikely(gb->execution_callback)) {
            gb->execution_callback(gb, gb->pc - 1, opcode);
        }
        if (unlikely(gb->halt_bug)) {
            gb->pc--;
            gb->halt_bug = false;
        }
        execute_opcode(gb, opcode);
    }
    
    flush_pending_cycles(gb);
}
