-- Picks the Mannequin's clips by how its character moves (Milestone 10): on the ground idle, walk, jog and sprint by
-- speed; in the air the start, loop and landing of a jump; and a roll on the Roll action, which carries the character
-- along the way it faces. Every change crossfades through the animator's blender. An animation graph replaces this in
-- Milestone 11. Put it on an entity with a character_mover behavior and an Animator on the Mannequin.
---@class CharacterAnimation : EngineScript
local CharacterAnimation = {
  properties = {
    walk_above = 0.3,     -- m/s across the ground: slower stands idle
    jog_above = 2.6,      -- m/s: faster jogs
    sprint_above = 5.4,   -- m/s: faster sprints
    blend = 0.2,          -- s each crossfade takes
    air_after = 0.15,     -- s off the ground, without a jump, before it counts as falling
    jump_start_time = 0.3,
    land_time = 0.35,
    roll_time = 1.1,      -- s a roll lasts
    roll_speed = 5,       -- m/s a roll carries the character
  },
}

local clips = {
  idle = "Idle_Loop",
  walk = "Walk_Loop",
  jog = "Jog_Fwd_Loop",
  sprint = "Sprint_Loop",
  jump_start = "Jump_Start",
  jump_loop = "Jump_Loop",
  land = "Jump_Land",
  roll = "Roll",
}
-- Played once, holding their last pose; the rest loop.
local once = { jump_start = true, land = true, roll = true }

function CharacterAnimation:start()
  self.state = "idle"
  self.time = 0       -- s in this state
  self.airborne = 0   -- s off the ground
  -- The Animator starts on Idle_Loop: nothing to play yet.
end

function CharacterAnimation:go(state)
  if state == self.state then
    return
  end
  self.state = state
  self.time = 0
  self.entity:play(clips[state], self.blend, not once[state])
end

function CharacterAnimation:tick(dt)
  local character = self.entity
  if self.state ~= "roll" and engine.input.pressed("Roll") and engine.character.grounded(character) then
    self.roll_way = character.world_rotation:rotate(Vec3(0, 0, 1)) -- The Mannequin faces its +Z.
    self:go("roll")
  end
  if self.state == "roll" then
    engine.character.move(character, self.roll_way.x * self.roll_speed, self.roll_way.z * self.roll_speed)
  end
end

function CharacterAnimation:late_tick(dt)
  local character = self.entity
  self.time = self.time + dt
  local v = engine.character.velocity(character)
  local speed = math.sqrt(v.x * v.x + v.z * v.z)
  local grounded = engine.character.grounded(character)
  self.airborne = grounded and 0 or self.airborne + dt
  local state = self.state

  if state == "roll" and self.time < self.roll_time then
    return
  end
  if not grounded then
    if state == "jump_start" then
      if self.time >= self.jump_start_time or v.y <= 0 then
        self:go("jump_loop")
      end
    elseif state ~= "jump_loop" then
      if v.y > 0.5 and self.airborne <= dt * 1.5 then
        self:go("jump_start") -- It left the ground going up: a jump.
      elseif self.airborne >= self.air_after then
        self:go("jump_loop") -- Falling off something.
      end
    end
    return
  end
  if state == "jump_start" or state == "jump_loop" then
    self:go("land")
    return
  end
  if state == "land" and self.time < self.land_time and speed < self.jog_above then
    return
  end
  if speed > self.sprint_above then
    self:go("sprint")
  elseif speed > self.jog_above then
    self:go("jog")
  elseif speed > self.walk_above then
    self:go("walk")
  else
    self:go("idle")
  end
end

return CharacterAnimation
