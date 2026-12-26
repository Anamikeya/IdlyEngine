-- Coroutines: a sequence of steps kept in one, a generator, a wrapped loop, values passed both ways, close.
local Sequence = { properties = { pause = 0.5, name = "Sequence" } }

local function wait(seconds)
  local waited = 0
  while waited < seconds do
    waited = waited + coroutine.yield("waiting")
  end
  return waited
end

local function count_to(n)
  return coroutine.wrap(function()
    for i = 1, n do coroutine.yield(i, i * i) end
  end)
end

function Sequence:steps()
  self.phase = "first"
  wait(self.pause)
  self.phase = "second"
  self.entity.position = self.entity.position + Vec3(0, 1, 0)
  local got = coroutine.yield("asking")
  self.phase = "done after " .. string.format("%.1f", got)
end

function Sequence:start()
  self.running = coroutine.create(self.steps)
  self.sum = 0
  for i, square in count_to(4) do self.sum = self.sum + square - i end
  local closed = coroutine.create(function() coroutine.yield() end)
  coroutine.resume(closed)
  self.closed = coroutine.close(closed) and coroutine.status(closed) == "dead"
  self.inside = coroutine.isyieldable()
  local current, main = coroutine.running()
  self.main = main and current ~= nil
end

function Sequence:tick(dt)
  if self.running and coroutine.status(self.running) ~= "dead" then
    local ok, state
    if self.phase then ok, state = coroutine.resume(self.running, dt) else ok, state = coroutine.resume(self.running, self) end
    if not ok then error(state) end
    self.state = state
  end
end

return Sequence
