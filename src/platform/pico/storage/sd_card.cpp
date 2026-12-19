// The FatFs disk driver (diskio.h) for an SD card in SPI mode, on the GPIOs given by board.hpp.
// Transfers block, and CRCs are checked both ways. A missing card fails at once, as the pull-up on
// the data line makes it read as 0xFF.

#include <platform/mcu/storage/sd_card.hpp>
#include <base/log.hpp>
#include <platform/pico/board.hpp>
#include <hardware/gpio.h>
#include <hardware/spi.h>
#include <pico/time.h>
// clang-format off
#include <ff.h>
#include <diskio.h>
// clang-format on

namespace mite {

static constexpr u32 INIT_BAUD = 400'000;
// Fastest first. SD cards allow 25 MHz by default, but some modules return the data too late for it.
static constexpr u32 BAUDS[] MITE_COLD_RODATA = {24'000'000, 16'000'000, 8'000'000, 4'000'000, 1'000'000};
static constexpr u32 BLOCK_SIZE = 512;

static constexpr u32 READY_TIMEOUT_US = 500'000; // also for a write to finish
static constexpr u32 READ_TIMEOUT_US = 200'000;
static constexpr u32 INIT_TIMEOUT_US = 1'000'000;

static constexpr u8 CMD0 = 0; // GO_IDLE_STATE
static constexpr u8 CMD8 = 8; // SEND_IF_COND
static constexpr u8 CMD12 = 12; // STOP_TRANSMISSION
static constexpr u8 CMD13 = 13; // SEND_STATUS
static constexpr u8 CMD16 = 16; // SET_BLOCKLEN
static constexpr u8 CMD17 = 17; // READ_SINGLE_BLOCK
static constexpr u8 CMD18 = 18; // READ_MULTIPLE_BLOCK
static constexpr u8 CMD24 = 24; // WRITE_BLOCK
static constexpr u8 CMD25 = 25; // WRITE_MULTIPLE_BLOCK
static constexpr u8 CMD55 = 55; // APP_CMD, before an ACMD
static constexpr u8 CMD58 = 58; // READ_OCR
static constexpr u8 CMD59 = 59; // CRC_ON_OFF
static constexpr u8 ACMD41 = 0x80 | 41; // SD_SEND_OP_COND

static constexpr u8 R1_IDLE = 0x01;
static constexpr u8 R1_ILLEGAL_COMMAND = 0x04;
static constexpr u8 R1_NONE = 0x80; // a bit that responses have clear

static constexpr u8 TOKEN_BLOCK = 0xFE; // a block read, or written with CMD24
static constexpr u8 TOKEN_MULTI_BLOCK = 0xFC; // written with CMD25
static constexpr u8 TOKEN_STOP = 0xFD; // ends CMD25

// Set by disk_initialize(), which FatFs calls first
static MITE_COLD_BSS bool initialized;
static MITE_COLD_BSS bool card_found; // it answered, even if it couldn't be initialized
static MITE_COLD_BSS bool byte_addressed; // SDSC cards (SDHC and SDXC count in blocks)
static MITE_COLD_BSS bool stream_allowed;
static MITE_COLD_BSS u8 stream_depth; // sd_card_begin_stream() calls not yet ended
// A multi-block read is open between disk_read() calls. The card stays selected, and waits for the
// clock to send next_sector.
static MITE_COLD_BSS bool stream_open;
static MITE_COLD_BSS u32 next_sector; // the one after the last read
// The card may still be storing the last write, while we prepare the next one. Its status is checked
// before the next transfer or sync.
static MITE_COLD_BSS bool write_pending;

MITE_ALWAYS_INLINE static spi_inst_t* card_spi()
{
    return SPI_INSTANCE(SD_CARD->spi);
}

MITE_COLD static u8 exchange(u8 out)
{
    u8 in;
    spi_write_read_blocking(card_spi(), &out, &in, 1);
    return in;
}

// CRC-7 of a command, with its end bit
MITE_COLD static u8 command_crc(const u8* frame, u32 size)
{
    u32 crc = 0;
    for (u32 i = 0; i < size; i++) {
        for (u32 bit = 0; bit < 8; bit++) {
            crc = (crc << 1) & 0xFF;
            if ((((u32)frame[i] << bit) ^ crc) & 0x80) {
                crc ^= 0x09;
            }
        }
    }
    return (u8)((crc << 1) | 1);
}

// CRC-16 (CCITT) of a data block, a byte at a time without a table
MITE_COLD static u16 block_crc(const u8* data)
{
    u32 crc = 0;
    for (u32 i = 0; i < BLOCK_SIZE; i++) {
        crc = ((crc >> 8) | (crc << 8)) & 0xFFFF;
        crc ^= data[i];
        crc ^= (crc & 0xFF) >> 4;
        crc ^= (crc << 12) & 0xFFFF;
        crc ^= (crc & 0xFF) << 5;
    }
    return (u16)crc;
}

// Waits while the card is busy, holding the data line low. Returns false if it takes too long.
MITE_COLD static bool wait_ready()
{
    u32 start = time_us_32();
    do {
        if (exchange(0xFF) == 0xFF) {
            return true;
        }
    } while (time_us_32() - start < READY_TIMEOUT_US);
    return false;
}

// After each change of the select line, the card needs 8 clocks to take or release the data line.
MITE_COLD static void deselect()
{
    gpio_put(SD_CARD->select, true);
    exchange(0xFF);
}

MITE_COLD static bool select()
{
    gpio_put(SD_CARD->select, false);
    exchange(0xFF);
    if (wait_ready()) {
        return true;
    }
    deselect();
    return false;
}

// Sends a command to the selected card. Returns its R1 response, with R1_NONE set if none came.
MITE_COLD static u8 command(u8 index, u32 arg)
{
    if ((index & 0x80) != 0) {
        u8 r1 = command(CMD55, 0);
        if (r1 > R1_IDLE) {
            return r1;
        }
        index &= 0x7F;
    }
    u8 frame[6] = {(u8)(0x40 | index), (u8)(arg >> 24), (u8)(arg >> 16), (u8)(arg >> 8), (u8)arg, 0};
    frame[5] = command_crc(frame, 5);
    exchange(0xFF); // older cards need 8 clocks after the last response
    spi_write_blocking(card_spi(), frame, sizeof(frame));
    if (index == CMD12) {
        exchange(0xFF); // a stuff byte
    }
    u8 r1 = R1_NONE;
    for (u32 i = 0; i < 10 && (r1 & R1_NONE) != 0; i++) {
        r1 = exchange(0xFF);
    }
    return r1;
}

// The 4 bytes after an R3 or R7 response's R1
MITE_COLD static u32 response_word()
{
    u8 bytes[4];
    spi_read_blocking(card_spi(), 0xFF, bytes, sizeof(bytes));
    return ((u32)bytes[0] << 24) | ((u32)bytes[1] << 16) | ((u32)bytes[2] << 8) | bytes[3];
}

MITE_COLD static bool receive_block(u8* data)
{
    u32 start = time_us_32();
    u8 token;
    do {
        token = exchange(0xFF);
    } while (token == 0xFF && time_us_32() - start < READ_TIMEOUT_US);
    if (token != TOKEN_BLOCK) {
        return false;
    }
    u8 crc[2];
    spi_read_blocking(card_spi(), 0xFF, data, BLOCK_SIZE);
    spi_read_blocking(card_spi(), 0xFF, crc, sizeof(crc));
    return block_crc(data) == ((crc[0] << 8) | crc[1]);
}

// Selects the card and sends it a command for a sector
MITE_COLD static bool start_transfer(u8 index, u32 sector)
{
    return select() && command(index, byte_addressed ? sector * BLOCK_SIZE : sector) == 0;
}

MITE_COLD static bool send_token(u8 token)
{
    bool ready = wait_ready();
    if (ready) {
        exchange(token);
    }
    return ready;
}

MITE_COLD static bool send_block(const u8* data, u8 token)
{
    if (!send_token(token)) {
        return false;
    }
    u16 crc = block_crc(data);
    u8 crc_bytes[2] = {(u8)(crc >> 8), (u8)crc};
    spi_write_blocking(card_spi(), data, BLOCK_SIZE);
    spi_write_blocking(card_spi(), crc_bytes, sizeof(crc_bytes));
    return (exchange(0xFF) & 0x1F) == 0x05; // accepted, not a CRC or write error
}

MITE_COLD static void end_stream()
{
    if (stream_open) {
        stream_open = false;
        command(CMD12, 0);
        deselect();
    }
}

MITE_COLD static bool finish_write()
{
    if (!write_pending) {
        return true;
    }
    write_pending = false;
    bool ok = select() && command(CMD13, 0) == 0 && exchange(0xFF) == 0;
    deselect();
    if (!ok) {
        MITE_LOGE("SD card: a write failed");
    }
    return ok;
}

MITE_COLD bool sd_card_found()
{
    return card_found;
}

MITE_COLD void sd_card_begin_stream()
{
    if (stream_depth++ == 0) {
        stream_allowed = true;
    }
}

MITE_COLD void sd_card_end_stream()
{
    if (--stream_depth == 0) {
        end_stream();
        stream_allowed = false;
    }
}

// Reads consecutive sectors, continuing the open stream if they come next in it
MITE_COLD static bool read_sectors(u8* buffer, u32 sector, u32 count)
{
    bool streaming = stream_allowed && sector == next_sector;
    next_sector = sector + count;
    if (!streaming) {
        end_stream();
    }
    bool ok = true;
    if (!stream_open) {
        stream_open = streaming || count > 1;
        ok = start_transfer(stream_open ? CMD18 : CMD17, sector);
    }
    for (u32 i = 0; ok && i < count; i++) {
        ok = receive_block(buffer + i * BLOCK_SIZE);
    }
    // After a failure, the card may be about to send a block. A command sent first can get it stuck.
    for (u32 i = 0; !ok && i < 4 * BLOCK_SIZE; i++) {
        exchange(0xFF);
    }
    if (!stream_open) {
        deselect();
    } else if (!streaming || !ok) {
        end_stream();
    }
    return ok;
}

// Whether blocks arrive intact at the current clock
MITE_COLD static bool test_read()
{
    u8 block[BLOCK_SIZE];
    bool ok = true;
    for (u32 i = 0; ok && i < 8; i++) {
        ok = start_transfer(CMD17, 0) && receive_block(block);
        deselect();
    }
    return ok;
}

// Resets the card, whatever its state, and gets it ready for transfers: SPI mode with CRCs, then
// the voltage check and the address mode.
MITE_COLD static bool initialize_card()
{
    spi_set_baudrate(card_spi(), INIT_BAUD);
    // The card may miss the first commands after power-up, or if a reset interrupted a transfer.
    // Don't wait for a high data line, as some modules hold it low until the first command. A
    // response of 0 can also mean that the card is finishing a write, which takes longer.
    u32 start = time_us_32();
    u32 attempts = 0;
    u8 r1;
    do {
        gpio_put(SD_CARD->select, true);
        for (u32 i = 0; i < 50; i++) {
            exchange(0xFF); // 1 ms of clocks deselected, over the 74 required
        }
        gpio_put(SD_CARD->select, false);
        exchange(0xFF);
        r1 = command(CMD0, 0);
        attempts++;
    } while (r1 != R1_IDLE && (attempts < 8 || (r1 == 0 && time_us_32() - start < READY_TIMEOUT_US)));
    card_found = card_found || r1 == R1_IDLE;
    bool ok = r1 == R1_IDLE && command(CMD59, 1) == R1_IDLE;
    u32 op_cond = 0;
    if (ok) {
        r1 = command(CMD8, 0x1AA); // 2.7-3.6 V, check pattern
        if ((r1 & R1_ILLEGAL_COMMAND) == 0) {
            ok = r1 == R1_IDLE && (response_word() & 0xFFF) == 0x1AA;
            op_cond = 1u << 30; // high capacity supported
        }
    }
    start = time_us_32();
    while (ok && (r1 = command(ACMD41, op_cond)) == R1_IDLE) {
        ok = time_us_32() - start < INIT_TIMEOUT_US;
    }
    ok = ok && r1 == 0;
    byte_addressed = true;
    if (ok && op_cond != 0) {
        ok = command(CMD58, 0) == 0;
        byte_addressed = (response_word() & (1u << 30)) == 0; // card capacity status
    }
    if (ok && byte_addressed) {
        ok = command(CMD16, BLOCK_SIZE) == 0;
    }
    deselect();
    return ok;
}

} // namespace mite

