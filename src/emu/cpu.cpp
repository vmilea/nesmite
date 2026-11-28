#include <emu/cpu.hpp>
#include <base/log.hpp>
#include <emu/emu_cpu.hpp>
#include <emu/serializer.hpp>
#include <cstdlib>
#include <cstring>

namespace mite {

// in cpu.interrupt_flag_history
static constexpr u32 NMI_BITS = 0xAAAAAAAA;
static constexpr u32 NMI_LATCHED = 0xAAAAA000; // in the newest cycle or before
static constexpr u32 NMI_DUE = 0xAAAA0000; // taken at the fetch: 2 or more cycles before it
static constexpr u32 IRQ_DUE = 0x00010000; // taken at the fetch: 2 cycles before it

// Without misaligned loads (Hazard3, M0+), the operand's bytes are read one by one.
#if defined(__riscv) || defined(__ARM_ARCH_6M__)
#define SPLIT_OPERAND
#endif

#define SYNC()                                cpu_sync(budget)
#define READ_IRAM(addr)                       cpu_read_i_ram(budget, addr)
#define READ_ZP_U16(addr)                     cpu_read_zp_u16(budget, addr)
#define READ(addr)                            cpu_read(budget, addr)
#define PURE_READ_U16(addr)                   cpu_pure_read_u16(budget, addr)
#define DUMMY_READ(addr)                      cpu_dummy_read(budget, addr)
#define IGNORABLE_READ(addr)                  cpu_ignorable_read(budget, addr)
#define WRITE_IRAM(addr, val)                 cpu_write_i_ram(budget, addr, (u8)(val))
#define TWO_STAGE_WRITE_IRAM(addr, val)       cpu_two_stage_write_i_ram(budget, addr, (u8)(val))
#define WRITE(addr, val)                      cpu_write(budget, addr, (u8)(val))
#define TWO_STAGE_WRITE(addr, dummy_val, val) cpu_two_stage_write(budget, addr, (u8)dummy_val, (u8)(val))

//
// address manipulation
//

MITE_ALWAYS_INLINE static u16 non_crossing_add(u16 addr, u32 offset)
{
    return (addr & 0xFF00) | ((addr + offset) & 0x00FF);
}

//
// stack pointer
//

MITE_ALWAYS_INLINE static u16 s_top()
{
    return (u16)(0x0100 | cpu.s);
}

MITE_ALWAYS_INLINE static u16 s_push()
{
    u16 top = s_top();
    cpu.s = (cpu.s - 1) & 0xFF;
    return top;
}

MITE_ALWAYS_INLINE static u16 s_pop()
{
    u16 top = s_top();
    cpu.s = (cpu.s + 1) & 0xFF;
    return top;
}

namespace {

// The registers the instructions work on, kept in locals while cpu_steps() runs
struct Core final
{
    u32 pc; // can pass $FFFF within an instruction, wrapped by the next fetch
    u32 a;
    u32 x;
    u32 y;
    u32 nz;
    s32 budget;
    // the 2 bytes after the opcode, read along with it
#ifdef SPLIT_OPERAND
    u32 operand_lo;
    u32 operand_hi;
#else
    u32 fetched; // from the opcode on, the 4th byte is undefined
#endif

    MITE_ALWAYS_INLINE static Core load()
    {
        return {cpu.pc, cpu.a, cpu.x, cpu.y, cpu.nz, cpu.budget};
    }

    MITE_ALWAYS_INLINE void store() const
    {
        cpu.pc = (u16)pc;
        cpu.a = a;
        cpu.x = x;
        cpu.y = y;
        cpu.nz = nz;
        cpu.budget = budget;
    }

    //
    // flag utilities
    //

    MITE_ALWAYS_INLINE bool flag_n()
    {
        return nz & 0x8000;
    }

    MITE_ALWAYS_INLINE bool flag_z()
    {
        return (nz & 0xFF) == 0;
    }

    MITE_ALWAYS_INLINE void update_nz(u32 val)
    {
        MITE_ASSERT(val <= 0xFF);
        nz = val | (val << 8);
    }

    MITE_ALWAYS_INLINE void update_nz_plus(u32 val, u32 clear_bits, u32 set_bits)
    {
        cpu.p = (cpu.p & ~clear_bits) | set_bits;
        update_nz(val);
    }

    // P with N and Z
    MITE_ALWAYS_INLINE u32 status()
    {
        return cpu.p | (flag_n() ? CPU_N : 0) | (flag_z() ? CPU_Z : 0);
    }

    MITE_ALWAYS_INLINE void set_status(u32 p)
    {
        cpu.p = p & ~(CPU_N | CPU_Z);
        nz = ((p & CPU_N) << 8) | (~p & CPU_Z);
    }

    //
    // operand
    //

    MITE_ALWAYS_INLINE u32 operand()
    {
#ifdef SPLIT_OPERAND
        return pack_u16(operand_lo, operand_hi);
#else
        return (u16)(fetched >> 8);
#endif
    }

    MITE_ALWAYS_INLINE void set_operand(u32 val)
    {
#ifdef SPLIT_OPERAND
        operand_lo = val & 0xFF;
        operand_hi = val >> 8;
#else
        fetched = val << 8;
#endif
    }

    MITE_ALWAYS_INLINE u8 read_operand8()
    {
        budget--;
        pc++;
#ifdef SPLIT_OPERAND
        return operand_lo;
#else
        return (u8)(fetched >> 8);
#endif
    }

    MITE_ALWAYS_INLINE u16 read_operand16()
    {
        budget -= 2;
        pc += 2;
        return operand();
    }

    //
    // misc operations
    //

    MITE_ALWAYS_INLINE void unsupported(u8 op_code)
    {
        MITE_LOGF("Unsupported opcode $%02X at $%04X", op_code, (u16)(pc - 1));
        abort();
    }

    MITE_ALWAYS_INLINE void jam()
    {
        MITE_LOGF("CPU jammed at $%04X", (u16)(pc - 1));
        abort();
    }

    // push processor status
    MITE_ALWAYS_INLINE void php()
    {
        IGNORABLE_READ(pc); // 2
        WRITE_IRAM(s_push(), status() | (CPU_B | CPU_U)); // 3
    }

    // pull processor status
    MITE_ALWAYS_INLINE void plp()
    {
        IGNORABLE_READ(pc); // 2
        IGNORABLE_READ(s_pop()); // 3
        u32 val = READ_IRAM(s_top()); // 4
        SYNC();
        set_status(val & ~(CPU_B | CPU_U));
        cpu_revoke_budget_if_latching(budget);
    }

    // push accumulator
    MITE_ALWAYS_INLINE void pha()
    {
        IGNORABLE_READ(pc); // 2
        WRITE_IRAM(s_push(), a); // 3
    }

    // pull accumulator
    MITE_ALWAYS_INLINE void pla()
    {
        IGNORABLE_READ(pc); // 2
        IGNORABLE_READ(s_pop()); // 3
        a = READ_IRAM(s_top()); // 4
        update_nz(a);
    }

    // jump to subroutine
    MITE_ALWAYS_INLINE void jsr()
    {
        u8 pcl = read_operand8(); // 2
        IGNORABLE_READ(s_top()); // 3
        WRITE_IRAM(s_push(), pc >> 8); // 4
        WRITE_IRAM(s_push(), pc); // 5
        u8 pch = operand() >> 8; // 6
        budget--;
        if (pc < 0x8000) [[unlikely]] {
            pch = mem_pure_read_inlined(pc); // the pushes may have changed it
        }
        pc = pack_u16(pcl, pch);
    }

