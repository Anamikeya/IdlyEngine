-- A sliding door: when the character comes within `radius` of where the door stands closed, it slides open by
-- (open_x, open_y) at `speed` m/s and stays open. Give the door a kinematic Rigid Body so its collider moves with it.
---@class Door : EngineScript
local Door = {
  properties = {
    character = "Player", -- The name of the entity that opens the door.
    radius = 3,           -- m across the ground from the closed door's centre
    open_x = 0,           -- m the door slides along X to open
    open_y = 2.9,         -- m the door slides up to open
    speed = 4,            -- m/s it slides
  },
}

function Door:start()
  self.who = engine.find(self.character)
  self.home = self.entity.position     -- where it stands closed (local)
  self.centre = self.entity.world_position
  self.amount = 0                       -- 0 closed .. 1 open
  self.opening = false
  if not self.who then
    log.warn("Door: there is no entity named " .. self.character)
  end
end

function Door:tick(dt)
  if not self.opening and self.who and self.who.valid then
    local d = self.who.world_position - self.centre
    if math.sqrt(d.x * d.x + d.z * d.z) <= self.radius then
      self.opening = true
      log.info("Door: opening")
    end
  end
  if self.opening and self.amount < 1 then
    local length = math.sqrt(self.open_x * self.open_x + self.open_y * self.open_y)
    local step = 1
    if length > 0 then
      step = self.speed * dt / length
    end
    self.amount = math.min(1, self.amount + step)
    local h = self.home
    self.entity.position = Vec3(h.x + self.open_x * self.amount, h.y + self.open_y * self.amount, h.z)
  end
end

return Door
