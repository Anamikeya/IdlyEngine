-- A module for other scripts: names near the engine's own calls, which the engine never calls.
local Timer = {}
Timer.__index = Timer

function Timer.new(seconds) return setmetatable({ left = seconds, seconds = seconds }, Timer) end
function Timer:Start() self.left = self.seconds end
function Timer:Tick(dt)
  self.left = self.left - dt
  if self.left <= 0 and self.on_done then self.on_done(self) end
end
function Timer:tikc() return self.speed end

return Timer
