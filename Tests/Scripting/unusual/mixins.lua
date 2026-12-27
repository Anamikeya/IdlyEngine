-- Fields that arrive by other ways than an assignment with their name.
local Health = { hits = 3 }
function Health:hurt(by) self.hits = self.hits - by end
local Named = { label = "none", title = function(self) return self.label:upper() end }

local Crate = { properties = { size = 1 } }
for _, mixin in ipairs({ Health, Named }) do
  for key, value in pairs(mixin) do Crate[key] = value end
end

local function set(target, key, value) target[key] = value end
local function setup(target) target.colour = Color(1, 0, 0) end

function Crate:start()
  self:hurt(1)
  set(self, "weight", 5)
  setup(self)
  rawset(self, "raw", self.hits)
  self.total = self.weight + self.raw + self.size + self.colour.r
  self.text = self:title() .. self.total
  local me = self
  me.alias = 5
  self.total = self.total + self.alias
  for key, value in pairs(self) do
    if key == "alias" then self.found = value end
  end
end

return Crate
