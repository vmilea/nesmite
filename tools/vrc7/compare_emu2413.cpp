// Runs the VRC7's synth beside emu2413 on random register writes, see scripts/test_vrc7.sh, with the
// output at the chip's rate so that their samples line up. Writes land between the synth's batches of
// envelope steps, where the two can agree exactly. Its phases and envelopes are compared directly, as
// the output's sine by volume only comes close to the chip's, and feedback then carries small
// differences on until the waveforms part, with the same tone.

#include <emu/mapper/vrc7_fm.hpp>
#include <emu2413.h>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <vector>

using namespace mite;

struct mite::Vrc7FmProbe
{
    static constexpr u32 CHIP_SAMPLE_CYCLES = Vrc7Fm::CHIP_SAMPLE_CYCLES;
    static constexpr s32 LEVEL_SCALE = Vrc7Fm::LEVEL_SCALE;
    static constexpr u8 SLOTS = Vrc7Fm::SLOTS;
    static constexpr u8 EG_MAX = Vrc7Fm::EG_MAX;
    static constexpr u8 EG_DAMP = Vrc7Fm::EG_DAMP;

    static u32 phase(const Vrc7Fm& fm, u8 i)
    {
        return fm.voices_[i >> 1].phase[i & 1] >> (32 - Vrc7Fm::STEP_BITS);
    }
    static u8 eg(const Vrc7Fm& fm, u8 i)
    {
        return fm.saved_.slots[i].eg;
    }
    static u8 eg_state(const Vrc7Fm& fm, u8 i)
    {
        return fm.saved_.slots[i].eg_state;
    }
    static s32 output(const Vrc7Fm& fm, u8 i)
    {
        return fm.voices_[i >> 1].output[0];
    }
};

static constexpr u32 FIRST_TIME = 1; // of the first sample

static s32 samples[8];
static u32 samples_given;

Span<s32> mite::apu_expansion_samples(u32 time)
{
    u32 count = (time - FIRST_TIME + 1) / Vrc7FmProbe::CHIP_SAMPLE_CYCLES;
    u32 first = samples_given;
    samples_given = count;
    return {samples + 1 + first - count, count - first};
}

u32 mite::apu_cycles_per_sample()
{
    return Vrc7FmProbe::CHIP_SAMPLE_CYCLES << 16;
}

using Probe = Vrc7FmProbe;

static constexpr u32 SEEDS = 4;
static constexpr u32 SAMPLES = 1'000'000;
static constexpr s32 MODULATOR_TOLERANCE = 8; // of 4084, for the rounding of the chip's tables

struct Write final
{
    u8 reg;
    u8 val;
};

enum Workload
{
    NOTES, // notes on the instruments in ROM
    NOTES_AND_PATCH, // and rewriting the custom one all the time
    ANY_REGISTER,
};

static Write next_write(Workload workload, std::mt19937& rng)
{
    if (workload == ANY_REGISTER) {
        u8 reg = rng() % 0x40;
        return {(reg == 0x0F) ? (u8)0 : reg, (u8)rng()}; // the test register isn't emulated
    }
    u8 channel = rng() % 6;
    switch (rng() % 8) {
    case 0:
        return {(u8)(0x10 + channel), (u8)rng()};
    case 1:
    case 2:
    case 3:
        return {(u8)(0x20 + channel), (u8)(rng() & 0x3F)};
    case 4:
    case 5:
        break;
    default:
        if (workload == NOTES_AND_PATCH) {
            return {(u8)(rng() % 8), (u8)rng()};
        }
        break;
    }
    u8 instrument = (u8)rng();
    if (workload == NOTES && (instrument >> 4) == 0) {
        instrument |= 0x10; // the custom one is silent until written
    }
    return {(u8)(0x30 + channel), instrument};
}

struct Totals final
{
    double error = 0;
    double signal = 0;
    u32 phases = 0;
    u32 phase_errors = 0;
    u32 envelope_errors = 0;
    u32 modulator_errors = 0;
};

static void report(const char* kind, u32 seed, u32 n, u8 i, const OPLL* opll, const Vrc7Fm& fm, const std::vector<Write>& writes)
{
    static u32 last_seed = ~0u;
    static u32 reports = 0;
    reports = (seed == last_seed) ? reports + 1 : 0;
    last_seed = seed;
    if (reports != 0) {
        return;
    }
    const OPLL_SLOT& slot = opll->slot[i];
    printf("seed %u sample %u slot %u, %s: emu2413 eg %u state %u phase %05X, ours eg %u state %u phase %05X; last writes:", seed, n, i, kind, slot.eg_out, slot.eg_state, slot.pg_phase & 0x7FFFF, Probe::eg(fm, i), Probe::eg_state(fm, i), Probe::phase(fm, i));
    for (size_t k = writes.size() < 4 ? 0 : writes.size() - 4; k < writes.size(); k++) {
        printf(" %02X=%02X", writes[k].reg, writes[k].val);
    }
    printf("\n");
}

