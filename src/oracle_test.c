/* oracle_test.c - tools/oracle.h: input lines, .fm2 rows and the sound register decoding. */
#include <math.h>
#include <stdio.h>

#include "../tools/oracle.h"

static int fails;
#define EXPECT(c) do { if (!(c)) { fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

int main(void)
{
    uint8_t a = 0, b = 0;
    bool reset = true;
    EXPECT(Ora_InputLine("R..UT..A\n", &a, &b) == 1 && a == (ORA_R | ORA_U | ORA_T | ORA_A) && b == 0);
    EXPECT(Ora_InputLine(".L......|......B.", &a, &b) == 1 && a == ORA_L && b == ORA_B);
    EXPECT(Ora_InputLine("# comment", &a, &b) == 0 && Ora_InputLine("\n", &a, &b) == 0);
    EXPECT(Ora_InputLine("RLDU", &a, &b) == -1);
    EXPECT(Ora_Fm2Line("|0|....T...|........||\n", &a, &b, &reset) == 1 && a == ORA_T && b == 0 && !reset);
    EXPECT(Ora_Fm2Line("|2|R......A|.L......||", &a, &b, &reset) == 1 && a == (ORA_R | ORA_A) && b == ORA_L && reset);
    EXPECT(Ora_Fm2Line("romFilename Super Mario Bros.", &a, &b, &reset) == 0);
    EXPECT(Ora_Fm2Line("|x|........|", &a, &b, &reset) == -1);

    OraApuRegs r = { 0 };
    OraChannel ch[ORA_CHANNELS];
    int fm;
    Ora_ApuWrite(&r, 0x4000, 0xBF);   /* duty 2, halt, constant volume 15 */
    Ora_ApuWrite(&r, 0x4002, 0xFD);
    Ora_ApuWrite(&r, 0x4003, 0x08);   /* period $0FD, length index 1 */
    Ora_ApuWrite(&r, 0x400E, 0x83);   /* noise short mode, period 32 */
    Ora_ApuWrite(&r, 0x4015, 0x09);
    Ora_ApuWrite(&r, 0x4017, 0x80);
    Ora_ApuWrite(&r, 0x4014, 0x02);   /* OAM DMA: not a sound register */
    Ora_Decode(&r, ch, &fm);
    EXPECT(ch[ORA_PULSE1].enabled && ch[ORA_PULSE1].period == 0xFD && ch[ORA_PULSE1].duty == 2);
    EXPECT(ch[ORA_PULSE1].volume == 15 && ch[ORA_PULSE1].constant && ch[ORA_PULSE1].halt && ch[ORA_PULSE1].length_index == 1);
    EXPECT(fabs(ch[ORA_PULSE1].freq_hz - 440.4) < 0.1);   /* $0FD is A4 */
    EXPECT(ch[ORA_NOISE].enabled && ch[ORA_NOISE].mode == 1 && ch[ORA_NOISE].period == 32);
    EXPECT(!ch[ORA_PULSE2].enabled && fm == 1 && !r.written[0x14]);
    EXPECT(ch[ORA_DMC].addr == 0xC000 && ch[ORA_DMC].len == 1 && ch[ORA_DMC].period == 428);

    OraChannel x = ch[ORA_PULSE1];
    double va, vb;
    EXPECT(Ora_ChannelDiff(&ch[ORA_PULSE1], &x, &va, &vb) == NULL);
    x.duty = 1;
    const char *d = Ora_ChannelDiff(&ch[ORA_PULSE1], &x, &va, &vb);
    EXPECT(d && !strcmp(d, "duty") && va == 2 && vb == 1);
    EXPECT(Ora_B64('A') == 0 && Ora_B64('/') == 63 && Ora_B64('*') == -1 && Ora_B64(0) == -1);

    if (fails) return 1;
    puts("oracle_test: ok");
    return 0;
}