using namespace mite;

extern "C" MITE_EXPORT MITE_COLD DSTATUS disk_initialize(BYTE)
{
    stream_allowed = false;
    stream_open = false;
    next_sector = 0;
    write_pending = false;
    initialized = false;
    card_found = false;
    spi_init(card_spi(), INIT_BAUD);
    // Cards sample on the rising edge in modes 0 and 3 alike, but mode 0 makes the SPI block pause
    // after each byte, for a sixth of a transfer.
    spi_set_format(card_spi(), 8, SPI_CPOL_1, SPI_CPHA_1, SPI_MSB_FIRST);
    gpio_set_function(SD_CARD->clock, GPIO_FUNC_SPI);
    gpio_set_function(SD_CARD->out, GPIO_FUNC_SPI);
    gpio_set_function(SD_CARD->in, GPIO_FUNC_SPI);
    gpio_pull_up(SD_CARD->in);
    gpio_init(SD_CARD->select);
    gpio_put(SD_CARD->select, true);
    gpio_set_dir(SD_CARD->select, GPIO_OUT);
    for (u32 gpio = 0; gpio < 64; gpio++) {
        if ((SD_CARD->unused >> gpio) & 1) {
            gpio_pull_up(gpio);
        }
    }
    for (u32 baud : BAUDS) {
        // A failed read can leave the card stuck, so reset it before trying the next clock.
        if (!initialize_card()) {
            break;
        }
        u32 actual = spi_set_baudrate(card_spi(), baud);
        initialized = test_read();
        if (initialized) {
            break;
        }
        MITE_LOGW("SD card: can't read at %u kHz", (uint)(actual / 1000));
    }
    return initialized ? 0 : STA_NOINIT;
}