    // return from subroutine
    MITE_ALWAYS_INLINE void rts()
    {
        IGNORABLE_READ(pc); // 2
        IGNORABLE_READ(s_pop()); // 3
        u8 pcl = READ_IRAM(s_pop()); // 4
        u8 pch = READ_IRAM(s_top()); // 5
        pc = pack_u16(pcl, pch);
        IGNORABLE_READ(pc++); // 6
    }

    //
    // interrupts
    //

    // BRK, or an IRQ / NMI taken at the opcode fetch
    MITE_NEVER_INLINE void interrupt(bool is_brk, bool nmi)
    {
        IGNORABLE_READ(pc); // 2
        SYNC();
        if (is_brk) {
            pc++;
        }
        WRITE_IRAM(s_push(), pc >> 8); // 3
        WRITE_IRAM(s_push(), pc); // 4
        SYNC();
        u32 p = status() | CPU_U | (is_brk ? CPU_B : 0);
        u16 addr;
        if (nmi) {
            addr = 0xFFFA;
        } else if (cpu.interrupt_flag_history & NMI_LATCHED) {
            cpu.interrupt_flag_history &= ~NMI_BITS;
            addr = 0xFFFA; // NMI hijack
        } else {
            addr = 0xFFFE;
        }
        WRITE_IRAM(s_push(), p); // 5
        SYNC();
        cpu.p |= CPU_I;
        pc = PURE_READ_U16(addr); // 6, 7
        SYNC();
        // a pending NMI waits for the handler's first instruction
        if (cpu.interrupt_flag_history & NMI_LATCHED) {
            cpu.interrupt_flag_history = (cpu.interrupt_flag_history & ~NMI_LATCHED) | CPU_HISTORY_NMI;
        }
    }

    MITE_ALWAYS_INLINE void brk()
    {
        interrupt(/*is_brk=*/true, /*nmi=*/false);
    }

    MITE_ALWAYS_INLINE void rti()
    {
        IGNORABLE_READ(pc); // 2
        IGNORABLE_READ(s_pop()); // 3
        u8 p = READ_IRAM(s_pop()); // 4
        SYNC();
        set_status(p & ~(CPU_B | CPU_U));
        cpu_revoke_budget_if_latching(budget);
        u8 pcl = READ_IRAM(s_pop()); // 5
        u8 pch = READ_IRAM(s_top()); // 6
        pc = pack_u16(pcl, pch);
    }

    // Same sequence as BRK, but stack writes are suppressed. The extra leading cycle matches
    // power-on and the 9-12 clock delay after the $4017 reset write (apu_reset/4017_timing).
    MITE_ALWAYS_INLINE void reset()
    {
        IGNORABLE_READ(pc); // 0
        IGNORABLE_READ(pc); // 1
        IGNORABLE_READ(pc); // 2
        IGNORABLE_READ(s_push()); // 3
        IGNORABLE_READ(s_push()); // 4
        IGNORABLE_READ(s_push()); // 5
        cpu.p |= CPU_I;
        pc = PURE_READ_U16(0xFFFC); // 6, 7
        SYNC();
    }

    //
    // absolute jump
    //

    MITE_ALWAYS_INLINE void jmp()
    {
        pc = read_operand16(); // 2, 3
    }

    //
    // absolute indirect jump
    //

    MITE_ALWAYS_INLINE void ijmp()
    {
        u16 addr = read_operand16(); // 2, 3
        u8 pcl = READ(addr); // 4
        u8 pch = READ(non_crossing_add(addr, 1)); // 5
        pc = pack_u16(pcl, pch);
    }

    //
    // implied register operations
    //

    MITE_ALWAYS_INLINE void nop_()
    {
    }

    MITE_ALWAYS_INLINE void tax_()
    {
        x = a;
        update_nz(x);
    }

    MITE_ALWAYS_INLINE void txa_()
    {
        a = x;
        update_nz(a);
    }

    MITE_ALWAYS_INLINE void tay_()
    {
        y = a;
        update_nz(y);
    }

    MITE_ALWAYS_INLINE void tya_()
    {
        a = y;
        update_nz(a);
    }

    MITE_ALWAYS_INLINE void txs_()
    {
        cpu.s = x;
    }

    MITE_ALWAYS_INLINE void tsx_()
    {
        x = cpu.s;
        update_nz(x);
    }

    MITE_ALWAYS_INLINE void inx_()
    {
        x = (x + 1) & 0xFF;
        update_nz(x);
    }

    MITE_ALWAYS_INLINE void dex_()
    {
        x = (x - 1) & 0xFF;
        update_nz(x);
    }

    MITE_ALWAYS_INLINE void iny_()
    {
        y = (y + 1) & 0xFF;
        update_nz(y);
    }

    MITE_ALWAYS_INLINE void dey_()
    {
        y = (y - 1) & 0xFF;
        update_nz(y);
    }

    MITE_ALWAYS_INLINE void clc_()
    {
        cpu.p &= ~CPU_C;
    }

    MITE_ALWAYS_INLINE void sec_()
    {
        cpu.p |= CPU_C;
    }

    MITE_ALWAYS_INLINE void cli_()
    {
        cpu.p &= ~CPU_I;
        cpu_revoke_budget_if_latching(budget);
    }

    MITE_ALWAYS_INLINE void sei_()
    {
        cpu.p |= CPU_I;
    }

    MITE_ALWAYS_INLINE void cld_()
    {
        cpu.p &= ~CPU_D;
    }

    MITE_ALWAYS_INLINE void sed_()
    {
        cpu.p |= CPU_D;
    }

    MITE_ALWAYS_INLINE void clv_()
    {
        cpu.p &= ~CPU_V;
    }

    //
    // branch operations
    //

    MITE_ALWAYS_INLINE void br(u32 negated_condition)
    {
        s8 offset = (s8)read_operand8(); // 2
        if (negated_condition) {
            return;
        }
        u16 addr = pc + offset;
        IGNORABLE_READ(pc); // 3
        if (!((addr ^ pc) & 0xFF00)) [[likely]] {
            pc = addr;
            // a taken non-page-crossing branch ignores IRQ / NMI during its last clock (within the
            // budget, there's none to ignore)
            if (budget >= 0) [[likely]] {
                return;
            }
            SYNC();
            cpu.interrupt_flag_history >>= 2;
            return;
        }
        IGNORABLE_READ((pc & 0xFF00) | (addr & 0x00FF)); // 4
        pc = addr;
    }

    MITE_ALWAYS_INLINE void bcc()
    {
        br(cpu.p & CPU_C);
    }

    MITE_ALWAYS_INLINE void bcs()
    {
        br(~cpu.p & CPU_C);
    }

    MITE_ALWAYS_INLINE void bne()
    {
        br(flag_z());
    }

    MITE_ALWAYS_INLINE void beq()
    {
        br(!flag_z());
    }

    MITE_ALWAYS_INLINE void bvc()
    {
        br(cpu.p & CPU_V);
    }

    MITE_ALWAYS_INLINE void bvs()
    {
        br(~cpu.p & CPU_V);
    }

    MITE_ALWAYS_INLINE void bpl()
    {
        br(flag_n());
    }

    MITE_ALWAYS_INLINE void bmi()
    {
        br(!flag_n());
    }

    //
    // read operations
    //

    MITE_ALWAYS_INLINE void nop_r_(u32 value)
    {
    }

