#include <base/log.hpp>
#include <base/min_max.hpp>
#include <platform/mcu/input/gamepad_driver.hpp>
// clang-format off
#include <tusb.h>
#include <host/usbh_pvt.h>
// clang-format on
#include <cstring>

namespace mite {

// Our TinyUSB driver for Xbox gamepads, which use vendor-specific USB classes:
// * Xbox 360 and other XInput gamepads. The protocol is undocumented: the Linux xpad driver is the
//   reference.
// * Xbox One and Series gamepads, which speak GIP, specified by Microsoft in MS-GIPUSB.

static constexpr u8 XBOX360_SUBCLASS = 0x5D;
static constexpr u8 XBOX360_PROTOCOL = 0x01;
static constexpr u8 XBOXONE_SUBCLASS = 0x47;
static constexpr u8 XBOXONE_PROTOCOL = 0xD0;

// The GamepadState button for each of the 16 button bits in an input report
static constexpr u32 XBOX360_BUTTON_MASKS[16] = {GAMEPAD_UP, GAMEPAD_DOWN, GAMEPAD_LEFT, GAMEPAD_RIGHT,
    GAMEPAD_START, GAMEPAD_SELECT, GAMEPAD_L3, GAMEPAD_R3, GAMEPAD_L1, GAMEPAD_R1, GAMEPAD_HOME, 0, GAMEPAD_SOUTH,
    GAMEPAD_EAST, GAMEPAD_WEST, GAMEPAD_NORTH};
static constexpr u32 XBOXONE_BUTTON_MASKS[16] = {0, 0, GAMEPAD_START, GAMEPAD_SELECT, GAMEPAD_SOUTH, GAMEPAD_EAST,
    GAMEPAD_WEST, GAMEPAD_NORTH, GAMEPAD_UP, GAMEPAD_DOWN, GAMEPAD_LEFT, GAMEPAD_RIGHT, GAMEPAD_L1, GAMEPAD_R1,
    GAMEPAD_L3, GAMEPAD_R3};
// Minimum input report sizes, through the sticks
static constexpr u32 XBOX360_REPORT_SIZE = 14;
static constexpr u32 XBOXONE_REPORT_SIZE = 18;

// Xbox One packet layout: type, flags, sequence number, payload length (varint), payload.
// Startup: the gamepad repeats Hello until the host answers. The host then requests its metadata,
// starts it, turns on its LED and stops its motors (some gamepads report nothing until they get a
// motor command). A gamepad also resends Hello after a reset or a lost message, so every Hello
// restarts the sequence.
static constexpr u8 GIP_ACK = 0x01; // Protocol Control
static constexpr u8 GIP_HELLO = 0x02;
static constexpr u8 GIP_METADATA = 0x04;
static constexpr u8 GIP_GUIDE = 0x07; // the Xbox button
static constexpr u8 GIP_INPUT = 0x20;
// Flags
static constexpr u8 GIP_FRAGMENT = 0x80; // part of a long message: its total length or offset follows
static constexpr u8 GIP_INIT_FRAG = 0x40; // the first fragment
static constexpr u8 GIP_SYSTEM = 0x20;
static constexpr u8 GIP_ACME = 0x10; // the sender requests an ACK
static constexpr u8 GIP_SUBDEVICE = 0x07; // 0 for the gamepad itself
static constexpr u8 GIP_METADATA_REQUEST[] = {GIP_METADATA, GIP_SYSTEM, 0x00, 0x00};
static constexpr u8 GIP_START[] = {0x05, GIP_SYSTEM, 0x00, 0x01, 0x00}; // Set Device State: Start
static constexpr u8 GIP_LED_ON[] = {0x0A, GIP_SYSTEM, 0x00, 0x03, 0x00, 0x01, 0x14}; // on at 20%
static constexpr u8 GIP_MOTORS_OFF[] = {0x09, 0x00, 0x00, 0x09, 0x00, 0x0F, 0, 0, 0, 0, 0, 0, 0}; // Direct Motor
static constexpr u32 GIP_ACK_SIZE = 13;

// Startup progress of an Xbox One gamepad
enum GipStep : u8
{
    GIP_AWAIT_HELLO,
    GIP_SEND_METADATA_REQUEST,
    GIP_AWAIT_METADATA, // until its last fragment
    GIP_SEND_START,
    GIP_SEND_LED,
    GIP_SEND_MOTORS_OFF,
    GIP_STARTED,
};

struct XboxGamepad final
{
    alignas(4) u8 report[64];
    GamepadState state; // last reported
    u8 packet[GIP_ACK_SIZE]; // packet being sent, sized for the largest
    u8 address; // USB address of the device, 0 if the slot is free
    u8 in; // IN endpoint of the Xbox interface, 0 if none
    u8 out; // OUT endpoint, 0 if none
    u8 in_size;
    bool one; // Xbox One (GIP) rather than Xbox 360
    GipStep step;
    bool ack_pending; // send the ACK once the current packet completes
    u16 fragmented_size; // total size of the fragmented message being received
    u8 ack[GIP_ACK_SIZE];
    bool connected; // configured and reporting
    u8 sequence; // last sequence number of system messages (Xbox One)
    u8 motor_sequence; // last sequence number of motor commands, counted separately
};

static XboxGamepad xboxes[GAMEPAD_SLOTS];

static bool receive(XboxGamepad& xbox)
{
    if (!usbh_edpt_claim(xbox.address, xbox.in)) {
        return false;
    }
    if (!usbh_edpt_xfer(xbox.address, xbox.in, xbox.report, xbox.in_size)) {
        usbh_edpt_release(xbox.address, xbox.in);
        return false;
    }
    return true;
}

// Returns false if a packet is already being sent. On Xbox One gamepads, a sequence number of 0 is
// replaced with the next one from the matching counter (0 is reserved).
template <size_t SIZE>
static bool send(XboxGamepad& xbox, const u8 (&packet)[SIZE])
{
    static_assert(SIZE <= sizeof(xbox.packet));
    if (xbox.out == 0 || !usbh_edpt_claim(xbox.address, xbox.out)) {
        return false;
    }
    memcpy(xbox.packet, packet, SIZE);
    if (xbox.one && xbox.packet[2] == 0) {
        u8& sequence = (xbox.packet[1] & GIP_SYSTEM) != 0 ? xbox.sequence : xbox.motor_sequence;
        sequence = (u8)(sequence % 255 + 1);
        xbox.packet[2] = sequence;
    }
    if (!usbh_edpt_xfer(xbox.address, xbox.out, xbox.packet, SIZE)) {
        usbh_edpt_release(xbox.address, xbox.out);
        return false;
    }
    return true;
}

// Sends the ACK now, or once the packet being sent completes
static void acknowledge(XboxGamepad& xbox)
{
    xbox.ack_pending = !send(xbox, xbox.ack);
}

// Sends the next startup packet of an Xbox One gamepad
static void continue_start(XboxGamepad& xbox)
{
    bool sent = xbox.step == GIP_SEND_METADATA_REQUEST ? send(xbox, GIP_METADATA_REQUEST)
        : xbox.step == GIP_SEND_START                  ? send(xbox, GIP_START)
        : xbox.step == GIP_SEND_LED                    ? send(xbox, GIP_LED_ON)
                                                       : xbox.step == GIP_SEND_MOTORS_OFF && send(xbox, GIP_MOTORS_OFF);
    xbox.step = (GipStep)(xbox.step + sent);
}

// Opens the endpoints of the first Xbox interface of a device, for the claimed slot (devices
// enumerate one at a time). Returns the length of the interface descriptors, or 0 to decline it.
MITE_COLD static u16 xbox_open(u8, u8 address, const tusb_desc_interface_t* itf, u16 length)
{
    bool is360 = itf->bInterfaceSubClass == XBOX360_SUBCLASS && itf->bInterfaceProtocol == XBOX360_PROTOCOL;
    bool is_one = itf->bInterfaceSubClass == XBOXONE_SUBCLASS && itf->bInterfaceProtocol == XBOXONE_PROTOCOL;
    if (itf->bInterfaceClass != TUSB_CLASS_VENDOR_SPECIFIC || !(is360 || is_one)) {
        return 0;
    }
    u32 slot = gamepad_claim_slot();
    if (xboxes[slot].in != 0) {
        return 0;
    }
    XboxGamepad& xbox = xboxes[slot];
    const u8* end = reinterpret_cast<const u8*>(itf) + length;
    const u8* desc = tu_desc_next(itf);
    for (; desc < end && tu_desc_type(desc) != TUSB_DESC_INTERFACE; desc = tu_desc_next(desc)) {
        auto endpoint = reinterpret_cast<const tusb_desc_endpoint_t*>(desc);
        if (tu_desc_type(desc) != TUSB_DESC_ENDPOINT || endpoint->bmAttributes.xfer != TUSB_XFER_INTERRUPT || !tuh_edpt_open(address, endpoint)) {
            continue;
        }
        if (tu_edpt_dir(endpoint->bEndpointAddress) == TUSB_DIR_IN) {
            xbox.in = endpoint->bEndpointAddress;
            xbox.in_size = (u8)min((u32)tu_edpt_packet_size(endpoint), (u32)sizeof(xbox.report));
        } else {
            xbox.out = endpoint->bEndpointAddress;
        }
    }
    if (xbox.in == 0) {
        xbox = {};
        return 0;
    }
    xbox.address = address;
    xbox.one = is_one;
    return (u16)(desc - reinterpret_cast<const u8*>(itf));
}

// Shows the player number on the LEDs of an Xbox 360 gamepad, flashing first on connect
MITE_COLD static void show_player(XboxGamepad& xbox, u32 slot, bool flash)
{
    const u8 led[] = {0x01, 0x03, (u8)((flash ? 0x02 : 0x06) + gamepad_player(slot))};
    send(xbox, led);
}

MITE_COLD void xbox_show_players()
{
    for (u32 slot = 0; slot < GAMEPAD_SLOTS; slot++) {
        if (xboxes[slot].connected && !xboxes[slot].one) {
            show_player(xboxes[slot], slot, false);
        }
    }
}

// Slot of the device, or GAMEPAD_SLOTS if none
static u32 slot_of(u8 address)
{
    u32 slot = 0;
    while (slot < GAMEPAD_SLOTS && xboxes[slot].address != address) {
        slot++;
    }
    return slot;
}

// Called once the endpoints are configured. Connects the gamepad, unless another interface of the
// same device took the slot meanwhile.
MITE_COLD static bool xbox_set_config(u8 address, u8 itf)
{
    u32 slot = slot_of(address);
    if (slot != GAMEPAD_SLOTS) {
        XboxGamepad& xbox = xboxes[slot];
        u16 vid = 0;
        u16 pid = 0;
        tuh_vid_pid_get(address, &vid, &pid);
        if (gamepad_free_slot() != slot) {
            xbox = {};
        } else if (receive(xbox)) {
            xbox.connected = true;
            gamepad_connect(slot, address);
            if (!xbox.one) {
                show_player(xbox, slot, true);
            }
        } else {
            xbox = {};
            MITE_LOGW("USB device %04X:%04X: No reports", vid, pid);
        }
    }
    usbh_driver_set_config_complete(address, itf);
    return true;
}

static bool xbox_transferred(u8 address, u8 endpoint, xfer_result_t result, u32 length)
{
    u32 slot = slot_of(address);
    if (slot == GAMEPAD_SLOTS) {
        return true;
    }
    XboxGamepad& xbox = xboxes[slot];
    if (endpoint == xbox.out) {
        if (xbox.ack_pending) {
            acknowledge(xbox);
        } else {
            continue_start(xbox);
        }
        return true;
    }
    const u8* report = xbox.report;
    auto read_u16 = [&](u32 at) {
        return (u32)(report[at] | report[at + 1] << 8);
    };
    // Reads the buttons and the 16-bit sticks, inverting Y, which points up in the report
    auto decode = [&](u32 buttons, u32 sticks) {
        auto stick = [&](u32 at) {
            return (s8)report[at + 1];
        };
        xbox.state = {buttons, stick(sticks), (s8)~stick(sticks + 2), stick(sticks + 4), (s8)~stick(sticks + 6)};
        gamepad_report(slot, xbox.state);
    };
    if (result != XFER_RESULT_SUCCESS) {
        length = 0;
    }
    if (!xbox.one) {
        if (report[0] == 0x00 && length >= XBOX360_REPORT_SIZE) {
            // 8-bit triggers
            u32 triggers = gamepad_past(report[4], xbox.state.buttons, GAMEPAD_L2) |
                gamepad_past(report[5], xbox.state.buttons, GAMEPAD_R2);
            decode(gamepad_buttons(read_u16(2), XBOX360_BUTTON_MASKS) | triggers, 6);
        }
    } else if (length >= 4 && (report[1] & GIP_SUBDEVICE) == 0) {
        // System and gamepad messages share type numbers: check the system flag
        u8 type = report[0];
        u8 flags = report[1];
        bool system = (flags & GIP_SYSTEM) != 0;
        bool input = !system && type == GIP_INPUT;
        bool fragment = (flags & GIP_FRAGMENT) != 0;
        u32 at = 3;
        auto varint = [&] {
            u32 value = 0;
            for (u32 shift = 0; at < length && shift < 28; shift += 7) {
                u8 byte = report[at++];
                value |= (u32)(byte & 0x7F) << shift;
                if ((byte & 0x80) == 0) {
                    break;
                }
            }
            return value;
        };
        u32 payload = varint();
        // Bytes of the message received so far, and its total size
        u32 received = payload;
        u32 size = payload;
        if (fragment) {
            u32 total_or_offset = varint();
            if ((flags & GIP_INIT_FRAG) != 0) {
                xbox.fragmented_size = (u16)total_or_offset;
            } else {
                received += total_or_offset;
            }
            size = xbox.fragmented_size;
        }
        // Acknowledge messages that request it and, as MS-GIPUSB specifies for the host, the first
        // and last fragment of a long message. The ACK holds the message type, the bytes received
        // and the bytes remaining.
        if ((flags & GIP_ACME) != 0 || (fragment && payload != 0 && ((flags & GIP_INIT_FRAG) != 0 || received == size))) {
            u32 remaining = size - received;
            const u8 ack[GIP_ACK_SIZE] = {GIP_ACK, GIP_SYSTEM, report[2], 0x09, 0x00, type, (u8)(flags & GIP_SYSTEM),
                (u8)received, (u8)(received >> 8), 0, 0, (u8)remaining, (u8)(remaining >> 8)};
            memcpy(xbox.ack, ack, sizeof(ack));
            acknowledge(xbox);
        }
        if (input && length >= XBOXONE_REPORT_SIZE) {
            // 10-bit triggers; the Xbox button comes in a separate message (GIP_GUIDE)
            u32 triggers = gamepad_past(read_u16(6) >> 2, xbox.state.buttons, GAMEPAD_L2) |
                gamepad_past(read_u16(8) >> 2, xbox.state.buttons, GAMEPAD_R2);
            decode(gamepad_buttons(read_u16(4), XBOXONE_BUTTON_MASKS) | triggers | (xbox.state.buttons & GAMEPAD_HOME), 10);
        } else if (system && type == GIP_HELLO) {
            xbox.step = GIP_SEND_METADATA_REQUEST;
            continue_start(xbox);
        } else if (system && type == GIP_METADATA && (!fragment || payload == 0) && xbox.step == GIP_AWAIT_METADATA) {
            xbox.step = GIP_SEND_START; // metadata complete
            continue_start(xbox);
        } else if (system && type == GIP_GUIDE && length >= 5) {
            xbox.state.buttons = (xbox.state.buttons & ~GAMEPAD_HOME) | ((report[4] & 1) != 0 ? GAMEPAD_HOME : 0);
            gamepad_report(slot, xbox.state);
        }
    }
    receive(xbox);
    return true;
}

MITE_COLD void xbox_drop(u32 slot)
{
    if (xboxes[slot].connected) {
        xboxes[slot] = {}; // pending transfers complete and are ignored
    }
}

// Called on unplug, whether or not the device became a gamepad
MITE_COLD static void xbox_close(u8 address)
{
    if (u32 slot = slot_of(address); slot != GAMEPAD_SLOTS) {
        if (xboxes[slot].connected) {
            gamepad_disconnect(slot);
        }
        xboxes[slot] = {};
    }
}

// Nothing to set up or tear down
static bool xbox_nothing()
{
    return true;
}

static const usbh_class_driver_t XBOX_DRIVER = {
    "Xbox", xbox_nothing, xbox_nothing, xbox_open, xbox_set_config, xbox_transferred, xbox_close};

extern "C" MITE_EXPORT usbh_class_driver_t const* usbh_app_driver_get_cb(u8* count)
{
    *count = 1;
    return &XBOX_DRIVER;
}

} // namespace mite