static void run(Workload workload, u32 seed, Totals& totals)
{
    static Vrc7Fm fm;
    std::mt19937 rng(seed);
    OPLL* opll = OPLL_new(49716 * 72, 49716);
    OPLL_setChipType(opll, 1);
    OPLL_resetPatch(opll, 1);
    samples_given = 0;
    fm.hard_reset(FIRST_TIME - 1);
    s32 level = 0;

    bool restarting[6] = {};
    std::vector<Write> writes;
    u32 next_write_at = 100;
    for (u32 n = 1; n <= SAMPLES; n++) {
        s32 expected = OPLL_calc(opll);
        fm.catch_up(FIRST_TIME + n * Probe::CHIP_SAMPLE_CYCLES - 1);
        level += samples[0];
        samples[0] = 0;
        double output = 2.0 * expected * Probe::LEVEL_SCALE * 256; // as the synth scales its sum
        double error = output - level;
        totals.error += error * error;
        totals.signal += output * output;
        for (u8 channel = 0; channel < 6; channel++) {
            restarting[channel] = opll->slot[channel * 2 + 1].eg_state == Probe::EG_DAMP;
        }

        if ((n & 3) == 2) {
            // our last sample, ahead of any restart in this batch that the chip hasn't reached yet
            for (u8 i = 0; i < Probe::SLOTS; i++) {
                u8 channel = i >> 1;
                const OPLL_SLOT& carrier = opll->slot[i | 1];
                if (carrier.eg_out > Probe::EG_MAX || restarting[channel]) {
                    continue;
                }
                totals.phases++;
                if ((opll->slot[i].pg_phase & 0x7FFFF) != Probe::phase(fm, i)) {
                    totals.phase_errors++;
                    report("phase", seed, n, i, opll, fm, writes);
                }
            }
        }
        if ((n & 3) != 3) {
            continue;
        }

        // Only without feedback: within a batch an envelope's steps come early, and feedback can carry
        // the difference on long after.
        for (u8 i = 0; i < Probe::SLOTS; i += 2) {
            const OPLL_SLOT& modulator = opll->slot[i];
            if (opll->slot[i + 1].eg_out <= Probe::EG_MAX && modulator.patch->FB == 0 && MODULATOR_TOLERANCE < abs(modulator.output[0] - Probe::output(fm, i))) {
                totals.modulator_errors++;
                report("modulator", seed, n, i, opll, fm, writes);
            }
        }
        for (u8 i = 0; i < Probe::SLOTS; i++) {
            const OPLL_SLOT& slot = opll->slot[i];
            if (slot.eg_state != Probe::eg_state(fm, i) || slot.eg_out != Probe::eg(fm, i)) {
                totals.envelope_errors++;
                report("envelope", seed, n, i, opll, fm, writes);
            }
        }

        if (n < next_write_at) {
            continue;
        }
        next_write_at = n + 4 * (1 + rng() % 4000);
        for (u32 count = 1 + rng() % 4; count != 0; count--) {
            Write write = next_write(workload, rng);
            writes.push_back(write);
            OPLL_writeReg(opll, write.reg, write.val);
            fm.write_address(write.reg);
            fm.write_data(write.val);
        }
    }
    OPLL_delete(opll);
}

int main()
{
    struct
    {
        const char* name;
        Workload workload;
        double min_db; // of the output over the error
    } static const CASES[] = {
        {"notes", NOTES, 25},
        {"notes and custom instrument", NOTES_AND_PATCH, 16},
        {"any register", ANY_REGISTER, 16},
    };

    bool passed = true;
    for (const auto& c : CASES) {
        Totals totals;
        for (u32 seed = 0; seed < SEEDS; seed++) {
            run(c.workload, seed, totals);
        }
        double db = 10 * log10(totals.signal / max(totals.error, 1.0));
        bool ok = totals.phase_errors == 0 && totals.envelope_errors == 0 && totals.modulator_errors == 0 && c.min_db <= db;
        printf("%s: output %.1f dB over the error (at least %.0f), %u of %u phases, %u envelopes and %u modulators differ: %s\n", c.name, db, c.min_db, totals.phase_errors, totals.phases, totals.envelope_errors, totals.modulator_errors, ok ? "PASS" : "FAIL");
        passed = passed && ok;
    }
    return passed ? 0 : 1;
}