    MITE_ALWAYS_INLINE void cmp_(u32 value)
    {
        u32 r = (a - value) & 0xFF;
        u32 c = (a >= value);
        update_nz_plus(r, CPU_C, c);
    }

    MITE_ALWAYS_INLINE void cpx_(u32 value)
    {
        u32 r = (x - value) & 0xFF;
        u32 c = (x >= value);
        update_nz_plus(r, CPU_C, c);
    }

    MITE_ALWAYS_INLINE void cpy_(u32 value)
    {
        u32 r = (y - value) & 0xFF;
        u32 c = (y >= value);
        update_nz_plus(r, CPU_C, c);
    }

    MITE_ALWAYS_INLINE void bit_(u32 value)
    {
        cpu.p = (cpu.p & ~CPU_V) | (value & CPU_V);
        nz = (a & value) | (value << 8);
    }

    MITE_ALWAYS_INLINE void and_(u32 value)
    {
        a &= value;
        update_nz(a);
    }

    MITE_ALWAYS_INLINE void ora_(u32 value)
    {
        a |= value;
        update_nz(a);
    }

    MITE_ALWAYS_INLINE void eor_(u32 value)
    {
        a ^= value;
        update_nz(a);
    }

    MITE_ALWAYS_INLINE void adc_(u32 value)
    {
        u32 r16 = a + value + (cpu.p & CPU_C);
        u32 r = r16 & 0xFF;
        u32 c = r16 >> 8;
        // overflow if sign(value) == sign(A) and sign(value) != sign((u8)r)
        // e.g.: 127 + 1 = 128 = -128
        //       -128 + (-1) = -129 = 127
        u32 v = ((~(value ^ a) & (value ^ r16)) >> 1) & CPU_V;
        update_nz_plus(r, CPU_V | CPU_C, v | c);
        a = r;
    }

    MITE_ALWAYS_INLINE void sbc_(u32 value)
    {
        adc_(value ^ 0xFF);
    }

    MITE_ALWAYS_INLINE void lda_(u32 value)
    {
        a = value;
        update_nz(value);
    }

    MITE_ALWAYS_INLINE void ldx_(u32 value)
    {
        x = value;
        update_nz(value);
    }

    MITE_ALWAYS_INLINE void ldy_(u32 value)
    {
        y = value;
        update_nz(value);
    }

    MITE_ALWAYS_INLINE void axs_(u32 value) // (undoc)
    {
        u32 reference = a & x;
        u32 r = (reference - value) & 0xFF;
        u32 c = (reference >= value);
        update_nz_plus(r, CPU_C, c);
        x = r;
    }

    MITE_ALWAYS_INLINE void alr_(u32 value) // (undoc)
    {
        a = lsr_(a & value);
    }

    MITE_ALWAYS_INLINE void lax_(u32 value) // (undoc)
    {
        a = value;
        x = value;
        update_nz(value);
    }

    MITE_ALWAYS_INLINE void las_(u32 value) // (undoc)
    {
        cpu.s &= value;
        a = cpu.s;
        x = cpu.s;
        update_nz(cpu.s);
    }

    MITE_ALWAYS_INLINE void anc_(u32 value) // (undoc)
    {
        a &= value;
        u32 c = a >> 7;
        update_nz_plus(a, CPU_C, c);
    }

    MITE_ALWAYS_INLINE void arr_(u32 value) // (undoc)
    {
        u32 r = a & value;
        a = ((cpu.p & CPU_C) << 7) | (r >> 1);
        u32 c = r >> 7;
        u32 v = ((r >> 1) ^ r) & CPU_V;
        update_nz_plus(a, CPU_V | CPU_C, v | c);
    }

    //
    // write operations
    //

    MITE_ALWAYS_INLINE u32 sta_()
    {
        return a;
    }

    MITE_ALWAYS_INLINE u32 stx_()
    {
        return x;
    }

    MITE_ALWAYS_INLINE u32 sty_()
    {
        return y;
    }

    MITE_ALWAYS_INLINE u32 sax_() // (undoc)
    {
        return a & x;
    }

    //
    // modify operations
    //

    MITE_ALWAYS_INLINE u32 asl_(u32 value)
    {
        u32 r = (value << 1) & 0xFF;
        u32 c = value >> 7;
        update_nz_plus(r, CPU_C, c);
        return r;
    }

    MITE_ALWAYS_INLINE u32 lsr_(u32 value)
    {
        u32 r = value >> 1;
        u32 c = value & 0x01;
        update_nz_plus(r, CPU_C, c);
        return r;
    }

    MITE_ALWAYS_INLINE u32 rol_(u32 value)
    {
        u32 r = ((value << 1) & 0xFF) | (cpu.p & CPU_C);
        u32 c = value >> 7;
        update_nz_plus(r, CPU_C, c);
        return r;
    }

    MITE_ALWAYS_INLINE u32 ror_(u32 value)
    {
        u32 r = ((cpu.p & CPU_C) << 7) | (value >> 1);
        u32 c = value & 0x01;
        update_nz_plus(r, CPU_C, c);
        return r;
    }

    MITE_ALWAYS_INLINE u32 inc_(u32 value)
    {
        u32 r = (value + 1) & 0xFF;
        update_nz(r);
        return r;
    }

    MITE_ALWAYS_INLINE u32 dec_(u32 value)
    {
        u32 r = (value - 1) & 0xFF;
        update_nz(r);
        return r;
    }

    MITE_ALWAYS_INLINE u32 dcp_(u32 value) // (undoc)
    {
        u32 r = (value - 1) & 0xFF;
        cmp_(r);
        return r;
    }

    MITE_ALWAYS_INLINE u32 isc_(u32 value) // (undoc)
    {
        u32 r = (value + 1) & 0xFF;
        adc_(r ^ 0xFF);
        return r;
    }

    MITE_ALWAYS_INLINE u32 slo_(u32 value) // (undoc)
    {
        u32 r = (value << 1) & 0xFF;
        u32 c = value >> 7;
        a |= r;
        update_nz_plus(a, CPU_C, c);
        return r;
    }

    MITE_ALWAYS_INLINE u32 sre_(u32 value) // (undoc)
    {
        u32 r = value >> 1;
        u32 c = value & 0x01;
        a ^= r;
        update_nz_plus(a, CPU_C, c);
        return r;
    }

    MITE_ALWAYS_INLINE u32 rla_(u32 value) // (undoc)
    {
        u32 r = ((value << 1) & 0xFF) | (cpu.p & CPU_C);
        u32 c = value >> 7;
        a &= r;
        update_nz_plus(a, CPU_C, c);
        return r;
    }

    MITE_ALWAYS_INLINE u32 rra_(u32 value) // (undoc)
    {
        u32 r = ((cpu.p & CPU_C) << 7) | (value >> 1);
        cpu.p = (cpu.p & ~CPU_C) | (value & 0x01);
        adc_(r);
        return r;
    }

    //
    // implied addressing
    //

    template <typename F>
    MITE_ALWAYS_INLINE void imp(F&& f)
    {
        IGNORABLE_READ(pc); // 2
        f();
    }

    //
    // accumulator addressing
    //

    template <typename F>
    MITE_ALWAYS_INLINE void a_m(F&& f)
    {
        IGNORABLE_READ(pc); // 2
        a = f(a);
    }

    //
    // immediate addressing
    //

    template <typename F>
    MITE_ALWAYS_INLINE void imm_r(F&& f)
    {
        u32 val = read_operand8(); // 2
        f(val);
    }

