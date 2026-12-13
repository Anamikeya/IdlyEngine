-- A door that slides up out of the way when the character comes near (made over MCP, Milestone 10 slice 8).
---@class Door : EngineScript
local Door = {
  properties = {
    character = "Player", -- The name of the entity that opens it.
    radius = 5.0,         -- m across the ground from the door's centre
    open_height = 3.0,    -- m it rises
    speed = 6.0,          -- m/s
  },
}

function Door:start()
  self.who = engine.find(self.character)
  self.closed_y = self.entity.position.y
  self.opening = false
end

function Door:tick(dt)
  if not self.opening and self.who and self.who.valid then
    local d = self.who.world_position - self.entity.world_position
    if math.sqrt(d.x * d.x + d.z * d.z) <= self.radius then
      self.opening = true
      log.info("Door: opening")
    end
  end
  if self.opening then
    local p = self.entity.position
    local top = self.closed_y + self.open_height
    if p.y < top then
      self.entity.position = Vec3(p.x, math.min(p.y + self.speed * dt, top), p.z)
    end
  end
end

return Door
