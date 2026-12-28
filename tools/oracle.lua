-- oracle.lua - the Mesen2 side of tools/oracle.c (run by Mesen --testrunner; never shipped).
-- tools/oracle.c prepends: INPUT (4 hex digits per frame: player 1, player 2, "RLDUTSBA" bits)
-- and FRAMES. Mesen's Lua has no io, so every frame goes to stdout:
--   F <n>            record n: the state at the n-th end of frame (scanline 240)
--   R <4096 hex>     CPU RAM $0000-$07FF
--   P <122880 chars> 256x240 pixels, 2 chars each (alphabet in tools/oracle.h): NES colour + emphasis << 6
--                    (tools/oracle.c sets Mesen's palette so colour n is the RGB value n)
--   W <cycle> <addr> <value>  each sound register write since the previous record; cycle = CPU cycles after the NMI
--   A <15 ints>      length, volume, linear for pulse 1, pulse 2, triangle, noise, DMC
--   N                the NMI handler had not returned yet (its RTI pulls the PC from the stack slot 3 above
--                    where the NMI pushed): the record caught the game's frame code half done (a lag frame)
--   H <nmi> <end>    timing (tools/oracle.c ignores it): the NMI's CPU cycle since power on and the cycle after it
--                    at which its handler returned (RTI pulled the PC)
--   C <cycle>        timing: the CPU cycle since power on at this end of frame
--   E
local B64 = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/"
local enc = {}
for v = 0, 4095 do
  local hi, lo = v // 64 + 1, v % 64 + 1
  enc[v] = B64:sub(hi, hi) .. B64:sub(lo, lo)
end
local hex = {}
for v = 0, 255 do hex[v] = string.format("%02x", v) end

local record = 0
local nmi_cycle = 0
local writes = {}

local function cycles() return emu.getState()["cpu.cycleCount"] end

local function pad(bits)
  return { right = (bits & 0x80) ~= 0, left = (bits & 0x40) ~= 0, down = (bits & 0x20) ~= 0, up = (bits & 0x10) ~= 0,
           start = (bits & 0x08) ~= 0, select = (bits & 0x04) ~= 0, b = (bits & 0x02) ~= 0, a = (bits & 0x01) ~= 0 }
end

local function envelope(e)
  if e["constantVolume"] then return e["volume"] end
  return e["counter"]
end

local nmi_sp, in_nmi = 0, false

emu.addEventCallback(function()
  nmi_cycle = cycles()
  nmi_sp = emu.getState()["cpu.sp"]
  in_nmi = true
end, emu.eventType.nmi)

emu.addMemoryCallback(function(addr)
  if in_nmi and addr == 0x100 + ((nmi_sp + 3) & 0xFF) then
    in_nmi = false
    writes[#writes + 1] = "H " .. nmi_cycle .. " " .. (cycles() - nmi_cycle)
  end
end, emu.callbackType.read, 0x100, 0x1FF)

emu.addEventCallback(function()
  local i = record * 4
  local p1 = tonumber(INPUT:sub(i + 1, i + 2), 16) or 0
  local p2 = tonumber(INPUT:sub(i + 3, i + 4), 16) or 0
  if p2 ~= 0 then emu.setInput(pad(p2), 1, 0) end  -- player 2 only when pressed: an idle port 2 call reaches port 1
  emu.setInput(pad(p1), 0, 0)
end, emu.eventType.inputPolled)

emu.addMemoryCallback(function(addr, value)
  writes[#writes + 1] = "W " .. (cycles() - nmi_cycle) .. " " .. addr .. " " .. value
end, emu.callbackType.write, 0x4000, 0x4017)

emu.addMemoryCallback(function(addr, value)
  writes[#writes + 1] = "W " .. (cycles() - nmi_cycle) .. " " .. addr .. " " .. value
end, emu.callbackType.write, 0x2000, 0x2007)

emu.addMemoryCallback(function(addr, value)
  if addr == 0x4016 or addr == 0x4017 then
    writes[#writes + 1] = "K " .. (cycles() - nmi_cycle) .. " " .. addr .. " " .. value
  end
end, emu.callbackType.read, 0x4016, 0x4017)

emu.addEventCallback(function()
  print("F " .. record)
  local ram = {}
  for a = 0, 0x7FF do ram[a + 1] = hex[emu.read(a, emu.memType.nesInternalRam)] end
  print("R " .. table.concat(ram))
  local buf = emu.getScreenBuffer()
  local px = {}
  for k = 1, #buf do px[k] = enc[buf[k] & 0xFFF] end
  print("P " .. table.concat(px))
  local ppal = {}
  for i = 0, 31 do ppal[i + 1] = hex[emu.read(i, emu.memType.nesPaletteRam)] end
  print("Q " .. table.concat(ppal))
  local cir = {}
  for i = 0, 0x7FF do cir[i + 1] = hex[emu.read(i, emu.memType.nesNametableRam)] end
  print("T " .. table.concat(cir))
  local oam = {}
  for i = 0, 255 do oam[i + 1] = hex[emu.read(i, emu.memType.nesSpriteRam)] end
  print("O " .. table.concat(oam))
  for k = 1, #writes do print(writes[k]) end
  writes = {}
  local s = emu.getState()
  local function ch(prefix)
    return { s[prefix .. ".envelope.lengthCounter.counter"], envelope({ constantVolume = s[prefix .. ".envelope.constantVolume"],
             volume = s[prefix .. ".envelope.volume"], counter = s[prefix .. ".envelope.counter"] }), 0 }
  end
  local q1, q2, nz = ch("apu.square1"), ch("apu.square2"), ch("apu.noise")
  print(string.format("A %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d",
    q1[1], q1[2], q1[3], q2[1], q2[2], q2[3],
    s["apu.triangle.lengthCounter.counter"], 0, s["apu.triangle.linearCounter"],
    nz[1], nz[2], nz[3], s["apu.dmc.bytesRemaining"], s["apu.dmc.outputLevel"], 0))
  print("C " .. s["cpu.cycleCount"])
  local a = s["cpu.a"] or 0
  local x = s["cpu.x"] or 0
  local y = s["cpu.y"] or 0
  local ps = s["cpu.ps"] or 0
  local pc = s["cpu.pc"] or 0
  local sp = s["cpu.sp"] or 0
  local cyc = s["cpu.cycleCount"] or 0
  print(string.format("S %d %d %d %d %d %d %d", a, x, y, ps, pc, sp, cyc))
  if in_nmi then print("N") end
  print("E")
  record = record + 1
  if record >= FRAMES then emu.stop(0) end
end, emu.eventType.endFrame)
