-- snes_oracle.lua - the Mesen2 side of tools/snes_oracle.c (run by Mesen --testrunner; never shipped).
-- tools/snes_oracle.c prepends: INPUT (3 hex digits per frame: the 12 SNES pad bits
-- "BYSTUDLR AXLR", bit 0 = B .. bit 11 = R), FRAMES, and optionally DUMP_VRAM.
-- Mesen's Lua has no io, so every frame goes to stdout as one record:
--   F <n> <w> <h> <first line>  record n; the picture is w x h; <first line> = first SNES scanline
--                               in it (Mesen's 239-line buffer starts at line 0, a 224-line one at 1)
--   R <262144 hex>              WRAM $7E0000-$7FFFFF
--   P <6 hex per pixel>         the picture, RGB
--   D <256 hex>                 S-DSP registers $00-$7F
--   G <512 hex>                 CGRAM (256 x 15-bit little-endian)
--   O <576 hex>                 OAM 256 bytes + high OAM 32 bytes
--   V <65536 hex>               VRAM $0000-$7FFF (only when DUMP_VRAM is true)
--   C <a> <x> <y> <ps> <pc> <k> <d> <dbr> <cycles>  65816 registers at the end of the frame
--   W <frame> <port> <value>    a CPU write to APU port $2140-$2143 (frame = record it belongs to)
--   E
local hex = {}
for v = 0, 255 do hex[v] = string.format("%02x", v) end
local record = 0

local function pad(bits)
  return { b = (bits & 0x001) ~= 0, y = (bits & 0x002) ~= 0, select = (bits & 0x004) ~= 0,
           start = (bits & 0x008) ~= 0, up = (bits & 0x010) ~= 0, down = (bits & 0x020) ~= 0,
           left = (bits & 0x040) ~= 0, right = (bits & 0x080) ~= 0, a = (bits & 0x100) ~= 0,
           x = (bits & 0x200) ~= 0, l = (bits & 0x400) ~= 0, r = (bits & 0x800) ~= 0 }
end

emu.addEventCallback(function()
  local i = record * 3
  emu.setInput(pad(tonumber(INPUT:sub(i + 1, i + 3), 16) or 0), 0, 0)
end, emu.eventType.inputPolled)

-- SNES bus addresses reach Lua as $7E0000-$7EFFFF for banks $00-$3F/$80-$BF.
emu.addMemoryCallback(function(addr, value)
  print(string.format("W %d %d %d", record, addr & 3, value))
end, emu.callbackType.write, 0x7E2140, 0x7E2143)

-- Every CPU write in the SNES address space, with the CPU state at the write.
-- This is the memory/instruction trace the oracle compares against the
-- port's g_cpu_trace_ring (PC/address/value/registers), not image diffs.
emu.addMemoryCallback(function(addr, value)
  local s = emu.getState()
  print(string.format("X %d %05x %02x %05x %02x %02x %02x %02x %02x",
    record, addr, value, s["cpu.pc"], s["cpu.a"], s["cpu.x"], s["cpu.y"],
    s["cpu.ps"], s["cpu.dbr"]))
end, emu.callbackType.write, 0x000000, 0x7EFFFF)

emu.addEventCallback(function()
  local buf = emu.getScreenBuffer()
  local size = emu.getScreenSize()
  print(string.format("F %d %d %d %d", record, size.width, size.height, size.height >= 239 and 0 or 1))
  local ram = {}
  for a = 0, 0x1FFFF do ram[a + 1] = hex[emu.read(a, emu.memType.snesWorkRam)] end
  print("R " .. table.concat(ram))
  local px = {}
  for k = 1, #buf do
    local p = buf[k]
    px[k] = hex[(p >> 16) & 0xFF] .. hex[(p >> 8) & 0xFF] .. hex[p & 0xFF]
  end
  print("P " .. table.concat(px))
  local dsp = {}
  for i = 0, 127 do dsp[i + 1] = hex[emu.read(i, emu.memType.spcDspRegisters)] end
  print("D " .. table.concat(dsp))
  local cg = {}
  for i = 0, 511 do cg[i + 1] = hex[emu.read(i, emu.memType.snesCgRam)] end
  print("G " .. table.concat(cg))
  local oam = {}
  for i = 0, 287 do oam[i + 1] = hex[emu.read(i, emu.memType.snesSpriteRam)] end
  print("O " .. table.concat(oam))
  local pregs = {}
  for i = 0, 63 do pregs[i + 1] = hex[emu.read(0x2100 + i, emu.memType.snesRegister)] end
  print("U " .. table.concat(pregs))
  if DUMP_VRAM then
    local v = {}
    for i = 0, 0x7FFF do v[i + 1] = hex[emu.read(i, emu.memType.snesVideoRam)] end
    print("V " .. table.concat(v))
  end
  local s = emu.getState()
  print(string.format("C %d %d %d %d %d %d %d %d %d", s["cpu.a"], s["cpu.x"], s["cpu.y"], s["cpu.ps"],
        s["cpu.pc"], s["cpu.k"], s["cpu.d"], s["cpu.dbr"], s["cpu.cycleCount"]))
  print("E")
  record = record + 1
  if record >= FRAMES then emu.stop(0) end
end, emu.eventType.endFrame)