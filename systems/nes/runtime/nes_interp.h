/* nes_interp.h - the reference 6502 interpreter of the shared NES runtime: decodes the instruction at PC from the
 * bus and runs it with the nes_cpu.h helpers, then takes a pending NMI/IRQ. tools/nesrecomp's translated code
 * must behave exactly like it; it is the yardstick tools/oracle validates the runtime with (a dev module that
 * reads a ROM). Official opcodes only: returns false on any other. */
#ifndef NES_INTERP_H
#define NES_INTERP_H

#include "nes_cpu.h"

/* how the interpreter fetches instruction bytes: a read cycle on the bus (a tool may redefine it) */
#ifndef NES_FETCH
#define NES_FETCH(n, addr) nes_read(n, addr)
#endif

static inline bool nes_interp_step(Nes *n)
{
    uint16_t pc = n->s.cpu.pc;
    uint8_t op = NES_FETCH(n, pc), b1 = 0, b2 = 0;
    switch (op) {
    case 0x00: /* BRK imp */ n->s.cpu.pc = nes_brk(n, pc); break;
    case 0x01: /* ORA indx */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); nes_ora(n, nes_read(n, nes_indx(n, b1))); n->s.cpu.pc = (uint16_t)(pc + 2); break;
    case 0x05: /* ORA zp */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); nes_ora(n, nes_read(n, b1)); n->s.cpu.pc = (uint16_t)(pc + 2); break;
    case 0x06: /* ASL zp */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); NES_RMW(n, b1, nes_asl_v); n->s.cpu.pc = (uint16_t)(pc + 2); break;
    case 0x08: /* PHP imp */ nes_php(n, (uint16_t)(pc + 1)); n->s.cpu.pc = (uint16_t)(pc + 1); break;
    case 0x09: /* ORA imm */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); nes_ora(n, b1); n->s.cpu.pc = (uint16_t)(pc + 2); break;
    case 0x0A: /* ASL acc */ nes_implied(n, (uint16_t)(pc + 1)); NES_A = nes_asl_v(n, NES_A); n->s.cpu.pc = (uint16_t)(pc + 1); break;
    case 0x0D: /* ORA abs */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); b2 = NES_FETCH(n, (uint16_t)(pc + 2)); nes_ora(n, nes_read(n, (uint16_t)(b1 | (b2 << 8)))); n->s.cpu.pc = (uint16_t)(pc + 3); break;
    case 0x0E: /* ASL abs */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); b2 = NES_FETCH(n, (uint16_t)(pc + 2)); NES_RMW(n, (uint16_t)(b1 | (b2 << 8)), nes_asl_v); n->s.cpu.pc = (uint16_t)(pc + 3); break;
    case 0x10: /* BPL rel */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); n->s.cpu.pc = nes_branch(n, !(NES_P & NES_N), (uint16_t)(pc + 2), (int8_t)b1); break;
    case 0x11: /* ORA indy */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); nes_ora(n, nes_read(n, nes_indy_r(n, b1))); n->s.cpu.pc = (uint16_t)(pc + 2); break;
    case 0x15: /* ORA zpx */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); nes_ora(n, nes_read(n, nes_zpx(n, b1))); n->s.cpu.pc = (uint16_t)(pc + 2); break;
    case 0x16: /* ASL zpx */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); NES_RMW(n, nes_zpx(n, b1), nes_asl_v); n->s.cpu.pc = (uint16_t)(pc + 2); break;
    case 0x18: /* CLC imp */ nes_implied(n, (uint16_t)(pc + 1)); NES_P &= (uint8_t)~NES_C; n->s.cpu.pc = (uint16_t)(pc + 1); break;
    case 0x19: /* ORA absy */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); b2 = NES_FETCH(n, (uint16_t)(pc + 2)); nes_ora(n, nes_read(n, nes_absy_r(n, (uint16_t)(b1 | (b2 << 8))))); n->s.cpu.pc = (uint16_t)(pc + 3); break;
    case 0x1D: /* ORA absx */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); b2 = NES_FETCH(n, (uint16_t)(pc + 2)); nes_ora(n, nes_read(n, nes_absx_r(n, (uint16_t)(b1 | (b2 << 8))))); n->s.cpu.pc = (uint16_t)(pc + 3); break;
    case 0x1E: /* ASL absx */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); b2 = NES_FETCH(n, (uint16_t)(pc + 2)); NES_RMW(n, nes_absx_w(n, (uint16_t)(b1 | (b2 << 8))), nes_asl_v); n->s.cpu.pc = (uint16_t)(pc + 3); break;
    case 0x20: /* JSR abs */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); { uint16_t ret = (uint16_t)(pc + 2); nes_read(n, ret); nes_push(n, (uint8_t)(ret >> 8)); nes_push(n, (uint8_t)ret); b2 = NES_FETCH(n, ret); } n->s.cpu.pc = (uint16_t)(b1 | (b2 << 8)); break;
    case 0x21: /* AND indx */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); nes_and(n, nes_read(n, nes_indx(n, b1))); n->s.cpu.pc = (uint16_t)(pc + 2); break;
    case 0x24: /* BIT zp */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); nes_bit(n, nes_read(n, b1)); n->s.cpu.pc = (uint16_t)(pc + 2); break;
    case 0x25: /* AND zp */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); nes_and(n, nes_read(n, b1)); n->s.cpu.pc = (uint16_t)(pc + 2); break;
    case 0x26: /* ROL zp */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); NES_RMW(n, b1, nes_rol_v); n->s.cpu.pc = (uint16_t)(pc + 2); break;
    case 0x28: /* PLP imp */ nes_plp(n, (uint16_t)(pc + 1)); n->s.cpu.pc = (uint16_t)(pc + 1); break;
    case 0x29: /* AND imm */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); nes_and(n, b1); n->s.cpu.pc = (uint16_t)(pc + 2); break;
    case 0x2A: /* ROL acc */ nes_implied(n, (uint16_t)(pc + 1)); NES_A = nes_rol_v(n, NES_A); n->s.cpu.pc = (uint16_t)(pc + 1); break;
    case 0x2C: /* BIT abs */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); b2 = NES_FETCH(n, (uint16_t)(pc + 2)); nes_bit(n, nes_read(n, (uint16_t)(b1 | (b2 << 8)))); n->s.cpu.pc = (uint16_t)(pc + 3); break;
    case 0x2D: /* AND abs */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); b2 = NES_FETCH(n, (uint16_t)(pc + 2)); nes_and(n, nes_read(n, (uint16_t)(b1 | (b2 << 8)))); n->s.cpu.pc = (uint16_t)(pc + 3); break;
    case 0x2E: /* ROL abs */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); b2 = NES_FETCH(n, (uint16_t)(pc + 2)); NES_RMW(n, (uint16_t)(b1 | (b2 << 8)), nes_rol_v); n->s.cpu.pc = (uint16_t)(pc + 3); break;
    case 0x30: /* BMI rel */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); n->s.cpu.pc = nes_branch(n, (NES_P & NES_N), (uint16_t)(pc + 2), (int8_t)b1); break;
    case 0x31: /* AND indy */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); nes_and(n, nes_read(n, nes_indy_r(n, b1))); n->s.cpu.pc = (uint16_t)(pc + 2); break;
    case 0x35: /* AND zpx */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); nes_and(n, nes_read(n, nes_zpx(n, b1))); n->s.cpu.pc = (uint16_t)(pc + 2); break;
    case 0x36: /* ROL zpx */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); NES_RMW(n, nes_zpx(n, b1), nes_rol_v); n->s.cpu.pc = (uint16_t)(pc + 2); break;
    case 0x38: /* SEC imp */ nes_implied(n, (uint16_t)(pc + 1)); NES_P |= NES_C; n->s.cpu.pc = (uint16_t)(pc + 1); break;
    case 0x39: /* AND absy */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); b2 = NES_FETCH(n, (uint16_t)(pc + 2)); nes_and(n, nes_read(n, nes_absy_r(n, (uint16_t)(b1 | (b2 << 8))))); n->s.cpu.pc = (uint16_t)(pc + 3); break;
    case 0x3D: /* AND absx */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); b2 = NES_FETCH(n, (uint16_t)(pc + 2)); nes_and(n, nes_read(n, nes_absx_r(n, (uint16_t)(b1 | (b2 << 8))))); n->s.cpu.pc = (uint16_t)(pc + 3); break;
    case 0x3E: /* ROL absx */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); b2 = NES_FETCH(n, (uint16_t)(pc + 2)); NES_RMW(n, nes_absx_w(n, (uint16_t)(b1 | (b2 << 8))), nes_rol_v); n->s.cpu.pc = (uint16_t)(pc + 3); break;
    case 0x40: /* RTI imp */ n->s.cpu.pc = nes_rti(n, (uint16_t)(pc + 1)); break;
    case 0x41: /* EOR indx */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); nes_eor(n, nes_read(n, nes_indx(n, b1))); n->s.cpu.pc = (uint16_t)(pc + 2); break;
    case 0x45: /* EOR zp */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); nes_eor(n, nes_read(n, b1)); n->s.cpu.pc = (uint16_t)(pc + 2); break;
    case 0x46: /* LSR zp */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); NES_RMW(n, b1, nes_lsr_v); n->s.cpu.pc = (uint16_t)(pc + 2); break;
    case 0x48: /* PHA imp */ nes_pha(n, (uint16_t)(pc + 1)); n->s.cpu.pc = (uint16_t)(pc + 1); break;
    case 0x49: /* EOR imm */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); nes_eor(n, b1); n->s.cpu.pc = (uint16_t)(pc + 2); break;
    case 0x4A: /* LSR acc */ nes_implied(n, (uint16_t)(pc + 1)); NES_A = nes_lsr_v(n, NES_A); n->s.cpu.pc = (uint16_t)(pc + 1); break;
    case 0x4C: /* JMP abs */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); b2 = NES_FETCH(n, (uint16_t)(pc + 2)); n->s.cpu.pc = (uint16_t)(b1 | (b2 << 8)); break;
    case 0x4D: /* EOR abs */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); b2 = NES_FETCH(n, (uint16_t)(pc + 2)); nes_eor(n, nes_read(n, (uint16_t)(b1 | (b2 << 8)))); n->s.cpu.pc = (uint16_t)(pc + 3); break;
    case 0x4E: /* LSR abs */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); b2 = NES_FETCH(n, (uint16_t)(pc + 2)); NES_RMW(n, (uint16_t)(b1 | (b2 << 8)), nes_lsr_v); n->s.cpu.pc = (uint16_t)(pc + 3); break;
    case 0x50: /* BVC rel */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); n->s.cpu.pc = nes_branch(n, !(NES_P & NES_V), (uint16_t)(pc + 2), (int8_t)b1); break;
    case 0x51: /* EOR indy */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); nes_eor(n, nes_read(n, nes_indy_r(n, b1))); n->s.cpu.pc = (uint16_t)(pc + 2); break;
    case 0x55: /* EOR zpx */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); nes_eor(n, nes_read(n, nes_zpx(n, b1))); n->s.cpu.pc = (uint16_t)(pc + 2); break;
    case 0x56: /* LSR zpx */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); NES_RMW(n, nes_zpx(n, b1), nes_lsr_v); n->s.cpu.pc = (uint16_t)(pc + 2); break;
    case 0x58: /* CLI imp */ nes_implied(n, (uint16_t)(pc + 1)); NES_P &= (uint8_t)~NES_I; n->s.cpu.pc = (uint16_t)(pc + 1); break;
    case 0x59: /* EOR absy */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); b2 = NES_FETCH(n, (uint16_t)(pc + 2)); nes_eor(n, nes_read(n, nes_absy_r(n, (uint16_t)(b1 | (b2 << 8))))); n->s.cpu.pc = (uint16_t)(pc + 3); break;
    case 0x5D: /* EOR absx */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); b2 = NES_FETCH(n, (uint16_t)(pc + 2)); nes_eor(n, nes_read(n, nes_absx_r(n, (uint16_t)(b1 | (b2 << 8))))); n->s.cpu.pc = (uint16_t)(pc + 3); break;
    case 0x5E: /* LSR absx */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); b2 = NES_FETCH(n, (uint16_t)(pc + 2)); NES_RMW(n, nes_absx_w(n, (uint16_t)(b1 | (b2 << 8))), nes_lsr_v); n->s.cpu.pc = (uint16_t)(pc + 3); break;
    case 0x60: /* RTS imp */ n->s.cpu.pc = nes_rts(n, (uint16_t)(pc + 1)); break;
    case 0x61: /* ADC indx */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); nes_adc(n, nes_read(n, nes_indx(n, b1))); n->s.cpu.pc = (uint16_t)(pc + 2); break;
    case 0x65: /* ADC zp */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); nes_adc(n, nes_read(n, b1)); n->s.cpu.pc = (uint16_t)(pc + 2); break;
    case 0x66: /* ROR zp */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); NES_RMW(n, b1, nes_ror_v); n->s.cpu.pc = (uint16_t)(pc + 2); break;
    case 0x68: /* PLA imp */ nes_pla(n, (uint16_t)(pc + 1)); n->s.cpu.pc = (uint16_t)(pc + 1); break;
    case 0x69: /* ADC imm */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); nes_adc(n, b1); n->s.cpu.pc = (uint16_t)(pc + 2); break;
    case 0x6A: /* ROR acc */ nes_implied(n, (uint16_t)(pc + 1)); NES_A = nes_ror_v(n, NES_A); n->s.cpu.pc = (uint16_t)(pc + 1); break;
    case 0x6C: /* JMP ind */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); b2 = NES_FETCH(n, (uint16_t)(pc + 2)); n->s.cpu.pc = nes_ind(n, (uint16_t)(b1 | (b2 << 8))); break;
    case 0x6D: /* ADC abs */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); b2 = NES_FETCH(n, (uint16_t)(pc + 2)); nes_adc(n, nes_read(n, (uint16_t)(b1 | (b2 << 8)))); n->s.cpu.pc = (uint16_t)(pc + 3); break;
    case 0x6E: /* ROR abs */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); b2 = NES_FETCH(n, (uint16_t)(pc + 2)); NES_RMW(n, (uint16_t)(b1 | (b2 << 8)), nes_ror_v); n->s.cpu.pc = (uint16_t)(pc + 3); break;
    case 0x70: /* BVS rel */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); n->s.cpu.pc = nes_branch(n, (NES_P & NES_V), (uint16_t)(pc + 2), (int8_t)b1); break;
    case 0x71: /* ADC indy */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); nes_adc(n, nes_read(n, nes_indy_r(n, b1))); n->s.cpu.pc = (uint16_t)(pc + 2); break;
    case 0x75: /* ADC zpx */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); nes_adc(n, nes_read(n, nes_zpx(n, b1))); n->s.cpu.pc = (uint16_t)(pc + 2); break;
    case 0x76: /* ROR zpx */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); NES_RMW(n, nes_zpx(n, b1), nes_ror_v); n->s.cpu.pc = (uint16_t)(pc + 2); break;
    case 0x78: /* SEI imp */ nes_implied(n, (uint16_t)(pc + 1)); NES_P |= NES_I; n->s.cpu.pc = (uint16_t)(pc + 1); break;
    case 0x79: /* ADC absy */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); b2 = NES_FETCH(n, (uint16_t)(pc + 2)); nes_adc(n, nes_read(n, nes_absy_r(n, (uint16_t)(b1 | (b2 << 8))))); n->s.cpu.pc = (uint16_t)(pc + 3); break;
    case 0x7D: /* ADC absx */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); b2 = NES_FETCH(n, (uint16_t)(pc + 2)); nes_adc(n, nes_read(n, nes_absx_r(n, (uint16_t)(b1 | (b2 << 8))))); n->s.cpu.pc = (uint16_t)(pc + 3); break;
    case 0x7E: /* ROR absx */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); b2 = NES_FETCH(n, (uint16_t)(pc + 2)); NES_RMW(n, nes_absx_w(n, (uint16_t)(b1 | (b2 << 8))), nes_ror_v); n->s.cpu.pc = (uint16_t)(pc + 3); break;
    case 0x81: /* STA indx */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); nes_write(n, nes_indx(n, b1), NES_A); n->s.cpu.pc = (uint16_t)(pc + 2); break;
    case 0x84: /* STY zp */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); nes_write(n, b1, NES_Y); n->s.cpu.pc = (uint16_t)(pc + 2); break;
    case 0x85: /* STA zp */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); nes_write(n, b1, NES_A); n->s.cpu.pc = (uint16_t)(pc + 2); break;
    case 0x86: /* STX zp */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); nes_write(n, b1, NES_X); n->s.cpu.pc = (uint16_t)(pc + 2); break;
    case 0x88: /* DEY imp */ nes_implied(n, (uint16_t)(pc + 1)); nes_ldy(n, (uint8_t)(NES_Y - 1)); n->s.cpu.pc = (uint16_t)(pc + 1); break;
    case 0x8A: /* TXA imp */ nes_implied(n, (uint16_t)(pc + 1)); nes_lda(n, NES_X); n->s.cpu.pc = (uint16_t)(pc + 1); break;
    case 0x8C: /* STY abs */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); b2 = NES_FETCH(n, (uint16_t)(pc + 2)); nes_write(n, (uint16_t)(b1 | (b2 << 8)), NES_Y); n->s.cpu.pc = (uint16_t)(pc + 3); break;
    case 0x8D: /* STA abs */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); b2 = NES_FETCH(n, (uint16_t)(pc + 2)); nes_write(n, (uint16_t)(b1 | (b2 << 8)), NES_A); n->s.cpu.pc = (uint16_t)(pc + 3); break;
    case 0x8E: /* STX abs */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); b2 = NES_FETCH(n, (uint16_t)(pc + 2)); nes_write(n, (uint16_t)(b1 | (b2 << 8)), NES_X); n->s.cpu.pc = (uint16_t)(pc + 3); break;
    case 0x90: /* BCC rel */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); n->s.cpu.pc = nes_branch(n, !(NES_P & NES_C), (uint16_t)(pc + 2), (int8_t)b1); break;
    case 0x91: /* STA indy */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); nes_write(n, nes_indy_w(n, b1), NES_A); n->s.cpu.pc = (uint16_t)(pc + 2); break;
    case 0x94: /* STY zpx */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); nes_write(n, nes_zpx(n, b1), NES_Y); n->s.cpu.pc = (uint16_t)(pc + 2); break;
    case 0x95: /* STA zpx */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); nes_write(n, nes_zpx(n, b1), NES_A); n->s.cpu.pc = (uint16_t)(pc + 2); break;
    case 0x96: /* STX zpy */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); nes_write(n, nes_zpy(n, b1), NES_X); n->s.cpu.pc = (uint16_t)(pc + 2); break;
    case 0x98: /* TYA imp */ nes_implied(n, (uint16_t)(pc + 1)); nes_lda(n, NES_Y); n->s.cpu.pc = (uint16_t)(pc + 1); break;
    case 0x99: /* STA absy */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); b2 = NES_FETCH(n, (uint16_t)(pc + 2)); nes_write(n, nes_absy_w(n, (uint16_t)(b1 | (b2 << 8))), NES_A); n->s.cpu.pc = (uint16_t)(pc + 3); break;
    case 0x9A: /* TXS imp */ nes_implied(n, (uint16_t)(pc + 1)); NES_SP = NES_X; n->s.cpu.pc = (uint16_t)(pc + 1); break;
    case 0x9D: /* STA absx */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); b2 = NES_FETCH(n, (uint16_t)(pc + 2)); nes_write(n, nes_absx_w(n, (uint16_t)(b1 | (b2 << 8))), NES_A); n->s.cpu.pc = (uint16_t)(pc + 3); break;
    case 0xA0: /* LDY imm */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); nes_ldy(n, b1); n->s.cpu.pc = (uint16_t)(pc + 2); break;
    case 0xA1: /* LDA indx */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); nes_lda(n, nes_read(n, nes_indx(n, b1))); n->s.cpu.pc = (uint16_t)(pc + 2); break;
    case 0xA2: /* LDX imm */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); nes_ldx(n, b1); n->s.cpu.pc = (uint16_t)(pc + 2); break;
    case 0xA4: /* LDY zp */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); nes_ldy(n, nes_read(n, b1)); n->s.cpu.pc = (uint16_t)(pc + 2); break;
    case 0xA5: /* LDA zp */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); nes_lda(n, nes_read(n, b1)); n->s.cpu.pc = (uint16_t)(pc + 2); break;
    case 0xA6: /* LDX zp */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); nes_ldx(n, nes_read(n, b1)); n->s.cpu.pc = (uint16_t)(pc + 2); break;
    case 0xA8: /* TAY imp */ nes_implied(n, (uint16_t)(pc + 1)); nes_ldy(n, NES_A); n->s.cpu.pc = (uint16_t)(pc + 1); break;
    case 0xA9: /* LDA imm */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); nes_lda(n, b1); n->s.cpu.pc = (uint16_t)(pc + 2); break;
    case 0xAA: /* TAX imp */ nes_implied(n, (uint16_t)(pc + 1)); nes_ldx(n, NES_A); n->s.cpu.pc = (uint16_t)(pc + 1); break;
    case 0xAC: /* LDY abs */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); b2 = NES_FETCH(n, (uint16_t)(pc + 2)); nes_ldy(n, nes_read(n, (uint16_t)(b1 | (b2 << 8)))); n->s.cpu.pc = (uint16_t)(pc + 3); break;
    case 0xAD: /* LDA abs */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); b2 = NES_FETCH(n, (uint16_t)(pc + 2)); nes_lda(n, nes_read(n, (uint16_t)(b1 | (b2 << 8)))); n->s.cpu.pc = (uint16_t)(pc + 3); break;
    case 0xAE: /* LDX abs */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); b2 = NES_FETCH(n, (uint16_t)(pc + 2)); nes_ldx(n, nes_read(n, (uint16_t)(b1 | (b2 << 8)))); n->s.cpu.pc = (uint16_t)(pc + 3); break;
    case 0xB0: /* BCS rel */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); n->s.cpu.pc = nes_branch(n, (NES_P & NES_C), (uint16_t)(pc + 2), (int8_t)b1); break;
    case 0xB1: /* LDA indy */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); nes_lda(n, nes_read(n, nes_indy_r(n, b1))); n->s.cpu.pc = (uint16_t)(pc + 2); break;
    case 0xB4: /* LDY zpx */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); nes_ldy(n, nes_read(n, nes_zpx(n, b1))); n->s.cpu.pc = (uint16_t)(pc + 2); break;
    case 0xB5: /* LDA zpx */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); nes_lda(n, nes_read(n, nes_zpx(n, b1))); n->s.cpu.pc = (uint16_t)(pc + 2); break;
    case 0xB6: /* LDX zpy */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); nes_ldx(n, nes_read(n, nes_zpy(n, b1))); n->s.cpu.pc = (uint16_t)(pc + 2); break;
    case 0xB8: /* CLV imp */ nes_implied(n, (uint16_t)(pc + 1)); NES_P &= (uint8_t)~NES_V; n->s.cpu.pc = (uint16_t)(pc + 1); break;
    case 0xB9: /* LDA absy */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); b2 = NES_FETCH(n, (uint16_t)(pc + 2)); nes_lda(n, nes_read(n, nes_absy_r(n, (uint16_t)(b1 | (b2 << 8))))); n->s.cpu.pc = (uint16_t)(pc + 3); break;
    case 0xBA: /* TSX imp */ nes_implied(n, (uint16_t)(pc + 1)); nes_ldx(n, NES_SP); n->s.cpu.pc = (uint16_t)(pc + 1); break;
    case 0xBC: /* LDY absx */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); b2 = NES_FETCH(n, (uint16_t)(pc + 2)); nes_ldy(n, nes_read(n, nes_absx_r(n, (uint16_t)(b1 | (b2 << 8))))); n->s.cpu.pc = (uint16_t)(pc + 3); break;
    case 0xBD: /* LDA absx */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); b2 = NES_FETCH(n, (uint16_t)(pc + 2)); nes_lda(n, nes_read(n, nes_absx_r(n, (uint16_t)(b1 | (b2 << 8))))); n->s.cpu.pc = (uint16_t)(pc + 3); break;
    case 0xBE: /* LDX absy */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); b2 = NES_FETCH(n, (uint16_t)(pc + 2)); nes_ldx(n, nes_read(n, nes_absy_r(n, (uint16_t)(b1 | (b2 << 8))))); n->s.cpu.pc = (uint16_t)(pc + 3); break;
    case 0xC0: /* CPY imm */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); nes_cmp(n, NES_Y, b1); n->s.cpu.pc = (uint16_t)(pc + 2); break;
    case 0xC1: /* CMP indx */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); nes_cmp(n, NES_A, nes_read(n, nes_indx(n, b1))); n->s.cpu.pc = (uint16_t)(pc + 2); break;
    case 0xC4: /* CPY zp */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); nes_cmp(n, NES_Y, nes_read(n, b1)); n->s.cpu.pc = (uint16_t)(pc + 2); break;
    case 0xC5: /* CMP zp */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); nes_cmp(n, NES_A, nes_read(n, b1)); n->s.cpu.pc = (uint16_t)(pc + 2); break;
    case 0xC6: /* DEC zp */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); NES_RMW(n, b1, nes_dec_v); n->s.cpu.pc = (uint16_t)(pc + 2); break;
    case 0xC8: /* INY imp */ nes_implied(n, (uint16_t)(pc + 1)); nes_ldy(n, (uint8_t)(NES_Y + 1)); n->s.cpu.pc = (uint16_t)(pc + 1); break;
    case 0xC9: /* CMP imm */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); nes_cmp(n, NES_A, b1); n->s.cpu.pc = (uint16_t)(pc + 2); break;
    case 0xCA: /* DEX imp */ nes_implied(n, (uint16_t)(pc + 1)); nes_ldx(n, (uint8_t)(NES_X - 1)); n->s.cpu.pc = (uint16_t)(pc + 1); break;
    case 0xCC: /* CPY abs */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); b2 = NES_FETCH(n, (uint16_t)(pc + 2)); nes_cmp(n, NES_Y, nes_read(n, (uint16_t)(b1 | (b2 << 8)))); n->s.cpu.pc = (uint16_t)(pc + 3); break;
    case 0xCD: /* CMP abs */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); b2 = NES_FETCH(n, (uint16_t)(pc + 2)); nes_cmp(n, NES_A, nes_read(n, (uint16_t)(b1 | (b2 << 8)))); n->s.cpu.pc = (uint16_t)(pc + 3); break;
    case 0xCE: /* DEC abs */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); b2 = NES_FETCH(n, (uint16_t)(pc + 2)); NES_RMW(n, (uint16_t)(b1 | (b2 << 8)), nes_dec_v); n->s.cpu.pc = (uint16_t)(pc + 3); break;
    case 0xD0: /* BNE rel */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); n->s.cpu.pc = nes_branch(n, !(NES_P & NES_Z), (uint16_t)(pc + 2), (int8_t)b1); break;
    case 0xD1: /* CMP indy */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); nes_cmp(n, NES_A, nes_read(n, nes_indy_r(n, b1))); n->s.cpu.pc = (uint16_t)(pc + 2); break;
    case 0xD5: /* CMP zpx */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); nes_cmp(n, NES_A, nes_read(n, nes_zpx(n, b1))); n->s.cpu.pc = (uint16_t)(pc + 2); break;
    case 0xD6: /* DEC zpx */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); NES_RMW(n, nes_zpx(n, b1), nes_dec_v); n->s.cpu.pc = (uint16_t)(pc + 2); break;
    case 0xD8: /* CLD imp */ nes_implied(n, (uint16_t)(pc + 1)); NES_P &= (uint8_t)~NES_D; n->s.cpu.pc = (uint16_t)(pc + 1); break;
    case 0xD9: /* CMP absy */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); b2 = NES_FETCH(n, (uint16_t)(pc + 2)); nes_cmp(n, NES_A, nes_read(n, nes_absy_r(n, (uint16_t)(b1 | (b2 << 8))))); n->s.cpu.pc = (uint16_t)(pc + 3); break;
    case 0xDD: /* CMP absx */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); b2 = NES_FETCH(n, (uint16_t)(pc + 2)); nes_cmp(n, NES_A, nes_read(n, nes_absx_r(n, (uint16_t)(b1 | (b2 << 8))))); n->s.cpu.pc = (uint16_t)(pc + 3); break;
    case 0xDE: /* DEC absx */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); b2 = NES_FETCH(n, (uint16_t)(pc + 2)); NES_RMW(n, nes_absx_w(n, (uint16_t)(b1 | (b2 << 8))), nes_dec_v); n->s.cpu.pc = (uint16_t)(pc + 3); break;
    case 0xE0: /* CPX imm */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); nes_cmp(n, NES_X, b1); n->s.cpu.pc = (uint16_t)(pc + 2); break;
    case 0xE1: /* SBC indx */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); nes_sbc(n, nes_read(n, nes_indx(n, b1))); n->s.cpu.pc = (uint16_t)(pc + 2); break;
    case 0xE4: /* CPX zp */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); nes_cmp(n, NES_X, nes_read(n, b1)); n->s.cpu.pc = (uint16_t)(pc + 2); break;
    case 0xE5: /* SBC zp */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); nes_sbc(n, nes_read(n, b1)); n->s.cpu.pc = (uint16_t)(pc + 2); break;
    case 0xE6: /* INC zp */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); NES_RMW(n, b1, nes_inc_v); n->s.cpu.pc = (uint16_t)(pc + 2); break;
    case 0xE8: /* INX imp */ nes_implied(n, (uint16_t)(pc + 1)); nes_ldx(n, (uint8_t)(NES_X + 1)); n->s.cpu.pc = (uint16_t)(pc + 1); break;
    case 0xE9: /* SBC imm */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); nes_sbc(n, b1); n->s.cpu.pc = (uint16_t)(pc + 2); break;
    case 0xEA: /* NOP imp */ nes_implied(n, (uint16_t)(pc + 1));  n->s.cpu.pc = (uint16_t)(pc + 1); break;
    case 0xEC: /* CPX abs */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); b2 = NES_FETCH(n, (uint16_t)(pc + 2)); nes_cmp(n, NES_X, nes_read(n, (uint16_t)(b1 | (b2 << 8)))); n->s.cpu.pc = (uint16_t)(pc + 3); break;
    case 0xED: /* SBC abs */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); b2 = NES_FETCH(n, (uint16_t)(pc + 2)); nes_sbc(n, nes_read(n, (uint16_t)(b1 | (b2 << 8)))); n->s.cpu.pc = (uint16_t)(pc + 3); break;
    case 0xEE: /* INC abs */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); b2 = NES_FETCH(n, (uint16_t)(pc + 2)); NES_RMW(n, (uint16_t)(b1 | (b2 << 8)), nes_inc_v); n->s.cpu.pc = (uint16_t)(pc + 3); break;
    case 0xF0: /* BEQ rel */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); n->s.cpu.pc = nes_branch(n, (NES_P & NES_Z), (uint16_t)(pc + 2), (int8_t)b1); break;
    case 0xF1: /* SBC indy */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); nes_sbc(n, nes_read(n, nes_indy_r(n, b1))); n->s.cpu.pc = (uint16_t)(pc + 2); break;
    case 0xF5: /* SBC zpx */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); nes_sbc(n, nes_read(n, nes_zpx(n, b1))); n->s.cpu.pc = (uint16_t)(pc + 2); break;
    case 0xF6: /* INC zpx */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); NES_RMW(n, nes_zpx(n, b1), nes_inc_v); n->s.cpu.pc = (uint16_t)(pc + 2); break;
    case 0xF8: /* SED imp */ nes_implied(n, (uint16_t)(pc + 1)); NES_P |= NES_D; n->s.cpu.pc = (uint16_t)(pc + 1); break;
    case 0xF9: /* SBC absy */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); b2 = NES_FETCH(n, (uint16_t)(pc + 2)); nes_sbc(n, nes_read(n, nes_absy_r(n, (uint16_t)(b1 | (b2 << 8))))); n->s.cpu.pc = (uint16_t)(pc + 3); break;
    case 0xFD: /* SBC absx */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); b2 = NES_FETCH(n, (uint16_t)(pc + 2)); nes_sbc(n, nes_read(n, nes_absx_r(n, (uint16_t)(b1 | (b2 << 8))))); n->s.cpu.pc = (uint16_t)(pc + 3); break;
    case 0xFE: /* INC absx */ b1 = NES_FETCH(n, (uint16_t)(pc + 1)); b2 = NES_FETCH(n, (uint16_t)(pc + 2)); NES_RMW(n, nes_absx_w(n, (uint16_t)(b1 | (b2 << 8))), nes_inc_v); n->s.cpu.pc = (uint16_t)(pc + 3); break;
    default:
        return false;
    }
    (void)b1;
    (void)b2;
    if (nes_irq_pending(n)) nes_interrupt(n);
    return true;
}

#endif
