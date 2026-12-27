-- Functions in tables, state kept in closures, methods given away, a queue of things to do, dispatch by name.
local Machine = { properties = { state = "idle" } }

local function counter(from)
  local n = from or 0
  return function(by)
    n = n + (by or 1)
    return n
  end
end

local later = {}
local function after(ticks, action) later[#later + 1] = { at = engine.ticks() + ticks, action = action } end

local states = {
  idle = function(self) return self.wants and "moving" end,
  moving = function(self, dt)
    self.moved = (self.moved or 0) + dt
    return self.moved > 1 and "idle" or nil
  end,
}
states.start = states.idle
states["on hold"] = function() return "idle" end

local operations = { ["+"] = function(a, b) return a + b end, ["-"] = function(a, b) return a - b end }

-- Names near the engine's, but the script's own.
function Machine:on_start() self.begun = true end
function Machine:on_step(dt) return self:step(dt) end
function Machine:step(dt) return dt end
function Machine:kick(force) self.entity:apply_impulse(Vec3(0, force, 0)) end
function Machine:stick() return self.begun end
function Machine:restart() self:on_start() end
function Machine:on_hits(n) return n end

function Machine:start()
  self:restart()
  self.next = counter()
  self.next()
  self.next(5)
  self.handler = self.on_step
  self.handler(self, 0.1)
  after(1, function() self:kick(5) end)
  after(2, self.stick)
  self.results = {}
  for sign, operation in pairs(operations) do self.results[sign] = operation(7, 3) end
  self.wants = self:on_hits(1) == 1
  local callback = "step"
  self[callback](self, 0.5)
end

function Machine:tick(dt)
  for i = #later, 1, -1 do
    if later[i].at <= engine.ticks() then table.remove(later, i).action(self) end
  end
  local step = states[self.state]
  self.state = step(self, dt) or self.state
end

return Machine
