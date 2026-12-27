-- The rarer forms of the language: goto, integers and bits, attributes, long strings, methods of literals.
local Forms = { properties = { mask = 6 }; "an item", [10] = "ten", }

local limit <const> = 3
local long = [==[
engine.gmae.win() -- text, not code ]] ]=]
]==]
--[[ engine.gmae.win() ]]
--[=[ local x = undefined ]=]

local function closing(log_to)
  return setmetatable({}, { __close = function() log_to[#log_to + 1] = "closed" end })
end

function Forms:start()
  local closed = {}
  do
    local guard <close> = closing(closed)
    local other <close> = nil
  end
  self.closed = #closed
  local odd = 0
  for i = 1, 10 do
    if i % 2 == 0 then goto continue end
    odd = odd + i
    ::continue::
  end
  for i = 10, 1, -3 do odd = odd - i end
  for x = 0, 1, 0.25 do odd = odd + x end
  self.odd = odd
  local mask = self.mask // 1 | 1
  self.bits = (mask & 0xFF) ~ (1 << 4) >> 1 | ~0 & 3
  self.whole = 7 // 2 + 7 % 4 - (-7 // 2)
  engine.game.add_score(7 // 2 + (1 << 3) - #"abc" + limit)
  engine.game.give_ammo(math.floor(10 / 4))
  engine.game.give_ammo(math.tointeger(5.0))
  engine.game.give_ammo(10 // 1 | 0)
  engine.horde.spawn(self.entity, 0x10)
  self.float = 2^10 + 1e3 + 0x1p4 + .5 + 3.
  self.text = ("x"):rep(3) .. ('%d'):format(5) .. #long .. [[ long ]] .. "\u{48}\x41\z
    \065"
  self.first = ("abc"):sub(1, 1):upper():byte()
  local i = 0
  repeat
    local done = i >= limit
    i = i + 1
  until done
  while true do
    if i > 5 then break end
    i = i + 1
  end
  local a, b = 1, 2
  a, b = b, a
  local t = { f = { g = { 1, 2, 3 } }, [1] = "one", ["key with spaces"] = true, n = nil }
  t.f.g[#t.f.g + 1], t["other"] = a, b
  self.count = #t.f.g + t.other;
  (function() self.called = true end)()
  self.negative = -self.mask
  self.not_nil = not not self.called
  self.min = math.mininteger < math.maxinteger and -math.huge < math.pi
  if a then elseif b then else end
end

return Forms
