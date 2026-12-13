-- The level's goal (Milestone 10): when the character comes within `radius` of it, the HUD shows `message`, and the
-- game is won `win_after` seconds later. Move the Goal entity to move the goal.
---@class Goal : EngineScript
local Goal = {
  properties = {
    character = "Player", -- The name of the entity that has to get here.
    radius = 1.2,         -- m across the ground from the goal's centre
    message = "Goal reached",
    win_after = 1.5,      -- s the message shows before the game is won
  },
}

function Goal:start()
  self.who = engine.find(self.character)
  self.reached = nil -- s since it was reached
  if not self.who then
    log.warn("Goal: there is no entity named " .. self.character)
  end
end

function Goal:late_tick(dt)
  if self.reached then
    self.reached = self.reached + dt
    if self.reached >= self.win_after and engine.game.phase() == "playing" then
      engine.game.win()
    end
    return
  end
  if not self.who or not self.who.valid then
    return
  end
  local d = self.who.world_position - self.entity.world_position
  if math.sqrt(d.x * d.x + d.z * d.z) <= self.radius and math.abs(d.y) < 2 then
    self.reached = 0
    engine.game.announce(self.message)
  end
end

return Goal
