-- Variables that hold one kind of thing and then another, and values that are one of several.
local Mixed = { properties = { goal = Entity() } }

local current
local place = "nowhere"

local function position_of(thing)
  if type(thing) == "table" then return thing.place end
  return thing.world_position
end

function Mixed:start()
  local x = 5
  x = self.entity
  self.name = x.name
  x = { postion = x.position }
  self.y = x.postion.y
  current = 0
  current = engine.find("Other")
  if current then self.found = current.name end
  place = engine.game.active() and self.entity.position or { x = 1, width = 2 }
  self.width = place.x + (type(place) == "table" and place.width or 0)
  local either = self.goal.valid and self.goal or { world_position = Vec3(1, 2, 3), nickname = "none" }
  self.either = either.world_position.x
  self.nickname = type(either) == "table" and either.nickname
  self.from = position_of(self.entity).x + position_of({ place = Vec3(1, 0, 0) }).x
  self.goal = { postion = 1 }
  self.goal = self.goal.postion
  local children = self.entity:children()
  children[#children + 1] = { nickname = "extra" }
  self.last = children[#children].nickname
  local hit = engine.raycast(Vec3(0, 1, 0), Vec3(0, -1, 0))
  if hit then
    hit.damage = 5
    self.damage = hit.damage + hit.distance
  end
  local value = self.entity:param("speed")
  if type(value) == "number" then self.speed = value * 2 elseif value then self.speed = 1 end
end

-- The script calls it too, with something else.
function Mixed:on_damage(amount, cause)
  if type(amount) == "table" then amount, cause = amount.by, amount.why end
  self.hurt = (self.hurt or 0) + amount
  self.cause = cause
end

-- Another script may call this one, and set the goal to more than an entity.
function Mixed:on_trigger_enter(other)
  if type(other) == "table" then other = other.nickname end
  if type(self.goal) == "table" then self.nickname = self.goal.nickname end
  self.other = other
end

function Mixed:tick(dt)
  self:on_damage({ by = 2, why = "time" })
  dt = { seconds = dt }
  self.time = (self.time or 0) + dt.seconds
end

return Mixed
