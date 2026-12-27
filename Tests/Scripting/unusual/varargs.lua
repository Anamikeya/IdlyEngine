-- Functions of any number of arguments and results, passed on to the engine's.
local Pass = { properties = { x = 1, y = 2, z = 3 } }

local function pass(...) return ... end
local function numbers() return 1, 2, 3 end
local function nothing() end
local function first(...) return (...) end
local function count(...) return select("#", ...) end
local function describe(format, ...) return format:format(...) end

function Pass:start()
  local v = Vec3(numbers())
  v = Vec3(pass(1, 2, 3))
  v = Vec3(1, pass(2, 3))
  v = Vec3(table.unpack({ 4, 5, 6 }))
  v = Vec3(nothing())
  self.at = Vec3(self.x, select(2, 0, self.y, self.z))
  engine.game.add_score(pass(5, "Bonus"))
  engine.game.add_score(first(5, 6, 7))
  engine.game.announce(("a_b"):gsub("_", " ")) -- gsub gives a count as well, which announce leaves.
  engine.game.announce(describe("%d and %s", 1, "one"))
  engine.character.move(self.entity, pass(1, 2))
  engine.character.move(pass(self.entity, 1, 2))
  self.entity.apply_impulse(pass(self.entity, Vec3(0, 1, 0)))
  Entity.apply_impulse(pass(self.entity, Vec3(0, 1, 0)))
  self.entity:apply_impulse((pass(Vec3(0, 1, 0), "left out")))
  self.count = count(nil, nil, nil)
  local packed = table.pack(pass(1, nil, 3))
  self.n = packed.n
  local a, b, c, d = numbers()
  self.left = d == nil and a + b + c
  print(pass())
  log.info(pass("one", 2, true, nil, v))
end

return Pass
