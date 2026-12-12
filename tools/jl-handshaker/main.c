// jl-handshaker: JieLi USB_KEY sender for a Raspberry Pi Pico 2 (RP2350).
//
// The JieLi boot ROM enters USB download (UBOOT) mode when it sees the 16-bit key 0x16EF
// bit-banged on D+/D- at power-on, and ACKs by holding both lines low for 1-2 ms
// (kagaimiq jielie isp/usb/usb-key.md). After the ACK we release the bus so the PC side
// enumerates the chip, then `jl-uboot-tool` can dump the flash. See README.md for wiring.
//
// The references disagree on which line is the clock (kagaimiq: D+ clock, D- data;
// ElectronicCats scope capture of a real dongle on BR17: D- clock, D+ data), so frames
// alternate between the two mappings; a frame with the wrong mapping is simply ignored.
//
// ACK sensing needs EXTERNAL pullups (2.2k-4.7k) from PIN_PULL to each line: the MCU's
// internal ~50k pullups lose to the chip's and the PC's 15k pulldowns and would read a
// false ACK. PIN_PULL is driven high only while sensing and is high-Z otherwise, so the
// resistors don't load the USB lines once the PC takes over.

#include <stdio.h>
#include "pico/stdlib.h"

#define PIN_DP      2      // -> badge D+
#define PIN_DM      3      // -> badge D-
#define PIN_PULL    4      // -> 2.2k-4.7k -> D+, and 2.2k-4.7k -> D-
#define PIN_LED     25     // Pico 2 onboard LED

#define JL_KEY      0x16EF
#define HALF_US     10     // 20 us bit period = 50 kHz; the ROM receives in software, not strict
#define SENSE_US    60     // per-frame window to catch the start of an ACK
#define ACK_LOW_US  300    // continuous both-low needed to accept an ACK (chip holds 1-2 ms)
#define ACK_MAX_US  4000   // give up confirming after this

static void lines_release(void) {
    gpio_set_dir(PIN_DP, GPIO_IN);
    gpio_set_dir(PIN_DM, GPIO_IN);
    gpio_disable_pulls(PIN_DP);
    gpio_disable_pulls(PIN_DM);
    gpio_set_dir(PIN_PULL, GPIO_IN);       // pullups floating = no load on the bus
}

static void pull_on(void) {
    gpio_put(PIN_PULL, 1);
    gpio_set_dir(PIN_PULL, GPIO_OUT);
}

// One 16-bit key frame, MSB first: data set while clock is low, chip latches on clock rise.
static void send_frame(uint clk, uint dat) {
    gpio_put(PIN_DP, 1);
    gpio_put(PIN_DM, 1);
    gpio_set_dir(PIN_DP, GPIO_OUT);
    gpio_set_dir(PIN_DM, GPIO_OUT);
    for (int i = 15; i >= 0; i--) {
        gpio_put(dat, (JL_KEY >> i) & 1);
        gpio_put(clk, 0);
        busy_wait_us(HALF_US);
        gpio_put(clk, 1);                  // rising edge: chip samples data
        busy_wait_us(HALF_US);
    }
    gpio_put(dat, 1);
}

static bool both_low(void) {
    return !gpio_get(PIN_DP) && !gpio_get(PIN_DM);
}

// Release the lines, switch the external pullups on, and look for the ACK.
static bool sense_ack(void) {
    lines_release();
    pull_on();
    busy_wait_us(3);                       // settle through the pullups
    absolute_time_t t0 = get_absolute_time();
    while (absolute_time_diff_us(t0, get_absolute_time()) < SENSE_US) {
        if (both_low()) {
            absolute_time_t lo = get_absolute_time();
            while (both_low()) {
                int64_t held = absolute_time_diff_us(lo, get_absolute_time());
                if (held >= ACK_LOW_US) return true;
                if (absolute_time_diff_us(t0, get_absolute_time()) > ACK_MAX_US) return false;
            }
        }
    }
    return false;
}

int main(void) {
    gpio_init(PIN_DP);
    gpio_init(PIN_DM);
    gpio_init(PIN_PULL);
    gpio_init(PIN_LED);
    gpio_set_dir(PIN_LED, GPIO_OUT);
    lines_release();
    stdio_init_all();

    // Self-check: with the pullups on, an idle bus must read high. Low here means the
    // external resistors are missing (pulldowns win) or the bus is held low; hunting in
    // that state would report a false ACK, so refuse.
    pull_on();
    busy_wait_us(20);
    bool fitted = gpio_get(PIN_DP) && gpio_get(PIN_DM);
    lines_release();
    if (!fitted) {
        while (true) {                     // fast double-blink = check wiring
            for (int i = 0; i < 2; i++) { gpio_put(PIN_LED, 1); sleep_ms(80); gpio_put(PIN_LED, 0); sleep_ms(80); }
            printf("jl-handshaker: bus reads LOW with pullups on: fit 2.2k-4.7k from GP4 to D+ and to D-\n");
            sleep_ms(600);
        }
    }

    // Hunt: alternate mappings every frame until the ACK. Power the badge up (plug its USB
    // into the PC) while this runs.
    static const char *names[2] = {"D+ clock / D- data (kagaimiq)", "D- clock / D+ data (ElectronicCats)"};
    uint32_t frames = 0;
    absolute_time_t last_report = get_absolute_time();
    int mapping = 0;
    while (true) {
        uint clk = mapping == 0 ? PIN_DP : PIN_DM;
        uint dat = mapping == 0 ? PIN_DM : PIN_DP;
        send_frame(clk, dat);
        frames++;
        if (sense_ack()) {
            lines_release();               // hand the bus to the PC
            gpio_put(PIN_LED, 1);          // solid = ACK
            while (true) {
                printf("jl-handshaker: ACK after %lu frames, last mapping sent: %s. "
                       "Bus released; the chip should now enumerate in UBOOT mode.\n",
                       (unsigned long)frames, names[mapping]);
                sleep_ms(2000);
            }
        }
        lines_release();
        mapping ^= 1;
        if (absolute_time_diff_us(last_report, get_absolute_time()) > 1000000) {
            gpio_xor_mask(1u << PIN_LED);  // ~1 Hz blink = hunting
            printf("jl-handshaker: hunting, %lu frames sent\n", (unsigned long)frames);
            last_report = get_absolute_time();
        }
    }
}