    //
    // zero page addressing
    //

    template <typename F>
    MITE_ALWAYS_INLINE void zp_r(F&& f)
    {
        u8 zp_addr = read_operand8(); // 2
        u32 val = READ_IRAM(zp_addr); // 3
        f(val);
    }

    template <typename F>
    MITE_ALWAYS_INLINE void zp_w(F&& f)
    {
        u8 zp_addr = read_operand8(); // 2
        u32 val = f();
        WRITE_IRAM(zp_addr, val); // 3
    }

    template <typename F>
    MITE_ALWAYS_INLINE void zp_m(F&& f)
    {
        u8 zp_addr = read_operand8(); // 2
        u32 val = READ_IRAM(zp_addr); // 3
        val = f(val);
        TWO_STAGE_WRITE_IRAM(zp_addr, val); // 4, 5
    }

    //
    // zero page indexed addressing
    //

    template <typename F>
    MITE_ALWAYS_INLINE void zpi_r(F&& f, u32 offset)
    {
        u8 zp_addr = read_operand8(); // 2
        IGNORABLE_READ(zp_addr); // 3
        zp_addr += (u8)offset;
        f(READ_IRAM(zp_addr)); // 4
    }

    template <typename F>
    MITE_ALWAYS_INLINE void zpx_r(F&& f)
    {
        zpi_r(std::forward<F>(f), x);
    }

    template <typename F>
    MITE_ALWAYS_INLINE void zpy_r(F&& f)
    {
        zpi_r(std::forward<F>(f), y);
    }

    template <typename F>
    MITE_ALWAYS_INLINE void zpi_w(F&& f, u32 offset)
    {
        u8 zp_addr = read_operand8(); // 2
        IGNORABLE_READ(zp_addr); // 3
        zp_addr += (u8)offset;
        WRITE_IRAM(zp_addr, f()); // 4
    }

    template <typename F>
    MITE_ALWAYS_INLINE void zpx_w(F&& f)
    {
        zpi_w(std::forward<F>(f), x);
    }

    template <typename F>
    MITE_ALWAYS_INLINE void zpy_w(F&& f)
    {
        zpi_w(std::forward<F>(f), y);
    }

    template <typename F>
    MITE_ALWAYS_INLINE void zpx_m(F&& f)
    {
        u8 zp_addr = read_operand8(); // 2
        IGNORABLE_READ(zp_addr); // 3
        zp_addr += (u8)x;
        u32 val = READ_IRAM(zp_addr); // 4
        TWO_STAGE_WRITE_IRAM(zp_addr, f(val)); // 5, 6
    }

    //
    // absolute addressing
    //

    template <typename F>
    MITE_ALWAYS_INLINE void abs_r(F&& f)
    {
        u16 addr = read_operand16(); // 2, 3
        f(READ(addr)); // 4
    }

    template <typename F>
    MITE_ALWAYS_INLINE void abs_w(F&& f)
    {
        u16 addr = read_operand16(); // 2, 3
        WRITE(addr, f()); // 4
    }

    template <typename F>
    MITE_ALWAYS_INLINE void abs_m(F&& f)
    {
        u16 addr = read_operand16(); // 2, 3
        u32 val = READ(addr); // 4
        TWO_STAGE_WRITE(addr, val, f(val)); // 5, 6
    }

    //
    // absolute indexed addressing
    //

    template <typename F>
    MITE_ALWAYS_INLINE void abi_r(F&& f, u32 offset)
    {
        u16 addr = read_operand16(); // 2, 3
        u16 non_crossing_addr = non_crossing_add(addr, offset);
        addr += (u8)offset;
        if (non_crossing_addr != addr) [[unlikely]] {
            DUMMY_READ(non_crossing_addr); // 4
        }
        f(READ(addr)); // 5
    }

    template <typename F>
    MITE_ALWAYS_INLINE void abx_r(F&& f)
    {
        abi_r(std::forward<F>(f), x);
    }

    template <typename F>
    MITE_ALWAYS_INLINE void aby_r(F&& f)
    {
        abi_r(std::forward<F>(f), y);
    }

    template <typename F>
    MITE_ALWAYS_INLINE void abi_w(F&& f, u32 offset)
    {
        u16 addr = read_operand16(); // 2, 3
        u16 non_crossing_addr = non_crossing_add(addr, offset);
        addr += (u8)offset;
        DUMMY_READ(non_crossing_addr); // 4
        WRITE(addr, f()); // 5
    }

    template <typename F>
    MITE_ALWAYS_INLINE void abx_w(F&& f)
    {
        abi_w(std::forward<F>(f), x);
    }

    template <typename F>
    MITE_ALWAYS_INLINE void aby_w(F&& f)
    {
        abi_w(std::forward<F>(f), y);
    }

    template <typename F>
    MITE_ALWAYS_INLINE void abi_m(F&& f, u32 offset)
    {
        u16 addr = read_operand16(); // 2, 3
        u16 non_crossing_addr = non_crossing_add(addr, offset);
        addr += (u8)offset;
        DUMMY_READ(non_crossing_addr); // 4
        u32 val = READ(addr); // 5
        TWO_STAGE_WRITE(addr, val, f(val)); // 6, 7
    }

    template <typename F>
    MITE_ALWAYS_INLINE void abx_m(F&& f)
    {
        abi_m(std::forward<F>(f), x);
    }

    template <typename F>
    MITE_ALWAYS_INLINE void aby_m(F&& f)
    {
        abi_m(std::forward<F>(f), y);
    }

    //
    // indexed indirect addressing
    //

    template <typename F>
    MITE_ALWAYS_INLINE void izx_r(F&& f)
    {
        u8 zp_addr = read_operand8(); // 2
        IGNORABLE_READ(zp_addr); // 3
        zp_addr += (u8)x;
        u16 addr = READ_ZP_U16(zp_addr); // 4, 5
        f(READ(addr)); // 6
    }

    template <typename F>
    MITE_ALWAYS_INLINE void izx_w(F&& f)
    {
        u8 zp_addr = read_operand8(); // 2
        IGNORABLE_READ(zp_addr); // 3
        zp_addr += (u8)x;
        u16 addr = READ_ZP_U16(zp_addr); // 4, 5
        WRITE(addr, f()); // 6
    }

    template <typename F>
    MITE_ALWAYS_INLINE void izx_m(F&& f)
    {
        u8 zp_addr = read_operand8(); // 2
        IGNORABLE_READ(zp_addr); // 3
        zp_addr += (u8)x;
        u16 addr = READ_ZP_U16(zp_addr); // 4, 5
        u32 val = READ(addr); // 6
        TWO_STAGE_WRITE(addr, val, f(val)); // 7, 8
    }

    //
    // indirect indexed addressing
    //

    template <typename F>
    MITE_ALWAYS_INLINE void izy_r(F&& f)
    {
        u8 zp_addr = read_operand8(); // 2
        u16 addr = READ_ZP_U16(zp_addr); // 3, 4
        u16 non_crossing_addr = non_crossing_add(addr, y);
        addr += (u8)y;
        if (non_crossing_addr != addr) [[unlikely]] {
            DUMMY_READ(non_crossing_addr); // 5
        }
        f(READ(addr)); // 6
    }

    template <typename F>
    MITE_ALWAYS_INLINE void izy_w(F&& f)
    {
        u8 zp_addr = read_operand8(); // 2
        u16 addr = READ_ZP_U16(zp_addr); // 3, 4
        u16 non_crossing_addr = non_crossing_add(addr, y);
        addr += (u8)y;
        DUMMY_READ(non_crossing_addr); // 5
        WRITE(addr, f()); // 6
    }

