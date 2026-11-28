#pragma once

#include <base/hash.hpp>
#include <base/min_max.hpp>
#include <emu/emu.hpp>
#include <platform/pico/control.hpp>

namespace mite {

// The firmware's side of scripts/device.py's mailbox (control.hpp), which is read and written a few
// times per frame at most. C linkage keeps the name plain.
extern "C" volatile Control device_control;

// Reports the status and stops, for good.
[[noreturn]] void stop(ControlStatus status);

// Reports an error (printf-like) and stops.
[[noreturn]] void fail(const char* format, ...);

// Returns once the host has served the request and set STATUS_RUNNING.
void wait_for_host(ControlStatus status);

// The initial state, streamed in by the host a chunk at a time.
class HostStateReader final : public Reader
{
private:
    u32 requested_ = 0;
    u32 chunk_size_ = 0;
    u32 pos_ = 0; // in the chunk

public:
    u32 size() const override
    {
        return device_control.from_state_size;
    }

    void read(Span<byte> out) override
    {
        auto& ctl = device_control;
        for (byte& b : out) {
            if (pos_ == chunk_size_) {
                chunk_size_ = min(size() - requested_, STATE_CHUNK_SIZE);
                requested_ += chunk_size_;
                pos_ = 0;
                ctl.state_chunk_size = chunk_size_;
                wait_for_host(STATUS_STATE_IN);
            }
            b = (byte)ctl.state_chunk[pos_++];
        }
    }
};

// The final state, hashed, and streamed out to the host with FLAG_TO_STATE.
class HostStateWriter final : public Writer
{
private:
    u32 pos_ = 0; // in the chunk

public:
    u32 hash = FNV1A_BASIS;
    u32 size = 0;

    void write(Span<const byte> data) override
    {
        auto& ctl = device_control;
        hash = fnv1a(data, hash);
        size += (u32)data.size();
        if (!(ctl.flags & FLAG_TO_STATE)) {
            return;
        }
        for (byte b : data) {
            ctl.state_chunk[pos_++] = (u8)b;
            if (pos_ == STATE_CHUNK_SIZE) {
                flush();
            }
        }
    }

    // hands the rest to the host
    void flush()
    {
        if (pos_ != 0) {
            device_control.state_chunk_size = pos_;
            wait_for_host(STATUS_STATE_OUT);
            pos_ = 0;
        }
    }
};

} // namespace mite
