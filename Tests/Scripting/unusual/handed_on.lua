-- `self` handed on by the script's own functions, and its functions called with another self.
local Handed = {}
local defaults = { power = 7 }
local kept = {}

local function setup(object) setmetatable(object, { __index = defaults }) end
local function keep(object) kept[#kept + 1] = object end

function Handed:describe() return self.entity.hp .. self.label.text end

function Handed:start()
  -- The engine's own __index is replaced here, so what is needed of the class is taken first.
  local describe, click = self.describe, self.on_click
  local button = { entity = { hp = 1 }, label = { text = "button" }, clicks = 3 }
  self.label = 5
  self.said = describe(button) .. Handed.describe({ entity = { hp = 2 }, label = { text = "plain" } })
  button.on_click = click
  self.clicks_seen = button:on_click()
  keep(self)
  for name, value in pairs({ reach = 2 }) do kept[1][name] = value end
  setup(self)
  self.total = self.power + self.reach
end

function Handed:on_click() return self.clicks + 1 end

return Handed