    template <typename F>
    MITE_ALWAYS_INLINE void izy_m(F&& f)
    {
        u8 zp_addr = read_operand8(); // 2
        u16 addr = READ_ZP_U16(zp_addr); // 3, 4
        u16 non_crossing_addr = non_crossing_add(addr, y);
        addr += (u8)y;
        DUMMY_READ(non_crossing_addr); // 5
        u32 val = READ(addr); // 6
        TWO_STAGE_WRITE(addr, val, f(val)); // 7, 8
    }

    //
    // address modes of the rare ops, out of line and shared, as they call their op through a pointer
    //

    // the undocumented stores whose value depends on the address: also ANDed with its high byte + 1
    // before indexing, and crossing a page ANDs the written address's high byte with the register
    MITE_NEVER_INLINE void unstable_store(u16 base, u32 offset, u32 reg)
    {
        DUMMY_READ(non_crossing_add(base, offset)); // 4 (5 for (d),y)
        u16 addr = (u16)(base + offset);
        if ((addr ^ base) & 0xFF00) {
            addr &= (u16)((reg << 8) | 0xFF);
        }
        WRITE(addr, reg & ((base >> 8) + 1)); // 5 (6 for (d),y)
    }

    MITE_ALWAYS_INLINE void shy() // (undoc)
    {
        unstable_store(read_operand16(), x, y); // 2, 3
    }

    MITE_ALWAYS_INLINE void shx() // (undoc)
    {
        unstable_store(read_operand16(), y, x); // 2, 3
    }

    MITE_ALWAYS_INLINE void ahx_aby() // (undoc)
    {
        unstable_store(read_operand16(), y, a & x); // 2, 3
    }

    MITE_ALWAYS_INLINE void ahx_izy() // (undoc)
    {
        u8 zp_addr = read_operand8(); // 2
        unstable_store(READ_ZP_U16(zp_addr), y, a & x); // 3, 4
    }

    MITE_ALWAYS_INLINE void tas() // (undoc)
    {
        ahx_aby();
        cpu.s = a & x;
    }

    using ImpliedOp = void (*)(Core&);
    using ReadOp = void (*)(Core&, u32);
    using WriteOp = u32 (*)(Core&);
    using ModifyOp = u32 (*)(Core&, u32);

    // the op as a function pointer of one of these types
    template <auto Op, typename... Args>
    static auto op_fn(Core& core, Args... v)
    {
        return (core.*Op)(v...);
    }

    // clang-format off
#define OUT_OF_LINE(mode, Op) \
    MITE_NEVER_INLINE void mode(Op op) { mode([&](auto... v) MITE_LAMBDA_ALWAYS_INLINE { return op(*this, v...); }); }
    OUT_OF_LINE(imp,  ImpliedOp)
    OUT_OF_LINE(imm_r, ReadOp)
    OUT_OF_LINE(zp_r,  ReadOp)
    OUT_OF_LINE(zp_w,  WriteOp)
    OUT_OF_LINE(zp_m,  ModifyOp)
    OUT_OF_LINE(zpx_r, ReadOp)
    OUT_OF_LINE(zpx_m, ModifyOp)
    OUT_OF_LINE(zpy_r, ReadOp)
    OUT_OF_LINE(zpy_w, WriteOp)
    OUT_OF_LINE(abs_r, ReadOp)
    OUT_OF_LINE(abs_w, WriteOp)
    OUT_OF_LINE(abs_m, ModifyOp)
    OUT_OF_LINE(abx_r, ReadOp)
    OUT_OF_LINE(abx_m, ModifyOp)
    OUT_OF_LINE(aby_r, ReadOp)
    OUT_OF_LINE(aby_m, ModifyOp)
    OUT_OF_LINE(izx_r, ReadOp)
    OUT_OF_LINE(izx_w, WriteOp)
    OUT_OF_LINE(izx_m, ModifyOp)
    OUT_OF_LINE(izy_r, ReadOp)
    OUT_OF_LINE(izy_m, ModifyOp)
#undef OUT_OF_LINE
    // clang-format on

    // Within the budget, there's no interrupt to take. The operand is read along if the instruction
    // lies in one ROM chunk ((PC & 0x1FFF) < 0x1FF8, as a shift and a compare), where PC can't be past
    // $FFFF. Each test is likely on its own, as GCC may lay out a likely && chain with the slow path
    // falling through.
    MITE_ALWAYS_INLINE bool can_fetch_fast()
    {
        if (budget >= 1) [[likely]] {
            if (pc & 0x8000) [[likely]] {
                if ((pc << 19) < (0x1FF8u << 19)) [[likely]] {
                    return true;
                }
            }
        }
        return false;
    }

    MITE_ALWAYS_INLINE u8 fetch_op_code_fast()
    {
        budget--;
        auto p = &prg_data[pc >> 13][pc];
        pc++;
#ifdef SPLIT_OPERAND
        operand_lo = p[1];
        operand_hi = p[2];
        return p[0];
#else
        memcpy(&fetched, p, 4);
        return (u8)fetched;
#endif
    }

    // false if it took an interrupt instead
    MITE_ALWAYS_INLINE bool fetch_op_code_slow(u8& op_code)
    {
        pc &= 0xFFFF;
        set_operand(pack_u16(mem_pure_read_inlined(pc + 1), mem_pure_read_inlined(pc + 2)));
        if (budget >= 1) {
            budget--;
            op_code = mem_pure_read_inlined(pc++);
            return true;
        }

        op_code = cpu_sync_read(budget, pc);
        if (cpu.interrupt_flag_history & (NMI_DUE | IRQ_DUE)) [[unlikely]] {
            bool nmi = cpu.interrupt_flag_history & NMI_DUE;
            if (nmi) {
                cpu.interrupt_flag_history &= ~NMI_BITS;
            }
            run_on_copy([&](Core& core) { core.interrupt(/*is_brk=*/false, nmi); });
            return false;
        }
        pc++;
        return true;
    }

