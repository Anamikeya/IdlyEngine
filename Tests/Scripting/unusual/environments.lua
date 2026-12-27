-- Globals set in ways that do not name them: _ENV, _G, load.
local Environments = {}

local function sandboxed()
  local _ENV = { add = function(a, b) return a + b end, engine = { gmae = 5 } }
  total = add(1, 2)
  return total + engine.gmae
end

local function with(_ENV) return width * height end

for _, name in ipairs({ "red", "green" }) do _G["colour_" .. name] = name end
_G.shared_total = 5
load("loaded_value = 7", "loaded", "t", _G)()

function Environments:start()
  self.total = sandboxed() + with({ width = 2, height = 3 }) + shared_total + loaded_value
  self.colour = colour_red .. colour_green
end

return Environments
