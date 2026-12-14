-- A sliding door: when the character comes within `radius` (across the ground) of where the door stands closed, it
-- slides by (open_x, open_y, open_z) metres at `speed` m/s; with `stay_open` off it slides back once the character is
-- farther than `radius` + `close_margin`. Give the door a kinematic Rigid Body so its collider moves with it.
---@class Door : EngineScript
local Door = {
  properties = {
    character = "Player", -- The name of the entity that opens the door.
    radius = 3,           -- m across the ground from the closed door's centre
    open_x = 0,           -- m the door slides sideways when open
    open_y = 3.2,         -- m the door slides up when open
    open_z = 0,
    speed = 6,            -- m/s the door slides
    stay_open = true,     -- once open, it stays open
    close_margin = 1,     -- m beyond `radius` before it closes again (when not stay_open)
  },
}

function Door:start()
  self.who = engine.find(self.character)
  local p = self.entity.world_position
  self.cx, self.cy, self.cz = p.x, p.y, p.z -- where it stands closed (the door is at the root)
  self.length = math.sqrt(self.open_x * self.open_x + self.open_y * self.open_y + self.open_z * self.open_z)
  self.amount = 0      -- 0 closed .. 1 open
  self.is_open = false
  if not self.who then
    log.warn("Door: there is no entity named " .. self.character)
  end
end

function Door:tick(dt)
  local want = self.is_open
  if self.who and self.who.valid then
    local p = self.who.world_position
    local dx, dz = p.x - self.cx, p.z - self.cz
    local d = math.sqrt(dx * dx + dz * dz)
    if d <= self.radius then
      want = true
    elseif not self.stay_open and d > self.radius + self.close_margin then
      want = false
    end
  end
  self.is_open = want

  local target = want and 1 or 0
  if self.amount == target or self.length <= 0 then
    return
  end
  local step = dt * self.speed / self.length
  if target > self.amount then
    self.amount = math.min(target, self.amount + step)
  else
    self.amount = math.max(target, self.amount - step)
  end
  local a = self.amount
  self.entity.position = Vec3(self.cx + self.open_x * a, self.cy + self.open_y * a, self.cz + self.open_z * a)
end

return Door