    // Runs out-of-line code on a copy of the registers in memory, so that they can stay in locals
    // in the loop.
    template <typename F>
    MITE_ALWAYS_INLINE void run_on_copy(F&& f)
    {
        Core copy = *this;
        f(copy);
        *this = copy;
    }
};

// clang-format off
// inlined into the main loop
#define HOT_CASE(op_code, call)  case op_code: core.call; break;
// out of line, to keep the main loop small
#define RARE_CASE(op_code, call) case op_code: rare_op = [](Core& core) { core.call; }; goto rare;

// op
#define SP_OP(op_code, op)      HOT_CASE(op_code, op())
// op with address mode (the op as a callable, as member functions can't be passed by name)
#define SA_OP(op_code, mode, f) HOT_CASE(op_code, mode([&](auto... v) MITE_LAMBDA_ALWAYS_INLINE { return core.f(v...); }))
// rarely used or undocumented op
#define RP_OP(op_code, op)      RARE_CASE(op_code, op())
// rarely used or undocumented op with address mode
#define RA_OP(op_code, mode, f) RARE_CASE(op_code, mode(&Core::op_fn<&Core::f>))
// unsupported op
#define XX_OP(op_code)          RARE_CASE(op_code, unsupported(op_code))
// clang-format on

MITE_ALWAYS_INLINE void execute_instruction(Core& core, u8 op_code)
{
    void (*rare_op)(Core&);
    // clang-format off
    switch (op_code) {
    RP_OP(0x00, brk        ); // BRK
    RA_OP(0x01, izx_r, ora_ ); // ORA (d,x)
    RP_OP(0x02, jam        ); // JAM (undoc)
    RA_OP(0x03, izx_m, slo_ ); // SLO (d,x) (undoc)
    RA_OP(0x04, zp_r,  nop_r_); // NOP d (undoc)
    SA_OP(0x05, zp_r,  ora_ ); // ORA d
    SA_OP(0x06, zp_m,  asl_ ); // ASL d
    RA_OP(0x07, zp_m,  slo_ ); // SLO d (undoc)
    RP_OP(0x08, php        ); // PHP
    SA_OP(0x09, imm_r, ora_ ); // ORA #i
    SA_OP(0x0A, a_m,   asl_ ); // ASL
    RA_OP(0x0B, imm_r, anc_ ); // ANC #i (undoc)
    RA_OP(0x0C, abs_r, nop_r_); // NOP a (undoc)
    SA_OP(0x0D, abs_r, ora_ ); // ORA a
    SA_OP(0x0E, abs_m, asl_ ); // ASL a
    RA_OP(0x0F, abs_m, slo_ ); // SLO a (undoc)
    SP_OP(0x10, bpl        ); // BPL *+d
    SA_OP(0x11, izy_r, ora_ ); // ORA (d),y
    RP_OP(0x12, jam        ); // JAM (undoc)
    RA_OP(0x13, izy_m, slo_ ); // SLO (d),y (undoc)
    RA_OP(0x14, zpx_r, nop_r_); // NOP d,x (undoc)
    SA_OP(0x15, zpx_r, ora_ ); // ORA d,x
    SA_OP(0x16, zpx_m, asl_ ); // ASL d,x
    RA_OP(0x17, zpx_m, slo_ ); // SLO d,x (undoc)
    SA_OP(0x18, imp,  clc_ ); // CLC
    SA_OP(0x19, aby_r, ora_ ); // ORA a,y
    RA_OP(0x1A, imp,  nop_ ); // NOP (undoc)
    RA_OP(0x1B, aby_m, slo_ ); // SLO a,y (undoc)
    RA_OP(0x1C, abx_r, nop_r_); // NOP a,x (undoc)
    SA_OP(0x1D, abx_r, ora_ ); // ORA a,x
    SA_OP(0x1E, abx_m, asl_ ); // ASL a,x
    RA_OP(0x1F, abx_m, slo_ ); // SLO a,x (undoc)
    SP_OP(0x20, jsr        ); // JSR a
    RA_OP(0x21, izx_r, and_ ); // AND (d,x)
    RP_OP(0x22, jam        ); // JAM (undoc)
    RA_OP(0x23, izx_m, rla_ ); // RLA (d,x) (undoc)
    SA_OP(0x24, zp_r,  bit_ ); // BIT d
    SA_OP(0x25, zp_r,  and_ ); // AND d
    SA_OP(0x26, zp_m,  rol_ ); // ROL d
    RA_OP(0x27, zp_m,  rla_ ); // RLA d (undoc)
    RP_OP(0x28, plp        ); // PLP
    SA_OP(0x29, imm_r, and_ ); // AND #i
    SA_OP(0x2A, a_m,   rol_ ); // ROL
    RA_OP(0x2B, imm_r, anc_ ); // ANC #i (undoc)
    SA_OP(0x2C, abs_r, bit_ ); // BIT a
    SA_OP(0x2D, abs_r, and_ ); // AND a
    SA_OP(0x2E, abs_m, rol_ ); // ROL a
    RA_OP(0x2F, abs_m, rla_ ); // RLA a (undoc)
    SP_OP(0x30, bmi        ); // BMI *+d
    SA_OP(0x31, izy_r, and_ ); // AND (d),y
    RP_OP(0x32, jam        ); // JAM (undoc)
    RA_OP(0x33, izy_m, rla_ ); // RLA (d),y (undoc)
    RA_OP(0x34, zpx_r, nop_r_); // NOP d,x (undoc)
    SA_OP(0x35, zpx_r, and_ ); // AND d,x
    SA_OP(0x36, zpx_m, rol_ ); // ROL d,x
    RA_OP(0x37, zpx_m, rla_ ); // RLA d,x (undoc)
    SA_OP(0x38, imp,  sec_ ); // SEC
    SA_OP(0x39, aby_r, and_ ); // AND a,y
    RA_OP(0x3A, imp,  nop_ ); // NOP (undoc)
    RA_OP(0x3B, aby_m, rla_ ); // RLA a,y (undoc)
    RA_OP(0x3C, abx_r, nop_r_); // NOP a,x (undoc)
    SA_OP(0x3D, abx_r, and_ ); // AND a,x
    SA_OP(0x3E, abx_m, rol_ ); // ROL a,x
    RA_OP(0x3F, abx_m, rla_ ); // RLA a,x (undoc)
    RP_OP(0x40, rti        ); // RTI
    RA_OP(0x41, izx_r, eor_ ); // EOR (d,x)
    RP_OP(0x42, jam        ); // JAM (undoc)
    RA_OP(0x43, izx_m, sre_ ); // SRE (d,x) (undoc)
    RA_OP(0x44, zp_r,  nop_r_); // NOP d (undoc)
    SA_OP(0x45, zp_r,  eor_ ); // EOR d
    SA_OP(0x46, zp_m,  lsr_ ); // LSR d
    RA_OP(0x47, zp_m,  sre_ ); // SRE d (undoc)
    SP_OP(0x48, pha        ); // PHA
    SA_OP(0x49, imm_r, eor_ ); // EOR #i
    SA_OP(0x4A, a_m,   lsr_ ); // LSR
    RA_OP(0x4B, imm_r, alr_ ); // ALR #i (undoc)
    SP_OP(0x4C, jmp        ); // JMP a
    SA_OP(0x4D, abs_r, eor_ ); // EOR a
    SA_OP(0x4E, abs_m, lsr_ ); // LSR a
    RA_OP(0x4F, abs_m, sre_ ); // SRE a (undoc)
    SP_OP(0x50, bvc        ); // BVC *+d
    SA_OP(0x51, izy_r, eor_ ); // EOR (d),y
    RP_OP(0x52, jam        ); // JAM (undoc)
    RA_OP(0x53, izy_m, sre_ ); // SRE (d),y (undoc)
    RA_OP(0x54, zpx_r, nop_r_); // NOP d,x (undoc)
    SA_OP(0x55, zpx_r, eor_ ); // EOR d,x
    SA_OP(0x56, zpx_m, lsr_ ); // LSR d,x
    RA_OP(0x57, zpx_m, sre_ ); // SRE d,x (undoc)
    SA_OP(0x58, imp,  cli_ ); // CLI
    SA_OP(0x59, aby_r, eor_ ); // EOR a,y
    RA_OP(0x5A, imp,  nop_ ); // NOP (undoc)
    RA_OP(0x5B, aby_m, sre_ ); // SRE a,y (undoc)
    RA_OP(0x5C, abx_r, nop_r_); // NOP a,x (undoc)
    SA_OP(0x5D, abx_r, eor_ ); // EOR a,x
    SA_OP(0x5E, abx_m, lsr_ ); // LSR a,x
    RA_OP(0x5F, abx_m, sre_ ); // SRE a,x (undoc)
    SP_OP(0x60, rts        ); // RTS
    RA_OP(0x61, izx_r, adc_ ); // ADC (d,x)
    RP_OP(0x62, jam        ); // JAM (undoc)
    RA_OP(0x63, izx_m, rra_ ); // RRA (d,x) (undoc)
    RA_OP(0x64, zp_r,  nop_r_); // NOP d (undoc)
    SA_OP(0x65, zp_r,  adc_ ); // ADC d
    SA_OP(0x66, zp_m,  ror_ ); // ROR d
    RA_OP(0x67, zp_m,  rra_ ); // RRA d (undoc)
    SP_OP(0x68, pla        ); // PLA
    SA_OP(0x69, imm_r, adc_ ); // ADC #i
    SA_OP(0x6A, a_m,   ror_ ); // ROR
    RA_OP(0x6B, imm_r, arr_ ); // ARR #i (undoc)
    RP_OP(0x6C, ijmp       ); // JMP (a)
    SA_OP(0x6D, abs_r, adc_ ); // ADC a
    SA_OP(0x6E, abs_m, ror_ ); // ROR a
    RA_OP(0x6F, abs_m, rra_ ); // RRA a (undoc)
    SP_OP(0x70, bvs        ); // BVS *+d
    SA_OP(0x71, izy_r, adc_ ); // ADC (d),y
    RP_OP(0x72, jam        ); // JAM (undoc)
    RA_OP(0x73, izy_m, rra_ ); // RRA (d),y (undoc)
    RA_OP(0x74, zpx_r, nop_r_); // NOP d,x (undoc)
    SA_OP(0x75, zpx_r, adc_ ); // ADC d,x
    SA_OP(0x76, zpx_m, ror_ ); // ROR d,x
    RA_OP(0x77, zpx_m, rra_ ); // RRA d,x (undoc)
    SA_OP(0x78, imp,  sei_ ); // SEI
    SA_OP(0x79, aby_r, adc_ ); // ADC a,y
    RA_OP(0x7A, imp,  nop_ ); // NOP (undoc)
    RA_OP(0x7B, aby_m, rra_ ); // RRA a,y (undoc)
    RA_OP(0x7C, abx_r, nop_r_); // NOP a,x (undoc)
    SA_OP(0x7D, abx_r, adc_ ); // ADC a,x
    SA_OP(0x7E, abx_m, ror_ ); // ROR a,x
    RA_OP(0x7F, abx_m, rra_ ); // RRA a,x (undoc)
    RA_OP(0x80, imm_r, nop_r_); // NOP #i (undoc)
    RA_OP(0x81, izx_w, sta_ ); // STA (d,x)
    RA_OP(0x82, imm_r, nop_r_); // NOP #i (undoc)
    RA_OP(0x83, izx_w, sax_ ); // SAX (d,x) (undoc)
    SA_OP(0x84, zp_w,  sty_ ); // STY d
    SA_OP(0x85, zp_w,  sta_ ); // STA d
    SA_OP(0x86, zp_w,  stx_ ); // STX d
    RA_OP(0x87, zp_w,  sax_ ); // SAX d (undoc)
    SA_OP(0x88, imp,  dey_ ); // DEY
    RA_OP(0x89, imm_r, nop_r_); // NOP #i (undoc)
    SA_OP(0x8A, imp,  txa_ ); // TXA
    XX_OP(0x8B             ); // XXA #i (undoc, highly unstable)
    SA_OP(0x8C, abs_w, sty_ ); // STY a
    SA_OP(0x8D, abs_w, sta_ ); // STA a
    SA_OP(0x8E, abs_w, stx_ ); // STX a
    RA_OP(0x8F, abs_w, sax_ ); // SAX a (undoc)
    SP_OP(0x90, bcc        ); // BCC *+d
    SA_OP(0x91, izy_w, sta_ ); // STA (d),y
    RP_OP(0x92, jam        ); // JAM (undoc)
    RP_OP(0x93, ahx_izy    ); // AHX (d),y (undoc, unstable)
    SA_OP(0x94, zpx_w, sty_ ); // STY d,x
    SA_OP(0x95, zpx_w, sta_ ); // STA d,x
    RA_OP(0x96, zpy_w, stx_ ); // STX d,y
    RA_OP(0x97, zpy_w, sax_ ); // SAX d,y (undoc)
    SA_OP(0x98, imp,  tya_ ); // TYA
    SA_OP(0x99, aby_w, sta_ ); // STA a,y
    SA_OP(0x9A, imp,  txs_ ); // TXS
    RP_OP(0x9B, tas        ); // TAS a,y (undoc, unstable)
    RP_OP(0x9C, shy        ); // SHY a,x (undoc, unstable)
    SA_OP(0x9D, abx_w, sta_ ); // STA a,x
    RP_OP(0x9E, shx        ); // SHX a,y (undoc, unstable)
    RP_OP(0x9F, ahx_aby    ); // AHX a,y (undoc, unstable)
    SA_OP(0xA0, imm_r, ldy_ ); // LDY #i
    RA_OP(0xA1, izx_r, lda_ ); // LDA (d,x)
    SA_OP(0xA2, imm_r, ldx_ ); // LDX #i
    RA_OP(0xA3, izx_r, lax_ ); // LAX (d,x) (undoc)
    SA_OP(0xA4, zp_r,  ldy_ ); // LDY d
    SA_OP(0xA5, zp_r,  lda_ ); // LDA d
    SA_OP(0xA6, zp_r,  ldx_ ); // LDX d
    RA_OP(0xA7, zp_r,  lax_ ); // LAX d (undoc)
    SA_OP(0xA8, imp,  tay_ ); // TAY
    SA_OP(0xA9, imm_r, lda_ ); // LDA #i
    SA_OP(0xAA, imp,  tax_ ); // TAX
    XX_OP(0xAB             ); // LXA #i (undoc, highly unstable)
    SA_OP(0xAC, abs_r, ldy_ ); // LDY a
    SA_OP(0xAD, abs_r, lda_ ); // LDA a
    SA_OP(0xAE, abs_r, ldx_ ); // LDX a
    RA_OP(0xAF, abs_r, lax_ ); // LAX a (undoc)
    SP_OP(0xB0, bcs        ); // BCS *+d
    SA_OP(0xB1, izy_r, lda_ ); // LDA (d),y
    RP_OP(0xB2, jam        ); // JAM (undoc)
    RA_OP(0xB3, izy_r, lax_ ); // LAX (d),y (undoc)
    SA_OP(0xB4, zpx_r, ldy_ ); // LDY d,x
    SA_OP(0xB5, zpx_r, lda_ ); // LDA d,x
    RA_OP(0xB6, zpy_r, ldx_ ); // LDX d,y
    RA_OP(0xB7, zpy_r, lax_ ); // LAX d,y (undoc)
    SA_OP(0xB8, imp,  clv_ ); // CLV
    SA_OP(0xB9, aby_r, lda_ ); // LDA a,y
    SA_OP(0xBA, imp,  tsx_ ); // TSX
    RA_OP(0xBB, aby_r, las_ ); // LAS a,y (undoc)
    SA_OP(0xBC, abx_r, ldy_ ); // LDY a,x
    SA_OP(0xBD, abx_r, lda_ ); // LDA a,x
    SA_OP(0xBE, aby_r, ldx_ ); // LDX a,y
    RA_OP(0xBF, aby_r, lax_ ); // LAX a,y (undoc)
    SA_OP(0xC0, imm_r, cpy_ ); // CPY #i
    RA_OP(0xC1, izx_r, cmp_ ); // CMP (d,x)
    RA_OP(0xC2, imm_r, nop_r_); // NOP #i (undoc)
    RA_OP(0xC3, izx_m, dcp_ ); // DCP (d,x) (undoc)
    SA_OP(0xC4, zp_r,  cpy_ ); // CPY d
    SA_OP(0xC5, zp_r,  cmp_ ); // CMP d
    SA_OP(0xC6, zp_m,  dec_ ); // DEC d
    RA_OP(0xC7, zp_m,  dcp_ ); // DCP d (undoc)
    SA_OP(0xC8, imp,  iny_ ); // INY
    SA_OP(0xC9, imm_r, cmp_ ); // CMP #i
    SA_OP(0xCA, imp,  dex_ ); // DEX
    RA_OP(0xCB, imm_r, axs_ ); // AXS #i (undoc)
    SA_OP(0xCC, abs_r, cpy_ ); // CPY a
    SA_OP(0xCD, abs_r, cmp_ ); // CMP a
    SA_OP(0xCE, abs_m, dec_ ); // DEC a
    RA_OP(0xCF, abs_m, dcp_ ); // DCP a (undoc)
    SP_OP(0xD0, bne        ); // BNE *+d
    SA_OP(0xD1, izy_r, cmp_ ); // CMP (d),y
    RP_OP(0xD2, jam        ); // JAM (undoc)
    RA_OP(0xD3, izy_m, dcp_ ); // DCP (d),y (undoc)
    RA_OP(0xD4, zpx_r, nop_r_); // NOP d,x (undoc)
    SA_OP(0xD5, zpx_r, cmp_ ); // CMP d,x
    SA_OP(0xD6, zpx_m, dec_ ); // DEC d,x
    RA_OP(0xD7, zpx_m, dcp_ ); // DCP d,x (undoc)
    SA_OP(0xD8, imp,  cld_ ); // CLD
    SA_OP(0xD9, aby_r, cmp_ ); // CMP a,y
    RA_OP(0xDA, imp,  nop_ ); // NOP (undoc)
    RA_OP(0xDB, aby_m, dcp_ ); // DCP a,y (undoc)
    RA_OP(0xDC, abx_r, nop_r_); // NOP a,x (undoc)
    SA_OP(0xDD, abx_r, cmp_ ); // CMP a,x
    SA_OP(0xDE, abx_m, dec_ ); // DEC a,x
    RA_OP(0xDF, abx_m, dcp_ ); // DCP a,x (undoc)
    SA_OP(0xE0, imm_r, cpx_ ); // CPX #i
    RA_OP(0xE1, izx_r, sbc_ ); // SBC (d,x)
    RA_OP(0xE2, imm_r, nop_r_); // NOP #i (undoc)
    RA_OP(0xE3, izx_m, isc_ ); // ISC (d,x) (undoc)
    SA_OP(0xE4, zp_r,  cpx_ ); // CPX d
    SA_OP(0xE5, zp_r,  sbc_ ); // SBC d
    SA_OP(0xE6, zp_m,  inc_ ); // INC d
    RA_OP(0xE7, zp_m,  isc_ ); // ISC d (undoc)
    SA_OP(0xE8, imp,  inx_ ); // INX
    SA_OP(0xE9, imm_r, sbc_ ); // SBC #i
    SA_OP(0xEA, imp,  nop_ ); // NOP
    SA_OP(0xEB, imm_r, sbc_ ); // SBC #i (undoc)
    SA_OP(0xEC, abs_r, cpx_ ); // CPX a
    SA_OP(0xED, abs_r, sbc_ ); // SBC a
    SA_OP(0xEE, abs_m, inc_ ); // INC a
    RA_OP(0xEF, abs_m, isc_ ); // ISC a (undoc)
    SP_OP(0xF0, beq        ); // BEQ *+d
    SA_OP(0xF1, izy_r, sbc_ ); // SBC (d),y
    RP_OP(0xF2, jam        ); // JAM (undoc)
    RA_OP(0xF3, izy_m, isc_ ); // ISC (d),y (undoc)
    RA_OP(0xF4, zpx_r, nop_r_); // NOP d,x (undoc)
    SA_OP(0xF5, zpx_r, sbc_ ); // SBC d,x
    SA_OP(0xF6, zpx_m, inc_ ); // INC d,x
    RA_OP(0xF7, zpx_m, isc_ ); // ISC d,x (undoc)
    SA_OP(0xF8, imp,  sed_ ); // SED
    SA_OP(0xF9, aby_r, sbc_ ); // SBC a,y
    RA_OP(0xFA, imp,  nop_ ); // NOP (undoc)
    RA_OP(0xFB, aby_m, isc_ ); // ISC a,y (undoc)
    RA_OP(0xFC, abx_r, nop_r_); // NOP a,x (undoc)
    SA_OP(0xFD, abx_r, sbc_ ); // SBC a,x
    SA_OP(0xFE, abx_m, inc_ ); // INC a,x
    RA_OP(0xFF, abx_m, isc_ ); // ISC a,x (undoc)
    default: MITE_DEFAULT_UNREACHABLE;
    }
    // clang-format on
    return;

rare:
    core.run_on_copy(rare_op);
}

} // namespace

// for when the devices changed outside a CPU access
static void reset_budget()
{
    cpu.budget = 0;
    cpu.budget_granted = 0;
}

//
// public
//

MITE_COLD void cpu_hard_reset()
{
    Core core{.pc = pack_u16(mem_pure_read_inlined(0xFFFC), mem_pure_read_inlined(0xFFFD))};
    core.set_status(CPU_I);
    core.store();
    cpu.s = 0xFD;
    cpu.interrupt_flag_history = 0;
    reset_budget();
}

MITE_COLD void cpu_soft_reset()
{
    cpu.interrupt_flag_history = 0;
    MITE_ASSERT(cpu.budget == cpu.budget_granted);
    reset_budget();

    Core core = Core::load();
    core.reset();
    core.store();
}

MITE_HOT void cpu_steps()
{
    Core core = Core::load();
    for (;;) {
        u8 op_code;
        if (core.can_fetch_fast()) {
            op_code = core.fetch_op_code_fast();
        } else {
            if (core.budget < 1 && cpu.stop_requested) [[unlikely]] {
                break;
            }
            if (!core.fetch_op_code_slow(op_code)) [[unlikely]] {
                continue;
            }
        }
        execute_instruction(core, op_code);
    }
    cpu.stop_requested = false;
    core.store();
}

CpuRegisters cpu_registers()
{
    Core core = Core::load();
    return {(u16)core.pc, (u8)core.a, (u8)core.x, (u8)core.y, (u8)cpu.s, (u8)core.status()};
}

MITE_COLD u8 cpu_stack_pointer()
{
    return (u8)cpu.s;
}

//
// serialization
//

template <typename Serializer>
MITE_COLD void cpu_serialize(Serializer& s)
{
    // not from within cpu_steps(), whose locals hold the registers
    MITE_ASSERT(!cpu.stop_requested);
    s(cpu.pc);
    s(cpu.a);
    s(cpu.x);
    s(cpu.y);
    s(cpu.s);
    s(cpu.p);
    s(cpu.nz);
    s(cpu.interrupt_flag_history);

    if constexpr (std::is_same_v<Serializer, Deserializer>) {
        reset_budget();
    }
}

template void cpu_serialize<Serializer>(Serializer& s);
template void cpu_serialize<Deserializer>(Deserializer& s);

} // namespace mite