extern "C" MITE_EXPORT MITE_COLD DSTATUS disk_status(BYTE)
{
    return initialized ? 0 : STA_NOINIT;
}

extern "C" MITE_EXPORT MITE_COLD DRESULT disk_read(BYTE, BYTE* buffer, LBA_t sector, UINT count)
{
    if (!initialized) {
        return RES_NOTRDY;
    }
    if (!finish_write()) {
        return RES_ERROR;
    }
    bool ok = read_sectors(buffer, sector, count);
    if (!ok) {
        MITE_LOGW("SD card: couldn't read %u sectors at %u, trying again", (uint)count, (uint)sector);
        stream_allowed = false; // in case streaming is the problem
        ok = read_sectors(buffer, sector, count);
    }
    if (!ok) {
        MITE_LOGE("SD card: couldn't read %u sectors at %u", (uint)count, (uint)sector);
    }
    return ok ? RES_OK : RES_ERROR;
}

extern "C" MITE_EXPORT MITE_COLD DRESULT disk_write(BYTE, const BYTE* buffer, LBA_t sector, UINT count)
{
    if (!initialized) {
        return RES_NOTRDY;
    }
    end_stream();
    if (!finish_write()) {
        return RES_ERROR;
    }
    bool ok = start_transfer(count == 1 ? CMD24 : CMD25, sector);
    if (ok && count == 1) {
        ok = send_block(buffer, TOKEN_BLOCK);
    } else if (ok) {
        for (u32 i = 0; ok && i < count; i++) {
            ok = send_block(buffer + i * BLOCK_SIZE, TOKEN_MULTI_BLOCK);
        }
        ok = send_token(TOKEN_STOP) && ok;
        exchange(0xFF); // a stuff byte, before the card signals that it's busy
    }
    deselect();
    write_pending = ok;
    if (!ok) {
        MITE_LOGE("SD card: couldn't write %u sectors at %u", (uint)count, (uint)sector);
    }
    return ok ? RES_OK : RES_ERROR;
}

// FatFs only needs CTRL_SYNC here, which waits for the last write and checks it.
extern "C" MITE_EXPORT MITE_COLD DRESULT disk_ioctl(BYTE, BYTE code, void*)
{
    if (code != CTRL_SYNC) {
        return RES_PARERR;
    }
    if (!initialized) {
        return RES_NOTRDY;
    }
    end_stream();
    return finish_write() ? RES_OK : RES_ERROR;
}
