/*
 * Mote (sseed-presence T-6114): ESP32-S3 PIE body of LVGL's masked color
 * fill into an RGB565_SWAPPED buffer, 8 pixels per step.
 *
 * void muse_mix565s_body(uint16_t *dst, const uint16_t *mix, uint32_t blocks,
 *                        const uint16_t *tbl);
 *   a2 dst    16-byte aligned, `blocks` x 8 RGB565_SWAPPED pixels, in place
 *   a3 mix    16-byte aligned, one u16 per pixel: (mask + 4) >> 3, 0..32
 *   a4 blocks number of 8-pixel steps
 *   a5 tbl    u16 table: [0]=1 [1]=256 [2]=31 [3]=63 [4]=32 [5]=2048
 *                        [6]=fg R5 [7]=fg G6 [8]=fg B5
 *
 * Per channel c: out = ((fg_c - bg_c) * mix >> 5) + bg_c, an arithmetic
 * shift. That equals LVGL's packed lv_color_16_16_mix() bit for bit
 * (checked on the host over 1.1e9 samples, and on the device by >simdtest),
 * including mix 32 (mask 255: fg) and 0 (bg unchanged), so the loop has no
 * branches. EE.VMUL keeps the low 16 bits of (product >> SAR), which also
 * gives the 16-bit lane shifts PIE lacks: x >> k is x * 1 with SAR = k,
 * and x << k is x * 2^k with SAR = 0.
 */
    .text
    .align  4
    .global muse_mix565s_body
    .type   muse_mix565s_body, @function

muse_mix565s_body:
    entry   a1, 32
    beqz    a4, .Ldone
    addi    a6,  a5, 0          // &1
    addi    a7,  a5, 2          // &256
    addi    a8,  a5, 4          // &31
    addi    a9,  a5, 6          // &63
    addi    a10, a5, 8          // &32
    addi    a11, a5, 10         // &2048
    addi    a12, a5, 12         // &fg R
    addi    a13, a5, 14         // &fg G
    addi    a14, a5, 16         // &fg B
    ee.vldbc.16  q7, a6         // q7 = 1 in every lane, kept for the loop

    loopnez a4, .Lloop_end
        ee.vld.128.ip   q0, a2, 0       // q0 = 8 swapped dst pixels (dst not advanced)
        ee.vld.128.ip   q5, a3, 16      // q5 = 8 mix values
        // swapped -> RGB565: (d >> 8) | (d << 8)
        ssai    8
        ee.vmul.u16     q1, q0, q7      // q1 = d >> 8
        ee.vldbc.16     q6, a7          // 256
        ssai    0
        ee.vmul.u16     q0, q0, q6      // q0 = d << 8 (low 16 bits)
        ee.orq          q0, q0, q1      // q0 = bg RGB565
        // split bg: B = v & 31, G = (v >> 5) & 63, R = v >> 11
        ee.vldbc.16     q6, a8          // 31
        ee.andq         q4, q0, q6      // q4 = bg B
        ssai    5
        ee.vmul.u16     q3, q0, q7      // v >> 5
        ee.vldbc.16     q6, a9          // 63
        ee.andq         q3, q3, q6      // q3 = bg G
        ssai    11
        ee.vmul.u16     q2, q0, q7      // q2 = bg R
        // mix each channel: c = ((fg - bg) * mix >> 5) + bg
        ssai    5
        ee.vldbc.16     q6, a12         // fg R
        ee.vsubs.s16    q1, q6, q2
        ee.vmul.s16     q1, q1, q5
        ee.vadds.s16    q2, q1, q2      // q2 = R
        ee.vldbc.16     q6, a13         // fg G
        ee.vsubs.s16    q1, q6, q3
        ee.vmul.s16     q1, q1, q5
        ee.vadds.s16    q3, q1, q3      // q3 = G
        ee.vldbc.16     q6, a14         // fg B
        ee.vsubs.s16    q1, q6, q4
        ee.vmul.s16     q1, q1, q5
        ee.vadds.s16    q4, q1, q4      // q4 = B
        // repack: R << 11 | G << 5 | B
        ssai    0
        ee.vldbc.16     q6, a11         // 2048
        ee.vmul.u16     q2, q2, q6
        ee.vldbc.16     q6, a10         // 32
        ee.vmul.u16     q3, q3, q6
        ee.orq          q2, q2, q3
        ee.orq          q2, q2, q4      // q2 = result RGB565
        // RGB565 -> swapped, store
        ee.vldbc.16     q6, a7          // 256
        ee.vmul.u16     q0, q2, q6      // r << 8 (SAR still 0)
        ssai    8
        ee.vmul.u16     q1, q2, q7      // r >> 8
        ee.orq          q0, q0, q1
        ee.vst.128.ip   q0, a2, 16
.Lloop_end:

.Ldone:
    retw.n
