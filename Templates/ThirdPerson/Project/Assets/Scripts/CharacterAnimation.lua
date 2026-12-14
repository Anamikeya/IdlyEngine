-- The Mannequin's roll (Milestone 11). Its clips come from its Animator's graph, Assets/Animation/Character.animgraph,
-- which the character_mover feeds every tick: idle, walk, jog and sprint by speed, the start, loop and landing of a
-- jump. This script only starts a roll on the Roll action: it fires the graph's `roll` trigger, which acts this tick,
-- and carries the character along the way it faces for roll_time seconds. It keeps its own timer instead of waiting
-- for the graph's state, which a script reads a tick late, so the roll covers the same ground every time. Put it on an
-- entity with a character_mover behavior and an Animator whose graph has a `roll` trigger.
---@class CharacterAnimation : EngineScript
local CharacterAnimation = {
  properties = {
    roll_time = 1.1,      -- s a roll lasts (the graph's roll state leaves after `exit 1.1`)
    roll_speed = 5,       -- m/s a roll carries the character
  },
}

function CharacterAnimation:start()
  self.rolling = false
  self.time = 0           -- s into the roll
  self.resting = false    -- the tick after a roll: the graph leaves its roll state on it
  self.queued = false     -- a Roll pressed on that tick, started on the next
end

function CharacterAnimation:tick(dt)
  local character = self.entity
  local wants = engine.input.pressed("Roll") or self.queued
  self.queued = false
  if self.resting then
    -- The timer ends a tick before the graph's `exit 1.1` (it counts the tick the roll began). A trigger fired now
    -- would be spent on the roll the graph is leaving, so a press on this tick waits for the next.
    self.resting = false
    self.queued = wants
  elseif not self.rolling and wants and engine.character.grounded(character) then
    self.roll_way = character.world_rotation:rotate(Vec3(0, 0, 1)) -- The Mannequin faces its +Z.
    self.rolling = true
    self.time = 0
    character:trigger("roll")
  end
  if self.rolling then
    engine.character.move(character, self.roll_way.x * self.roll_speed, self.roll_way.z * self.roll_speed)
  end
end

function CharacterAnimation:late_tick(dt)
  if self.rolling then
    self.time = self.time + dt
    if self.time >= self.roll_time then
      self.rolling = false
      self.resting = true
    end
  end
end

return CharacterAnimation
