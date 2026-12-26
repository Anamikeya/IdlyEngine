-- Things added to the engine's and Lua's tables, in each way there is, and used.
function Vec3.lerp(a, b, t) return a + (b - a) * t end
Vec3.up = function() return Vec3(0, 1, 0) end
function Entity:is_near(other, distance) return (self.world_position - other.world_position):length() < distance end
Quat["identity"] = function() return Quat() end
function math.clamp(x, low, high) return math.max(low, math.min(x, high)) end
string.trim = function(s) return (s:gsub("^%s+", ""):gsub("%s+$", "")) end
function table.contains(list, wanted)
  for _, value in ipairs(list) do
    if value == wanted then return true end
  end
  return false
end
local game = engine.game
function game.double(points) game.add_score(points * 2) end
engine.extra = { level = 1 }
local tables = { engine.horde, engine.camera }
for _, t in ipairs(tables) do t.seen = true end
rawset(engine.character, "hop", engine.character.jump)
for _, name in ipairs({ "one", "two" }) do log[name] = function() return name end end

local Additions = {}

function Additions:start()
  self.half = Vec3(0, 0, 0):lerp(Vec3(2, 2, 2), 0.5)
  self.up = Vec3.up().y + Quat.identity().w
  self.near = self.entity:is_near(engine.find("Other"), 5)
  self.clamped = math.clamp(5, 0, 3)
  self.trimmed = ("  a "):trim() .. string.trim(" b ")
  self.contains = table.contains({ 1, 2 }, 2)
  engine.game.double(3)
  self.level = engine.extra.level
  self.seen = engine.horde.seen and engine.camera.seen
  engine.character.hop(self.entity)
  self.logged = log.one() .. log.two()
end

return Additions
